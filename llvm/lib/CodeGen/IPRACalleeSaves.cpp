//===-- IPRACalleeSaves.cpp - Callee saves that no caller needs -----------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// llvm-pe: under IPRA, functions are compiled callees first, so that each call
// gets its callee's register mask. A callee still saves every callee-saved
// register that it writes, because its callers are not compiled yet. Once
// every function is compiled (the machine outliner keeps them all), this pass
// finds the saves that no caller needs and has the target remove them.
//
// A callee-saved register R of a function F needs its save when some caller
// keeps a value in R across a call of F (R is live after the call and the call
// does not define it), when R is reserved in the caller (a frame or base
// pointer), or, transitively, when a caller that does not save R itself needs
// R preserved, or when F is the caller's tail call. A function that the
// module does not see all callers of (not local, address taken, or called by
// invoke) needs every save. The needs grow to a fixed point over the call
// graph; then each function drops the saves of the registers that no caller
// needs. That does not change what any caller needs: a dropped register is
// one that no caller of F keeps a value in across F.
//
//===----------------------------------------------------------------------===//

#include "llvm/ADT/BitVector.h"
#include "llvm/ADT/DenseMap.h"
#include "llvm/ADT/SmallVector.h"
#include "llvm/CodeGen/LivePhysRegs.h"
#include "llvm/CodeGen/MachineFrameInfo.h"
#include "llvm/CodeGen/MachineFunction.h"
#include "llvm/CodeGen/MachineModuleInfo.h"
#include "llvm/CodeGen/MachineRegisterInfo.h"
#include "llvm/CodeGen/Passes.h"
#include "llvm/CodeGen/TargetFrameLowering.h"
#include "llvm/CodeGen/TargetRegisterInfo.h"
#include "llvm/CodeGen/TargetSubtargetInfo.h"
#include "llvm/IR/GlobalAlias.h"
#include "llvm/IR/Instructions.h"
#include "llvm/IR/Module.h"
#include "llvm/InitializePasses.h"
#include "llvm/Pass.h"

using namespace llvm;

#define DEBUG_TYPE "ipra-callee-saves"

namespace {

class IPRACalleeSaves : public ModulePass {
public:
  static char ID;
  IPRACalleeSaves() : ModulePass(ID) {}

  StringRef getPassName() const override { return "IPRA callee saves"; }

  void getAnalysisUsage(AnalysisUsage &AU) const override {
    AU.addRequired<MachineModuleInfoWrapperPass>();
    AU.setPreservesAll();
    ModulePass::getAnalysisUsage(AU);
  }

  bool runOnModule(Module &M) override;
};

/// One compiled function.
struct Node {
  MachineFunction *MF;
  /// Whether the module sees every call of it.
  bool AllCallsSeen;
  /// The register units of the callee-saved registers that it saves.
  BitVector Saved;
  /// The register units that some caller needs preserved across it.
  BitVector Needed;
  /// The functions that it calls, and whether as its tail call.
  SmallVector<std::pair<unsigned, bool>, 4> Callees;
};

} // namespace

char IPRACalleeSaves::ID = 0;

INITIALIZE_PASS(IPRACalleeSaves, DEBUG_TYPE, "IPRA callee saves", false,
                false)

ModulePass *llvm::createIPRACalleeSavesPass() { return new IPRACalleeSaves(); }

/// The function that a call of \p GV runs (as RegUsageInfoPropagation).
static const Function *calledFunction(const GlobalValue *GV) {
  if (const auto *GA = dyn_cast_or_null<GlobalAlias>(GV)) {
    if (GA->isInterposable())
      return nullptr;
    return calledFunction(
        dyn_cast<GlobalValue>(GA->getAliasee()->stripPointerCasts()));
  }
  return dyn_cast_or_null<Function>(GV);
}

static const Function *calledFunction(const Module &M,
                                      const MachineInstr &MI) {
  for (const MachineOperand &MO : MI.operands()) {
    if (MO.isGlobal())
      return calledFunction(MO.getGlobal());
    if (MO.isSymbol())
      return calledFunction(M.getNamedValue(MO.getSymbolName()));
  }
  return nullptr;
}

static void addUnits(BitVector &Units, MCRegister Reg,
                     const TargetRegisterInfo &TRI) {
  for (MCRegUnit U : TRI.regunits(Reg))
    Units.set(static_cast<unsigned>(U));
}

bool IPRACalleeSaves::runOnModule(Module &M) {
  MachineModuleInfo &MMI = getAnalysis<MachineModuleInfoWrapperPass>().getMMI();
  SmallVector<Node, 0> Nodes;
  DenseMap<const Function *, unsigned> Index;
  for (Function &F : M)
    if (MachineFunction *MF = MMI.getMachineFunction(F)) {
      Index[&F] = Nodes.size();
      Nodes.push_back({MF, false, {}, {}, {}});
    }
  if (Nodes.empty())
    return false;
  const TargetRegisterInfo &TRI =
      *Nodes.front().MF->getSubtarget().getRegisterInfo();
  unsigned NumUnits = TRI.getNumRegUnits();

  for (Node &N : Nodes) {
    MachineFunction &MF = *N.MF;
    const Function &F = MF.getFunction();
    N.AllCallsSeen = F.hasLocalLinkage() && !F.hasAddressTaken() &&
                     all_of(F.users(), IsaPred<CallInst>);
    N.Saved.resize(NumUnits);
    N.Needed.resize(NumUnits);
    if (!N.AllCallsSeen)
      N.Needed.set();
    const MachineFrameInfo &MFI = MF.getFrameInfo();
    if (MFI.isCalleeSavedInfoValid())
      for (const CalleeSavedInfo &I : MFI.getCalleeSavedInfo())
        addUnits(N.Saved, I.getReg(), TRI);
  }

  // The registers live across each call of a module function, and the call
  // graph.
  BitVector Reserved(NumUnits);
  LivePhysRegs Live;
  for (Node &N : Nodes) {
    MachineFunction &MF = *N.MF;
    if (!MF.getFrameInfo().hasCalls() && !MF.getFrameInfo().hasTailCall())
      continue;
    // The callee-saved registers that the caller reserves (artificial
    // registers that share units with real ones are reserved too).
    Reserved.reset();
    const MachineRegisterInfo &MRI = MF.getRegInfo();
    for (const MCPhysReg *R = TRI.getCalleeSavedRegs(&MF); *R; ++R)
      if (MRI.isReserved(*R))
        addUnits(Reserved, *R, TRI);
    for (MachineBasicBlock &MBB : MF) {
      Live.init(TRI);
      Live.addLiveOutsNoPristines(MBB);
      for (MachineInstr &MI : reverse(MBB)) {
        if (MI.isCall()) {
          const Function *Callee = calledFunction(M, MI);
          auto It = Callee ? Index.find(Callee) : Index.end();
          if (It != Index.end()) {
            bool Tail = MI.isReturn();
            N.Callees.push_back({It->second, Tail});
            Node &C = Nodes[It->second];
            if (!Tail && C.AllCallsSeen) {
              C.Needed |= Reserved;
              for (MCPhysReg R : Live)
                if (!MI.modifiesRegister(R, &TRI))
                  addUnits(C.Needed, R, TRI);
            }
          }
        }
        Live.stepBackward(MI);
      }
    }
  }

  // Callers' needs pass through a call (minus what the caller saves itself)
  // and through a tail call, to a fixed point.
  SmallVector<unsigned, 0> Work;
  SmallVector<bool, 0> InWork(Nodes.size(), true);
  for (unsigned I = 0, E = Nodes.size(); I != E; ++I)
    Work.push_back(I);
  BitVector Pass(NumUnits);
  while (!Work.empty()) {
    unsigned I = Work.pop_back_val();
    InWork[I] = false;
    const Node &N = Nodes[I];
    for (auto [C, Tail] : N.Callees) {
      Node &Callee = Nodes[C];
      if (!Callee.AllCallsSeen)
        continue;
      Pass = N.Needed;
      if (!Tail)
        Pass.reset(N.Saved);
      if (!Pass.subsetOf(Callee.Needed)) {
        Callee.Needed |= Pass;
        if (!InWork[C]) {
          InWork[C] = true;
          Work.push_back(C);
        }
      }
    }
  }

  bool Changed = false;
  for (Node &N : Nodes) {
    MachineFunction &MF = *N.MF;
    MachineFrameInfo &MFI = MF.getFrameInfo();
    if (!N.AllCallsSeen || !MFI.isCalleeSavedInfoValid() ||
        MF.getFunction().hasFnAttribute(Attribute::Naked))
      continue;
    BitVector Drop(TRI.getNumRegs());
    for (const CalleeSavedInfo &I : MFI.getCalleeSavedInfo()) {
      bool Needed = false;
      for (MCRegUnit U : TRI.regunits(I.getReg()))
        Needed |= N.Needed.test(static_cast<unsigned>(U));
      if (!Needed)
        Drop.set(I.getReg().id());
    }
    if (Drop.none())
      continue;
    MF.getSubtarget().getFrameLowering()->dropCalleeSaves(MF, Drop);
    if (Drop.none())
      continue;
    llvm::erase_if(MFI.getCalleeSavedInfo(), [&](const CalleeSavedInfo &I) {
      return Drop.test(I.getReg().id());
    });
    Changed = true;
  }
  return Changed;
}
