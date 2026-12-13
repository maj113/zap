//===- ParallelMachineCodeGen.cpp - Machine passes on several threads -----===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// See ParallelMachineCodeGen.h. The serial pipeline runs, per
// function in bottom-up call graph order, the IR passes after the call graph
// order starts, instruction selection and every machine pass up to the IPRA
// collector and the passes before the machine outliner. Here the main pipeline
// only records that order (the record pass), and the run pass compiles the
// functions on worker threads, each with its own copy of those passes:
//
// - MachineFunctions are created up front in that order.
// - A function reads another function's code generation results (its IPRA
//   register mask, X86's vex-only attribute) through isCompiledBefore, which
//   hides the results of functions that the serial order compiles later and
//   waits for those that it compiles earlier.
// - A function starts once the functions it is predicted to read are compiled:
//   its callees and the functions that a library call can reach, as far as the
//   serial order compiles them first. A read that the prediction missed
//   compiles the function it reads on the reading thread when no thread has
//   started it, else waits for it. Waits only go to earlier functions, so the
//   lowest waiting function always progresses: no deadlock.
// - Shared state is read-only while the threads run (filled before them: the
//   subtargets, their register alias lists and intrinsic support, the
//   MachineFunctions, the assumption caches, the IPRA mask slots; the module's
//   names and function list), belongs to one function (its IR, machine
//   function, mask slot and assumption cache), or is locked (the LLVMContext's
//   uniquing tables and value handles, the MCContext).
// - The worker pipelines use the main pipeline's MachineModuleInfo, IPRA masks
//   and assumption caches, and a copy of its library info: they see what the
//   serial pipeline sees.
//
//===----------------------------------------------------------------------===//

#include "llvm/CodeGen/ParallelMachineCodeGen.h"
#include "CodeGenOptions.h"
#include "llvm/ADT/DenseMap.h"
#include "llvm/ADT/STLExtras.h"
#include "llvm/ADT/SmallPtrSet.h"
#include "llvm/ADT/SmallVector.h"
#include "llvm/ADT/StringMap.h"
#include "llvm/Analysis/AssumptionCache.h"
#include "llvm/Analysis/TargetLibraryInfo.h"
#include "llvm/CodeGen/MachineFunction.h"
#include "llvm/CodeGen/MachineModuleInfo.h"
#include "llvm/CodeGen/RegisterUsageInfo.h"
#include "llvm/CodeGen/TargetPassConfig.h"
#include "llvm/CodeGen/TargetRegisterInfo.h"
#include "llvm/CodeGen/TargetSubtargetInfo.h"
#include "llvm/IR/ConcurrentIRPhase.h"
#include "llvm/IR/DiagnosticHandler.h"
#include "llvm/IR/DiagnosticInfo.h"
#include "llvm/IR/DiagnosticPrinter.h"
#include "llvm/IR/Function.h"
#include "llvm/IR/GlobalAlias.h"
#include "llvm/IR/Instructions.h"
#include "llvm/IR/IntrinsicInst.h"
#include "llvm/IR/LLVMContext.h"
#include "llvm/IR/LegacyPassManager.h"
#include "llvm/IR/Module.h"
#include "llvm/IR/RuntimeLibcalls.h"
#include "llvm/IR/Verifier.h"
#include "llvm/MC/MCContext.h"
#include "llvm/Pass.h"
#include "llvm/Support/BackendOptions.h"
#include "llvm/Support/Debug.h"
#include "llvm/Support/raw_ostream.h"
#include "llvm/Support/thread.h"
#include "llvm/Target/TargetMachine.h"
#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <functional>
#include <mutex>

using namespace llvm;

unsigned pcg::requestedThreads(const TargetOptions &Options) {
  if (BackendOpts.MachineCodeGenThreads)
    return BackendOpts.MachineCodeGenThreads;
  return Options.MachineCodeGenThreads;
}

namespace {

enum FunctionState : uint8_t { Pending, Running, Compiled };

/// The state of one run of the parallel part.
struct Phase {
  unsigned N = 0;
  DenseMap<const Function *, unsigned> Index;
  std::unique_ptr<std::atomic<uint8_t>[]> State;
  /// The functions predicted to read each function, and how many of its
  /// predicted reads each function still waits for.
  std::vector<SmallVector<unsigned, 2>> Users;
  std::unique_ptr<std::atomic<unsigned>[]> Missing;
  /// Functions whose predicted reads are compiled, lowest index first.
  std::mutex ReadyMutex;
  std::condition_variable ReadyCV;
  std::vector<unsigned> Ready;
  std::atomic<unsigned> Completed{0};
  /// Threads waiting in isCompiledBefore.
  std::mutex WaitMutex;
  std::condition_variable WaitCV;
  std::atomic<unsigned> Waiters{0};
  /// Compiles a function on this thread.
  std::function<void(unsigned)> Compile;
  /// Attributes that each function's compilation added, by index; written by
  /// that function's thread before it is Compiled.
  std::vector<SmallVector<std::string, 1>> Attrs;
  /// Functions created on first use: the name each gets and what defines its
  /// machine function after the parallel part, by creation; the ones each
  /// function used, in order (written by that function's thread).
  struct CreatedOnUse {
    Function *F;
    std::string Name;
    std::function<void(Function &)> Define;
  };
  std::vector<CreatedOnUse> Created;
  StringMap<unsigned> CreatedByName;
  std::vector<SmallVector<unsigned, 2>> Uses;
  /// The diagnostics of each function's compilation (severity and text), given
  /// to the context's handler afterwards in serial order.
  std::vector<SmallVector<std::pair<DiagnosticSeverity, std::string>, 0>> Diags;
  /// Guards the module's function list and the pipelines being built.
  std::mutex ModuleMutex;
  bool Concurrent = false;

  void pushReady(unsigned I) {
    {
      std::lock_guard<std::mutex> Lock(ReadyMutex);
      Ready.push_back(I);
      std::push_heap(Ready.begin(), Ready.end(), std::greater<unsigned>());
    }
    ReadyCV.notify_one();
  }

  /// Marks \p I compiled and releases the functions that wait for it.
  void finish(unsigned I) {
    // Sequentially consistent: a waiter increments Waiters and then reads the
    // state; this store and the read of Waiters must not pass each other.
    State[I].store(Compiled, std::memory_order_seq_cst);
    for (unsigned U : Users[I])
      if (Missing[U].fetch_sub(1) == 1)
        pushReady(U);
    if (Completed.fetch_add(1) + 1 == N) {
      { std::lock_guard<std::mutex> Lock(ReadyMutex); }
      ReadyCV.notify_all();
    }
    if (Waiters.load()) {
      { std::lock_guard<std::mutex> Lock(WaitMutex); }
      WaitCV.notify_all();
    }
  }

  /// The next function to compile, or ~0u when all are compiled.
  unsigned next() {
    std::unique_lock<std::mutex> Lock(ReadyMutex);
    ReadyCV.wait(Lock, [&] { return !Ready.empty() || Completed.load() == N; });
    if (Ready.empty())
      return ~0u;
    std::pop_heap(Ready.begin(), Ready.end(), std::greater<unsigned>());
    unsigned I = Ready.back();
    Ready.pop_back();
    return I;
  }
};

/// The phase whose functions this thread compiles (the main thread's and the
/// workers'); other code generation in the process does not see it.
thread_local Phase *Active = nullptr;
/// The function this thread compiles, the worker the thread is, and how deep
/// it compiles functions that another function read.
thread_local unsigned CurIdx = ~0u;
thread_local unsigned CurWorker = 0;
thread_local unsigned CurDepth = 0;
/// Set on the threads of a parallel range of IR passes.
thread_local bool InIRPhase = false;

class RecordOrderPass : public FunctionPass {
  std::shared_ptr<pcg::Pipeline> P;

public:
  static char ID;
  explicit RecordOrderPass(std::shared_ptr<pcg::Pipeline> P)
      : FunctionPass(ID), P(std::move(P)) {}

  StringRef getPassName() const override {
    return "Record the machine code generation order";
  }

  void getAnalysisUsage(AnalysisUsage &AU) const override {
    AU.setPreservesAll();
  }

  bool runOnFunction(Function &F) override {
    P->Order.push_back(&F);
    return false;
  }
};

class RunPass : public ModulePass {
  std::shared_ptr<pcg::Pipeline> P;

public:
  static char ID;
  explicit RunPass(std::shared_ptr<pcg::Pipeline> P)
      : ModulePass(ID), P(std::move(P)) {}

  StringRef getPassName() const override {
    return "Parallel machine code generation";
  }

  void getAnalysisUsage(AnalysisUsage &AU) const override {
    AU.addRequired<MachineModuleInfoWrapperPass>();
    AU.addPreserved<MachineModuleInfoWrapperPass>();
    AU.addRequired<PhysicalRegisterUsageInfoWrapperLegacy>();
    AU.addPreserved<PhysicalRegisterUsageInfoWrapperLegacy>();
    AU.addRequired<AssumptionCacheTracker>();
    AU.addRequired<TargetLibraryInfoWrapperPass>();
  }

  bool runOnModule(Module &M) override;
};

/// Runs the passes of one range of IR passes (TargetPassConfig) over the
/// module's functions on several threads; the serial order is the module
/// order (see llvm/IR/ConcurrentIRPhase.h for the shared state).
class IRRunPass : public ModulePass {
  std::shared_ptr<pcg::Pipeline> P;
  unsigned Range;

public:
  static char ID;
  IRRunPass(std::shared_ptr<pcg::Pipeline> P, unsigned Range)
      : ModulePass(ID), P(std::move(P)), Range(Range) {}

  StringRef getPassName() const override { return "Parallel IR passes"; }

  void getAnalysisUsage(AnalysisUsage &AU) const override {
    AU.addRequired<AssumptionCacheTracker>();
    AU.addRequired<TargetLibraryInfoWrapperPass>();
    // As a function pass manager: the module-level analyses stay.
    AU.setPreservesAll();
  }

  bool runOnModule(Module &M) override;
};

} // end anonymous namespace

char RecordOrderPass::ID = 0;
char RunPass::ID = 0;
char IRRunPass::ID = 0;

void TargetPassConfig::setParallelMachineCodeGen(
    std::shared_ptr<pcg::Pipeline> P) {
  Role = PCGRole::Main;
  PCG = std::move(P);
}

/// The IR region runs from after the module passes that start the pipeline to
/// the start of the call graph order; its runs of function passes between
/// module passes are the IR ranges, which run on several threads in module
/// order. The whole pipeline is serial instead when its passes' output is
/// observed in their order: without the outliner the serial pipeline prints
/// the functions in call graph order, which the main pipeline's module-order
/// printer would not keep; IR and MIR printing and debug output come out per
/// pass as functions are compiled.
void TargetPassConfig::beginIRRegion() {
  if (Role == PCGRole::Main &&
      (!addsMachineOutliner() || Opts.print_after_isel ||
       Opts.print_isel_input || DebugFlag)) {
    Role = PCGRole::Serial;
    PCG.reset();
  }
  InIRRegion = Role != PCGRole::Serial;
}

void TargetPassConfig::noteIRRegionPass(Pass *P) {
  if (!InIRRegion || P->getAsImmutablePass())
    return;
  PassKind Kind = P->getPassKind();
  if (!AddingSerialPass && (Kind == PT_Function || Kind == PT_Loop)) {
    if (!CurIRRange)
      CurIRRange = ++NumIRRanges;
    return;
  }
  endIRRange();
}

void TargetPassConfig::endIRRange() {
  if (!CurIRRange)
    return;
  unsigned Range = CurIRRange;
  CurIRRange = 0;
  if (Role == PCGRole::Main)
    addPass(new IRRunPass(PCG, Range));
}

void TargetPassConfig::addSerialPass(Pass *P) {
  AddingSerialPass = true;
  addPass(P);
  AddingSerialPass = false;
}

/// The machine code range runs from here (in call graph order with IPRA) to
/// the last pass before the machine outliner.
void TargetPassConfig::beginPCGRange() {
  endIRRange();
  InIRRegion = false;
  if (Role == PCGRole::Main) {
    // The verifier runs here, before the IR passes of the range: its
    // cross-function checks need one instance to see every function.
    if (!DisableVerify)
      addPass(createVerifierPass());
    addPass(new RecordOrderPass(PCG));
  }
  if (Role != PCGRole::Serial)
    InPCGRange = true;
}

void TargetPassConfig::endPCGRange() {
  if (!InPCGRange)
    return;
  InPCGRange = false;
  if (Role == PCGRole::Main)
    addPass(new RunPass(PCG));
}

bool pcg::isConcurrent() { return (Active && Active->Concurrent) || InIRPhase; }

bool pcg::isCompiledBefore(const Function &Callee) {
  Phase *Ph = Active;
  unsigned Cur = CurIdx;
  if (!Ph || Cur == ~0u)
    return true;
  auto It = Ph->Index.find(&Callee);
  // Not compiled in this phase (a declaration): nothing to wait for.
  if (It == Ph->Index.end())
    return true;
  unsigned I = It->second;
  if (I >= Cur)
    return false;
  if (Ph->State[I].load(std::memory_order_acquire) != Compiled) {
    uint8_t Expected = Pending;
    if (Ph->State[I].compare_exchange_strong(Expected, Running)) {
      // Not predicted and not started: compile it here.
      Ph->Compile(I);
    } else {
      ++Ph->Waiters;
      {
        std::unique_lock<std::mutex> Lock(Ph->WaitMutex);
        Ph->WaitCV.wait(Lock, [&] {
          return Ph->State[I].load(std::memory_order_acquire) == Compiled;
        });
      }
      --Ph->Waiters;
    }
  }
  return true;
}

void pcg::addCodeGenFnAttr(Function &F, StringRef Kind) {
  Phase *Ph = Active;
  if (Ph && CurIdx != ~0u) {
    auto It = Ph->Index.find(&F);
    if (It != Ph->Index.end()) {
      assert(It->second == CurIdx && "attribute of another function");
      Ph->Attrs[It->second].push_back(Kind.str());
      return;
    }
  }
  F.addFnAttr(Kind);
}

bool pcg::hasCodeGenFnAttr(const Function &F, StringRef Kind) {
  Phase *Ph = Active;
  if (Ph && CurIdx != ~0u) {
    if (!isCompiledBefore(F))
      return false;
    auto It = Ph->Index.find(&F);
    if (It != Ph->Index.end() &&
        llvm::is_contained(Ph->Attrs[It->second], Kind))
      return true;
  }
  return F.hasFnAttribute(Kind);
}

Function *
pcg::getOrCreateOnFirstUse(Module &M, StringRef Name,
                           function_ref<Function *(Module *, StringRef)> Create,
                           std::function<void(Function &)> Define) {
  // The module's names do not change in the parallel part: reading them is
  // safe there.
  Function *F = M.getFunction(Name);
  Phase *Ph = Active;
  if (F || !Ph || CurIdx == ~0u) {
    if (!F) {
      F = Create(&M, Name);
      Define(*F);
    }
    return F;
  }
  std::lock_guard<std::mutex> Lock(Ph->ModuleMutex);
  auto [It, New] = Ph->CreatedByName.try_emplace(Name, Ph->Created.size());
  if (New)
    Ph->Created.push_back({Create(nullptr, ""), Name.str(), std::move(Define)});
  Ph->Uses[CurIdx].push_back(It->second);
  return Ph->Created[It->second].F;
}

/// Whether the module must run on one thread. These features
/// change the IR or module-level code generation state inside the parallel
/// part.
static bool needsSerial(const Module &M) {
  // Remarks come out in the order in which functions are compiled.
  if (M.getContext().getDiagHandlerPtr()->isAnyRemarkEnabled())
    return true;
  // Instruction selection changes the target machine's optimization level
  // and fast instruction selection for a function it skips (optnone) or that
  // has a swiftasync argument.
  for (const Function &F : M) {
    if (F.isDeclaration())
      continue;
    if (F.hasOptNone() || any_of(F.args(), [](const Argument &A) {
          return A.hasAttribute(Attribute::SwiftAsync);
        }))
      return true;
    // These passes change the IR inside the parallel part.
    if (F.hasFnAttribute(Attribute::SafeStack) ||
        F.hasFnAttribute(Attribute::StackProtect) ||
        F.hasFnAttribute(Attribute::StackProtectStrong) ||
        F.hasFnAttribute(Attribute::StackProtectReq))
      return true;
    for (const BasicBlock &BB : F)
      if (isa<CallBrInst>(BB.getTerminator()))
        return true;
  }
  return false;
}

/// Whether instruction selection may call \p Name as a library or support
/// routine (a symbol callee, which IPRA resolves to the module's function).
static bool isLibraryCallName(StringRef Name) {
  return !RTLIB::RuntimeLibcallsInfo::lookupLibcallImplName(Name).empty() ||
         Name == "__chkstk" || Name == "___chkstk_ms" || Name == "__chkstk_ms" ||
         Name == "_alloca" || Name == "__alloca";
}

/// The functions the predicted reads of each function point to, as users:
/// its callees (through aliases too) and every library routine the module
/// defines, as far as the serial order compiles them first.
static void predictReads(const Module &M, Phase &Ph,
                         ArrayRef<Function *> Order) {
  auto IndexOf = [&](const Value *V) -> unsigned {
    if (auto *GA = dyn_cast<GlobalAlias>(V))
      V = GA->getAliaseeObject();
    auto It = Ph.Index.find(dyn_cast_or_null<Function>(V));
    return It == Ph.Index.end() ? ~0u : It->second;
  };
  SmallVector<unsigned, 16> Library;
  for (const Function &F : M)
    if (!F.isDeclaration() && isLibraryCallName(F.getName()))
      if (unsigned I = IndexOf(&F); I != ~0u)
        Library.push_back(I);
  for (const GlobalAlias &GA : M.aliases())
    if (isLibraryCallName(GA.getName()))
      if (unsigned I = IndexOf(&GA); I != ~0u)
        Library.push_back(I);
  llvm::sort(Library);
  Library.erase(std::unique(Library.begin(), Library.end()), Library.end());

  SmallVector<unsigned, 16> Reads;
  for (unsigned I = 0, E = Order.size(); I != E; ++I) {
    Reads.clear();
    for (const BasicBlock &BB : *Order[I])
      for (const Instruction &Inst : BB)
        if (const auto *CB = dyn_cast<CallBase>(&Inst))
          if (unsigned J = IndexOf(CB->getCalledOperand()->stripPointerCasts());
              J < I)
            Reads.push_back(J);
    for (unsigned J : Library)
      if (J < I)
        Reads.push_back(J);
    llvm::sort(Reads);
    Reads.erase(std::unique(Reads.begin(), Reads.end()), Reads.end());
    Ph.Missing[I].store(Reads.size(), std::memory_order_relaxed);
    for (unsigned J : Reads)
      Ph.Users[J].push_back(I);
  }
}

/// Fills the lazily computed caches of objects that every thread reads, for
/// the functions \p Fns: their assumption caches (which the worker pipelines
/// share; scanning a function's assumptions adds value handles to the values
/// they name, which other functions may share), their subtargets and those
/// subtargets' intrinsic support, and the formal arguments and library
/// function kinds of every function of the module (callees too). Returns the
/// subtargets.
static SmallPtrSet<const TargetSubtargetInfo *, 4>
fillSharedCaches(Module &M, const TargetMachine &TM, ArrayRef<Function *> Fns,
                 AssumptionCacheTracker &ACT) {
  for (Function *F : Fns)
    ACT.getAssumptionCache(*F);
  if (Function *Assume =
          Intrinsic::getDeclarationIfExists(&M, Intrinsic::assume))
    for (User *U : Assume->users())
      if (auto *CI = dyn_cast<CallInst>(U))
        (void)ACT.getAssumptionCache(*CI->getFunction()).assumptions();
  SmallPtrSet<const TargetSubtargetInfo *, 4> Subtargets;
  for (Function *F : Fns)
    Subtargets.insert(TM.getSubtargetImpl(*F));
  TargetLibraryInfoImpl TLII(TM.getTargetTriple());
  for (Function &F : M) {
    (void)F.arg_begin();
    (void)TLII.getLibFunc(F);
  }
  for (const TargetSubtargetInfo *ST : Subtargets)
    for (Function &F : M)
      if (F.isIntrinsic())
        (void)ST->isIntrinsicSupported(F.getIntrinsicID());
  return Subtargets;
}

bool IRRunPass::runOnModule(Module &M) {
  std::vector<Function *> Order;
  for (Function &F : M)
    if (!F.isDeclaration())
      Order.push_back(&F);
  unsigned N = Order.size();
  if (!N)
    return false;
  const TargetMachine &TM = *P->TM;
  // Remarks come out in the order in which functions are compiled; the
  // passes' value names would change the context's name table, whose readers
  // do not lock.
  LLVMContext &Ctx = M.getContext();
  unsigned Threads = Ctx.getDiagHandlerPtr()->isAnyRemarkEnabled() ||
                             !Ctx.shouldDiscardValueNames()
                         ? 1
                         : P->Threads;
  Threads = std::min(Threads, N);

  fillSharedCaches(M, TM, Order, getAnalysis<AssumptionCacheTracker>());
  std::vector<std::unique_ptr<legacy::FunctionPassManager>> Workers;
  for (unsigned W = 0; W != Threads; ++W) {
    Workers.push_back(P->Factory(M, *this, Range));
    Workers.back()->doInitialization();
  }

  // Passes read the bodies of direct callees (CodeGenPrepare: a callee that
  // returns one global): a function starts after its callees and callers that
  // come before it in the order are done, so it reads a callee's body as the
  // serial run does, after the callee's passes for a callee before it and
  // before them for a callee after it.
  std::vector<SmallVector<unsigned, 2>> After(N);
  if (Threads > 1) {
    DenseMap<const Function *, unsigned> Index;
    Index.reserve(N);
    for (unsigned I = 0; I != N; ++I)
      Index[Order[I]] = I;
    for (unsigned I = 0; I != N; ++I)
      for (const BasicBlock &BB : *Order[I])
        for (const Instruction &Inst : BB)
          if (const auto *CB = dyn_cast<CallBase>(&Inst)) {
            auto It = Index.find(dyn_cast<Function>(
                CB->getCalledOperand()->stripPointerCasts()));
            if (It == Index.end() || It->second == I)
              continue;
            if (It->second < I)
              After[I].push_back(It->second);
            else
              After[It->second].push_back(I);
          }
  }

  // Which functions are done, and how many at the start of the order are.
  std::mutex DoneMutex;
  std::condition_variable DoneCV;
  std::vector<bool> Done(N);
  unsigned DonePrefix = 0;
  std::atomic<unsigned> Next{0};
  std::vector<SmallVector<std::pair<DiagnosticSeverity, std::string>, 0>>
      Diags(N);

  ConcurrentIRPhase Phase(M, [&](unsigned I) {
    std::unique_lock<std::mutex> Lock(DoneMutex);
    DoneCV.wait(Lock, [&] { return DonePrefix >= I; });
  });
  auto Work = [&](unsigned W) {
    InIRPhase = Threads > 1;
    for (unsigned I; (I = Next.fetch_add(1)) < N;) {
      // Every function before this one has started, so the functions it
      // waits for get done.
      if (!After[I].empty()) {
        std::unique_lock<std::mutex> Lock(DoneMutex);
        DoneCV.wait(Lock, [&] {
          return all_of(After[I], [&](unsigned J) { return Done[J]; });
        });
      }
      CurIdx = I;
      if (Threads > 1)
        Phase.setFunction(I, Order[I]);
      Workers[W]->run(*Order[I]);
      if (Threads > 1)
        Phase.setFunction(~0u, nullptr);
      CurIdx = ~0u;
      {
        std::lock_guard<std::mutex> Lock(DoneMutex);
        Done[I] = true;
        while (DonePrefix < N && Done[DonePrefix])
          ++DonePrefix;
      }
      DoneCV.notify_all();
    }
    InIRPhase = false;
  };

  if (Threads == 1) {
    Work(0);
  } else {
    M.getContext().setConcurrent(true, [&Diags](const DiagnosticInfo &DI) {
      std::string Text;
      raw_string_ostream OS(Text);
      DiagnosticPrinterRawOStream DP(OS);
      DI.print(DP);
      assert(CurIdx != ~0u && "diagnostic outside a function's passes");
      Diags[CurIdx].emplace_back(DI.getSeverity(), std::move(Text));
    });
    std::vector<llvm::thread> Pool;
    for (unsigned W = 1; W != Threads; ++W)
      Pool.emplace_back(std::optional<unsigned>(16u << 20), Work, W);
    Work(0);
    for (llvm::thread &T : Pool)
      T.join();
    Phase.end();
    M.getContext().setConcurrent(false);
  }

  for (std::unique_ptr<legacy::FunctionPassManager> &FPM : Workers)
    FPM->doFinalization();
  for (unsigned I = 0; I != N; ++I)
    for (auto &[Severity, Text] : Diags[I])
      M.getContext().diagnose(DiagnosticInfoGeneric(Text, Severity));
  return true;
}

bool RunPass::runOnModule(Module &M) {
  MachineModuleInfo &MMI = getAnalysis<MachineModuleInfoWrapperPass>().getMMI();
  PhysicalRegisterUsageInfo &PRUI =
      getAnalysis<PhysicalRegisterUsageInfoWrapperLegacy>().getPRUI();
  const TargetMachine &TM = MMI.getTarget();
  std::vector<Function *> &Order = P->Order;
  unsigned N = Order.size();
  if (!N)
    return false;

  Phase Ph;
  Ph.N = N;

  // The serial pipeline creates each MachineFunction when its first machine
  // pass runs, in this order.
  for (Function *F : Order)
    if (!F->hasAvailableExternallyLinkage())
      MMI.getOrCreateMachineFunction(*F);
  unsigned Threads = needsSerial(M) ? 1 : std::max(1u, P->Threads);
  Threads = std::min(Threads, N);

  Ph.Index.reserve(N);
  for (unsigned I = 0; I != N; ++I)
    Ph.Index[Order[I]] = I;
  Ph.State.reset(new std::atomic<uint8_t>[N]);
  Ph.Missing.reset(new std::atomic<unsigned>[N]);
  for (unsigned I = 0; I != N; ++I)
    Ph.State[I].store(Pending, std::memory_order_relaxed);
  Ph.Users.resize(N);
  Ph.Attrs.resize(N);
  Ph.Uses.resize(N);
  Ph.Diags.resize(N);
  predictReads(M, Ph, Order);
  for (unsigned I = 0; I != N; ++I)
    if (!Ph.Missing[I].load(std::memory_order_relaxed))
      Ph.Ready.push_back(I);
  std::make_heap(Ph.Ready.begin(), Ph.Ready.end(), std::greater<unsigned>());

  // Each function's IPRA mask slot: a function stores only its own mask, and
  // the map does not change while the threads run.
  PRUI.setTargetMachine(TM);
  for (Function *F : Order)
    PRUI.storeUpdateRegUsageInfo(*F, {});
  // The shared caches, and the subtargets' registers' alias lists.
  for (const TargetSubtargetInfo *ST : fillSharedCaches(
           M, TM, Order, getAnalysis<AssumptionCacheTracker>()))
    ST->getRegisterInfo()->precomputeAliasCaches();
  TM.getMCRegisterInfo().precomputeAliasCaches();

  // Each thread's pipelines: one per depth of compiling a function that
  // another one read.
  std::vector<SmallVector<std::unique_ptr<legacy::FunctionPassManager>, 1>>
      Workers(Threads);
  auto PipelineAt = [&](unsigned W,
                        unsigned Depth) -> legacy::FunctionPassManager & {
    auto &Stack = Workers[W];
    if (Depth >= Stack.size()) {
      std::lock_guard<std::mutex> Lock(Ph.ModuleMutex);
      while (Stack.size() <= Depth) {
        Stack.push_back(P->Factory(M, *this, 0));
        Stack.back()->doInitialization();
      }
    }
    return *Stack[Depth];
  };
  for (unsigned W = 0; W != Threads; ++W)
    PipelineAt(W, 0);

  Ph.Compile = [&](unsigned I) {
    unsigned SavedIdx = CurIdx, SavedDepth = CurDepth;
    CurDepth = SavedIdx == ~0u ? 0 : SavedDepth + 1;
    legacy::FunctionPassManager &FPM = PipelineAt(CurWorker, CurDepth);
    CurIdx = I;
    FPM.run(*Order[I]);
    CurIdx = SavedIdx;
    CurDepth = SavedDepth;
    Ph.finish(I);
  };
  auto Work = [&](unsigned W) {
    Active = &Ph;
    CurWorker = W;
    for (unsigned I; (I = Ph.next()) != ~0u;) {
      uint8_t Expected = Pending;
      if (Ph.State[I].compare_exchange_strong(Expected, Running))
        Ph.Compile(I);
    }
    Active = nullptr;
  };

  Ph.Concurrent = Threads > 1;
  if (Ph.Concurrent) {
    M.getContext().setConcurrent(true, [](const DiagnosticInfo &DI) {
      std::string Text;
      raw_string_ostream OS(Text);
      DiagnosticPrinterRawOStream DP(OS);
      DI.print(DP);
      assert(CurIdx != ~0u && "diagnostic outside a function's compilation");
      Active->Diags[CurIdx].emplace_back(DI.getSeverity(), std::move(Text));
    });
    MMI.setConcurrent(true);
    MMI.getContext().setConcurrent(true);
  }
  if (Threads == 1) {
    Work(0);
  } else {
    std::vector<llvm::thread> Pool;
    for (unsigned W = 1; W != Threads; ++W)
      Pool.emplace_back(std::optional<unsigned>(16u << 20), Work, W);
    Work(0);
    for (llvm::thread &T : Pool)
      T.join();
  }
  if (Ph.Concurrent) {
    M.getContext().setConcurrent(false);
    MMI.setConcurrent(false);
    MMI.getContext().setConcurrent(false);
  }

  for (auto &Stack : Workers)
    for (std::unique_ptr<legacy::FunctionPassManager> &FPM : Stack)
      FPM->doFinalization();
  Workers.clear();
  for (unsigned I = 0; I != N; ++I)
    for (const std::string &Kind : Ph.Attrs[I])
      Order[I]->addFnAttr(Kind);
  for (unsigned I = 0; I != N; ++I)
    for (auto &[Severity, Text] : Ph.Diags[I])
      M.getContext().diagnose(DiagnosticInfoGeneric(Text, Severity));
  // The serial pipeline creates (names, appends and defines) each function
  // created on first use at its first use.
  std::vector<bool> Placed(Ph.Created.size());
  for (unsigned I = 0; I != N; ++I)
    for (unsigned C : Ph.Uses[I])
      if (!Placed[C]) {
        Placed[C] = true;
        Phase::CreatedOnUse &H = Ph.Created[C];
        M.getFunctionList().push_back(H.F);
        H.F->setName(H.Name);
        H.Define(*H.F);
      }
  return true;
}
