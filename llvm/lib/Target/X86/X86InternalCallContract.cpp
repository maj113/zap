//===-- X86InternalCallContract.cpp - Internal call contract on Win64 -----===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// llvm-pe: on x86-64 Windows, a function that only its own module calls, and
// only directly, need not follow the Win64 convention. This pass gives such
// functions (and their call sites) X86::InternalCC: no 32-byte shadow space,
// six or eight argument registers of each kind and the callee-saved set
// chosen by -x86-internal-cc-csr. Together with -enable-ipra, callers then
// treat only what the callee's subtree really clobbers as clobbered.
//
// A function qualifies when it has local linkage, a C-like convention, no
// varargs, no address taken (no indirect, callback, cast or llvm.used use),
// no special argument attributes, no musttail call on either side, only call
// (not invoke) callers, and neither it nor any caller has an unwind table
// (-x86-internal-cc-with-unwind-tables lifts that for measurements; unwind
// data still describes every frame, but registers a Win64 unwind would
// restore may not be preserved). A function whose return-position tail call
// goes to code that stays Win64 keeps Win64 too, so that its sibcall
// survives (-x86-internal-cc-keep-sibcalls).
//
// X86InternalReturnsPass makes the same functions return an aggregate of up
// to 16 bytes, which Win64 returns through a hidden sret pointer, in
// registers as SysV does: each eightbyte in RAX/RDX, or in XMM0/XMM1 when it
// holds only floats or a double (-x86-internal-cc-returns). The callee
// writes its result to a stack slot that it then loads and returns, and each
// caller stores the returned value where the sret pointer pointed. It runs
// where the module's sret attributes are still the frontend's (argument
// promotion turns them into plain pointers): at the start of the pipeline of
// each compile and of the full LTO link, so that SROA removes both slots.
//
//===----------------------------------------------------------------------===//

#include "X86.h"
#include "X86CallingConv.h"
#include "llvm/ADT/SetVector.h"
#include "llvm/ADT/Statistic.h"
#include "llvm/Analysis/CaptureTracking.h"
#include "llvm/IR/DataLayout.h"
#include "llvm/IR/Function.h"
#include "llvm/IR/IRBuilder.h"
#include "llvm/IR/InstIterator.h"
#include "llvm/IR/Instructions.h"
#include "llvm/IR/IntrinsicInst.h"
#include "llvm/IR/Module.h"
#include "llvm/Pass.h"
#include "llvm/Support/CommandLine.h"
#include "llvm/TargetParser/Triple.h"

using namespace llvm;

#define DEBUG_TYPE "x86-internal-call-contract"

STATISTIC(NumInternal, "Functions given the internal call contract");
STATISTIC(NumKeptForSibcall,
          "Candidates kept on Win64 for a sibcall to Win64 code");
STATISTIC(NumRegisterReturns,
          "Functions that return their sret aggregate in registers");

static cl::opt<bool> EnableInternalCC(
    "x86-internal-cc", cl::init(false),
    cl::desc("Give functions only called directly from their module the "
             "internal call contract on x86-64 Windows (llvm-pe)"));

static cl::opt<bool> InternalCCWithUnwindTables(
    "x86-internal-cc-with-unwind-tables", cl::init(false), cl::Hidden,
    cl::desc("Also give it to functions with unwind tables (measurements)"));

static cl::opt<bool> KeepSibcalls(
    "x86-internal-cc-keep-sibcalls", cl::init(true), cl::Hidden,
    cl::desc("Keep Win64 on functions whose tail call goes to Win64 code"));

static cl::opt<bool> InternalCCReturns(
    "x86-internal-cc-returns", cl::init(true), cl::Hidden,
    cl::desc("Return the sret aggregates of up to 16 bytes of functions only "
             "called directly from their module in registers (llvm-pe)"));

static cl::opt<bool> VexOnlyCallees(
    "x86-vex-only-callees", cl::Hidden,
    cl::desc("No vzeroupper before a direct call to a function that only "
             "runs VEX-encoded code, on any x86-64 target (llvm-pe; default: "
             "on with -x86-internal-cc)"));

bool X86::vexOnlyCalleesEnabled() {
  return VexOnlyCallees.getNumOccurrences() ? VexOnlyCallees
                                            : EnableInternalCC;
}

namespace {

class X86InternalCallContract : public ModulePass {
public:
  static char ID;
  X86InternalCallContract() : ModulePass(ID) {}

  StringRef getPassName() const override {
    return "X86 internal call contract";
  }
  void getAnalysisUsage(AnalysisUsage &AU) const override {
    AU.setPreservesCFG();
  }
  bool runOnModule(Module &M) override;
};

} // namespace

char X86InternalCallContract::ID = 0;

INITIALIZE_PASS(X86InternalCallContract, DEBUG_TYPE,
                "X86 internal call contract", false, false)

ModulePass *llvm::createX86InternalCallContractPass() {
  return new X86InternalCallContract();
}

static bool hasUnwindTable(const Function &F) {
  return !InternalCCWithUnwindTables && F.hasUWTable();
}

static bool isCandidate(const Function &F) {
  if (F.isDeclaration() || !F.hasLocalLinkage() || F.isVarArg())
    return false;
  switch (F.getCallingConv()) {
  case CallingConv::C:
  case CallingConv::Fast:
  case CallingConv::X86_ThisCall:
    break;
  default:
    return false;
  }
  if (F.hasFnAttribute(Attribute::Naked) || F.hasPersonalityFn() ||
      F.hasPrefixData() || F.hasPrologueData() || hasUnwindTable(F) ||
      F.hasAddressTaken())
    return false;
  for (const Argument &A : F.args())
    if (A.hasByValAttr() || A.hasInAllocaAttr() || A.hasPreallocatedAttr() ||
        A.hasNestAttr() || A.hasSwiftSelfAttr() || A.hasSwiftErrorAttr() ||
        A.hasAttribute(Attribute::SwiftAsync))
      return false;
  for (const User *U : F.users()) {
    // hasAddressTaken() leaves only direct calls of the exact type.
    const auto *CI = dyn_cast<CallInst>(U);
    if (!CI || CI->isMustTailCall() || hasUnwindTable(*CI->getFunction()))
      return false;
  }
  for (const BasicBlock &BB : F)
    if (BB.getTerminatingMustTailCall())
      return false;
  return true;
}

/// Whether \p F returns the result of a tail call (a sibcall candidate) to
/// something that is not a candidate, so must stay Win64 to keep it.
static bool tailCallsWin64Code(const Function &F,
                               const SetVector<Function *> &Cands) {
  for (const BasicBlock &BB : F) {
    const auto *Ret = dyn_cast<ReturnInst>(BB.getTerminator());
    if (!Ret)
      continue;
    for (const Instruction *I = Ret->getPrevNode(); I; I = I->getPrevNode()) {
      if (isa<DbgInfoIntrinsic>(I) || I->isLifetimeStartOrEnd())
        continue;
      const auto *CI = dyn_cast<CallInst>(I);
      if (!CI || !CI->isTailCall() || isa<IntrinsicInst>(CI))
        break;
      if (Ret->getReturnValue() && Ret->getReturnValue() != CI)
        break;
      const Function *Callee = CI->getCalledFunction();
      if (!Callee || !Cands.contains(const_cast<Function *>(Callee)))
        return true;
      break;
    }
  }
  return false;
}

static bool assignInternalCC(Module &M) {
  SetVector<Function *> Cands;
  for (Function &F : M)
    if (isCandidate(F))
      Cands.insert(&F);

  // Dropping one candidate can turn another's tail call into one to Win64
  // code: iterate until nothing changes.
  if (KeepSibcalls) {
    SmallVector<Function *, 16> Drop;
    do {
      Drop.clear();
      for (Function *F : Cands)
        if (tailCallsWin64Code(*F, Cands))
          Drop.push_back(F);
      for (Function *F : Drop)
        Cands.remove(F);
      NumKeptForSibcall += Drop.size();
    } while (!Drop.empty());
  }

  for (Function *F : Cands) {
    F->setCallingConv(X86::InternalCC);
    for (User *U : F->users())
      cast<CallInst>(U)->setCallingConv(X86::InternalCC);
    ++NumInternal;
  }
  return !Cands.empty();
}

bool X86InternalCallContract::runOnModule(Module &M) {
  if (!EnableInternalCC || skipModule(M))
    return false;
  const Triple &TT = M.getTargetTriple();
  if (!TT.isOSWindows() || !TT.isX86_64())
    return false;
  return assignInternalCC(M);
}

namespace {

/// One register of a by-value return: its type and its offset in the
/// aggregate.
struct ReturnPart {
  Type *Ty;
  uint64_t Offset;
};

} // namespace

/// Appends the offset and type of each scalar of \p T, placed at \p Offset,
/// to \p Leaves; false when one is not an integer of at most 64 bits, a
/// pointer, a float or a double.
static bool collectLeaves(const DataLayout &DL, Type *T, uint64_t Offset,
                          SmallVectorImpl<std::pair<uint64_t, Type *>> &Leaves) {
  if (auto *ST = dyn_cast<StructType>(T)) {
    const StructLayout *SL = DL.getStructLayout(ST);
    for (unsigned I = 0, E = ST->getNumElements(); I != E; ++I)
      if (!collectLeaves(DL, ST->getElementType(I),
                         Offset + SL->getElementOffset(I).getFixedValue(),
                         Leaves))
        return false;
    return true;
  }
  if (auto *AT = dyn_cast<ArrayType>(T)) {
    uint64_t Stride = DL.getTypeAllocSize(AT->getElementType());
    for (uint64_t I = 0, E = AT->getNumElements(); I != E; ++I)
      if (!collectLeaves(DL, AT->getElementType(), Offset + I * Stride,
                         Leaves))
        return false;
    return true;
  }
  if ((T->isIntegerTy() && T->getIntegerBitWidth() <= 64) ||
      T->isPointerTy() || T->isFloatTy() || T->isDoubleTy()) {
    Leaves.push_back({Offset, T});
    return true;
  }
  return false;
}

/// Splits \p T, of at most 16 bytes, into the registers it is returned in:
/// per eightbyte that holds data, a float, two floats (<2 x float>) or a
/// double when it holds only those (an XMM register), a pointer when it holds
/// only one, and otherwise an integer as wide as its data (a general-purpose
/// register). False when a scalar straddles two eightbytes or is of another
/// type.
static bool splitReturn(const DataLayout &DL, Type *T,
                        SmallVectorImpl<ReturnPart> &Parts) {
  if (!T->isSized())
    return false;
  TypeSize Size = DL.getTypeAllocSize(T);
  if (Size.isScalable() || Size == 0 || Size > 16)
    return false;
  SmallVector<std::pair<uint64_t, Type *>, 8> Leaves;
  if (!collectLeaves(DL, T, 0, Leaves))
    return false;
  LLVMContext &Ctx = T->getContext();
  for (uint64_t Begin = 0; Begin < Size; Begin += 8) {
    SmallVector<std::pair<uint64_t, Type *>, 8> In;
    for (auto [Offset, LeafTy] : Leaves) {
      uint64_t End = Offset + DL.getTypeStoreSize(LeafTy);
      if (Offset >= Begin + 8 || End <= Begin)
        continue;
      if (Offset < Begin || End > Begin + 8)
        return false;
      In.push_back({Offset, LeafTy});
    }
    if (In.empty())
      continue;
    auto [LastOffset, LastTy] = In.back();
    uint64_t Bytes = LastOffset + DL.getTypeStoreSize(LastTy) - Begin;
    bool StartsAtBegin = In.front().first == Begin;
    Type *PartTy = nullptr;
    if (In.size() == 1 && StartsAtBegin &&
        (LastTy->isFloatTy() || LastTy->isDoubleTy() ||
         (LastTy->isPointerTy() && Bytes == 8)))
      PartTy = LastTy;
    else if (In.size() == 2 && StartsAtBegin && In[0].second->isFloatTy() &&
             LastTy->isFloatTy() && LastOffset == Begin + 4)
      PartTy = FixedVectorType::get(Type::getFloatTy(Ctx), 2);
    else
      PartTy = IntegerType::get(Ctx, Bytes * 8);
    Parts.push_back({PartTy, Begin});
  }
  return !Parts.empty();
}

/// The index of the sret argument of \p F when it can return that aggregate
/// in registers instead. Clang marks the return object noalias and
/// dead_on_unwind: nothing else reads or writes it during the call, and its
/// prior contents are dead, so the callee can build it in a slot of its own
/// that the caller copies out after the call. The callee must not capture the
/// pointer (a self-referencing object, an address compare).
static std::optional<unsigned> sretReturnedInRegisters(const Function &F) {
  if (!F.getReturnType()->isVoidTy())
    return std::nullopt;
  for (const Argument &A : F.args()) {
    if (!A.hasStructRetAttr())
      continue;
    if (!A.hasNoAliasAttr() || !A.hasAttribute(Attribute::DeadOnUnwind) ||
        PointerMayBeCaptured(&A, /*ReturnCaptures=*/true))
      return std::nullopt;
    return A.getArgNo();
  }
  return std::nullopt;
}

/// The address of \p P in the aggregate at \p Base.
static Value *partAddress(IRBuilder<> &B, Value *Base, const ReturnPart &P) {
  return P.Offset ? B.CreateConstInBoundsGEP1_64(B.getInt8Ty(), Base, P.Offset)
                  : Base;
}

/// Replaces \p F, whose argument \p ArgNo is the sret pointer of an aggregate
/// split into \p Parts, by a function that returns the parts in registers,
/// and rewrites its callers.
static void returnInRegisters(Function &F, unsigned ArgNo,
                              ArrayRef<ReturnPart> Parts,
                              FunctionAnalysisManager &FAM) {
  LLVMContext &Ctx = F.getContext();
  const DataLayout &DL = F.getDataLayout();
  Type *AggTy = F.getParamStructRetType(ArgNo);
  SmallVector<Type *, 2> PartTypes;
  for (const ReturnPart &P : Parts)
    PartTypes.push_back(P.Ty);
  Type *RetTy =
      Parts.size() == 1 ? PartTypes[0] : StructType::get(Ctx, PartTypes);

  FunctionType *FTy = F.getFunctionType();
  AttributeList PAL = F.getAttributes();
  SmallVector<Type *, 8> Params;
  SmallVector<AttributeSet, 8> ParamAttrs;
  for (unsigned I = 0, E = FTy->getNumParams(); I != E; ++I)
    if (I != ArgNo) {
      Params.push_back(FTy->getParamType(I));
      ParamAttrs.push_back(PAL.getParamAttrs(I));
    }
  FunctionType *NewFTy = FunctionType::get(RetTy, Params, /*isVarArg=*/false);
  Function *NewF =
      Function::Create(NewFTy, F.getLinkage(), F.getAddressSpace());
  NewF->copyAttributesFrom(&F);
  NewF->setComdat(F.getComdat());
  NewF->setAttributes(
      AttributeList::get(Ctx, PAL.getFnAttrs(), AttributeSet(), ParamAttrs));
  F.getParent()->getFunctionList().insert(F.getIterator(), NewF);
  NewF->takeName(&F);
  SmallVector<std::pair<unsigned, MDNode *>, 1> MDs;
  F.getAllMetadata(MDs);
  for (auto [KindID, Node] : MDs)
    NewF->addMetadata(KindID, *Node);

  // The callers store the returned parts where the sret pointer pointed.
  Align DestAlign = F.getParamAlign(ArgNo).valueOrOne();
  for (User *U : make_early_inc_range(F.users())) {
    auto *CI = cast<CallInst>(U);
    AttributeList CallPAL = CI->getAttributes();
    SmallVector<Value *, 8> Args;
    SmallVector<AttributeSet, 8> ArgAttrs;
    for (unsigned I = 0, E = CI->arg_size(); I != E; ++I)
      if (I != ArgNo) {
        Args.push_back(CI->getArgOperand(I));
        ArgAttrs.push_back(CallPAL.getParamAttrs(I));
      }
    SmallVector<OperandBundleDef, 1> Bundles;
    CI->getOperandBundlesAsDefs(Bundles);
    auto *NewCI =
        CallInst::Create(NewFTy, NewF, Args, Bundles, "", CI->getIterator());
    NewCI->setCallingConv(CI->getCallingConv());
    NewCI->setTailCallKind(CI->getTailCallKind());
    NewCI->setAttributes(AttributeList::get(Ctx, CallPAL.getFnAttrs(),
                                            AttributeSet(), ArgAttrs));
    NewCI->copyProfileAndDebugMetadata(*CI);
    IRBuilder<> B(CI);
    Value *Dest = CI->getArgOperand(ArgNo);
    for (auto [I, P] : enumerate(Parts)) {
      Value *V = Parts.size() == 1
                     ? NewCI
                     : B.CreateExtractValue(NewCI, static_cast<unsigned>(I));
      B.CreateAlignedStore(V, partAddress(B, Dest, P),
                           commonAlignment(DestAlign, P.Offset));
    }
    CI->eraseFromParent();
  }

  // The body builds the aggregate in a slot of its own and returns it. The
  // slot starts zeroed: a part loads padding and members the body leaves
  // unset together with the members it sets, and an uninitialized byte would
  // make the whole part poison once SROA turns it into an integer.
  NewF->splice(NewF->begin(), &F);
  IRBuilder<> B(NewF->getEntryBlock().begin());
  AllocaInst *Slot = B.CreateAlloca(AggTy, DL.getAllocaAddrSpace());
  Slot->setAlignment(std::max(DestAlign, DL.getPrefTypeAlign(AggTy)));
  B.CreateMemSet(Slot, B.getInt8(0), DL.getTypeAllocSize(AggTy).getFixedValue(),
                 Slot->getAlign());
  Function::arg_iterator NewArg = NewF->arg_begin();
  for (Argument &A : F.args()) {
    if (A.getArgNo() == ArgNo) {
      Slot->takeName(&A);
      A.replaceAllUsesWith(Slot);
      continue;
    }
    A.replaceAllUsesWith(&*NewArg);
    NewArg->takeName(&A);
    ++NewArg;
  }
  // A tail call promised not to touch the caller's stack; a call that the
  // sret pointer went to now gets the slot. Tail call elimination marks again
  // what it can.
  for (Instruction &I : instructions(*NewF))
    if (auto *Call = dyn_cast<CallInst>(&I); Call && Call->isTailCall())
      Call->setTailCallKind(CallInst::TCK_None);
  for (BasicBlock &BB : *NewF) {
    auto *Ret = dyn_cast<ReturnInst>(BB.getTerminator());
    if (!Ret)
      continue;
    IRBuilder<> RB(Ret);
    Value *V = PoisonValue::get(RetTy);
    for (auto [I, P] : enumerate(Parts)) {
      Value *Part =
          RB.CreateAlignedLoad(P.Ty, partAddress(RB, Slot, P),
                               commonAlignment(Slot->getAlign(), P.Offset));
      V = Parts.size() == 1
              ? Part
              : RB.CreateInsertValue(V, Part, static_cast<unsigned>(I));
    }
    RB.CreateRet(V)->setDebugLoc(Ret->getDebugLoc());
    Ret->eraseFromParent();
  }

  FAM.clear(F, "");
  F.eraseFromParent();
  ++NumRegisterReturns;
}

bool X86InternalReturnsPass::isEnabled() {
  return EnableInternalCC && InternalCCReturns;
}

PreservedAnalyses X86InternalReturnsPass::run(Module &M,
                                              ModuleAnalysisManager &MAM) {
  if (!isEnabled())
    return PreservedAnalyses::all();
  const Triple &TT = M.getTargetTriple();
  if (!TT.isOSWindows() || !TT.isX86_64())
    return PreservedAnalyses::all();
  FunctionAnalysisManager &FAM =
      MAM.getResult<FunctionAnalysisManagerModuleProxy>(M).getManager();
  const DataLayout &DL = M.getDataLayout();

  // A function that passes its own sret pointer on to another one captures
  // it until that one returns in registers too: repeat until nothing
  // changes.
  bool Changed = false;
  bool Progress;
  do {
    Progress = false;
    SmallVector<Function *, 64> Worklist;
    for (Function &F : M)
      if (isCandidate(F))
        Worklist.push_back(&F);
    for (Function *F : Worklist) {
      std::optional<unsigned> ArgNo = sretReturnedInRegisters(*F);
      SmallVector<ReturnPart, 2> Parts;
      if (!ArgNo ||
          !splitReturn(DL, F->getParamStructRetType(*ArgNo), Parts))
        continue;
      returnInRegisters(*F, *ArgNo, Parts, FAM);
      Changed = Progress = true;
    }
  } while (Progress);
  return Changed ? PreservedAnalyses::none() : PreservedAnalyses::all();
}
