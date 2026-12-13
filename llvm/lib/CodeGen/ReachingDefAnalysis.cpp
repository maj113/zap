//===---- ReachingDefAnalysis.cpp - Reaching Def Analysis ---*- C++ -*-----===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "llvm/CodeGen/ReachingDefAnalysis.h"
#include "llvm/CodeGen/TargetRegisterInfo.h"
#include "llvm/CodeGen/TargetSubtargetInfo.h"
#include "llvm/Support/Debug.h"

using namespace llvm;

#define DEBUG_TYPE "reaching-defs-analysis"

INITIALIZE_PASS(ReachingDefInfoWrapperPass, DEBUG_TYPE,
                "Reaching Definitions Analysis", false, true)

char ReachingDefInfoWrapperPass::ID = 0;

ReachingDefInfoWrapperPass::ReachingDefInfoWrapperPass()
    : MachineFunctionPass(ID) {}

ReachingDefInfo::ReachingDefInfo() = default;
ReachingDefInfo::ReachingDefInfo(ReachingDefInfo &&) = default;
ReachingDefInfo::~ReachingDefInfo() = default;

void ReachingDefInfoWrapperPass::getAnalysisUsage(AnalysisUsage &AU) const {
  AU.setPreservesAll();
  MachineFunctionPass::getAnalysisUsage(AU);
}

MachineFunctionProperties
ReachingDefInfoWrapperPass::getRequiredProperties() const {
  return MachineFunctionProperties().setNoVRegs();
}

void ReachingDefInfo::enterBasicBlock(MachineBasicBlock *MBB) {
  unsigned MBBNumber = MBB->getNumber();
  assert(MBBNumber < HasOutRegs.size() && "Unexpected basic block number.");
  int *In = &InDefs[MBBNumber * NumRegUnits];
  LocalDefsBegin[MBBNumber] = LocalDefs.size();

  // Reset instruction counter in each basic block.
  CurInstr = 0;

  // This is the entry block.
  if (MBB == &MBB->getParent()->front()) {
    LiveRegs.assign(NumRegUnits, ReachingDefDefaultVal);
    for (const auto &LI : MBB->liveins()) {
      for (MCRegUnit Unit : TRI->regunits(LI.PhysReg)) {
        // Treat function live-ins as if they were defined just before the first
        // instruction.  Usually, function arguments are set up immediately
        // before the call.
        LiveRegs[static_cast<unsigned>(Unit)] = FunctionLiveInMarker;
        In[static_cast<unsigned>(Unit)] = FunctionLiveInMarker;
      }
    }
    LLVM_DEBUG(dbgs() << printMBBReference(*MBB) << ": entry\n");
    return;
  }

  // Try to coalesce live-out registers from predecessors.
  bool Initialized = false;
  for (MachineBasicBlock *pred : MBB->predecessors()) {
    unsigned PredNumber = pred->getNumber();
    // A backedge from a block we haven't processed yet.
    if (!HasOutRegs[PredNumber])
      continue;
    const int *Incoming = &OutRegs[PredNumber * NumRegUnits];

    // Directly copy over the reg infos for the first predecessor.
    if (!Initialized) {
      LiveRegs.assign(Incoming, Incoming + NumRegUnits);
      Initialized = true;
      continue;
    }

    // Find the most recent reaching definition from a predecessor.
    for (unsigned Unit = 0; Unit != NumRegUnits; ++Unit)
      LiveRegs[Unit] = std::max(LiveRegs[Unit], Incoming[Unit]);
  }

  // The most recent reaching definition we found reaches the block.
  if (Initialized)
    llvm::copy(LiveRegs, In);
  else
    LiveRegs.assign(NumRegUnits, ReachingDefDefaultVal);
}

void ReachingDefInfo::leaveBasicBlock(MachineBasicBlock *MBB) {
  unsigned MBBNumber = MBB->getNumber();
  assert(MBBNumber < HasOutRegs.size() && "Unexpected basic block number.");

  // The block's defs were appended in instruction order; order them by unit.
  UnitDef *Begin = LocalDefs.begin() + LocalDefsBegin[MBBNumber];
  llvm::sort(Begin, LocalDefs.end(), [](const UnitDef &A, const UnitDef &B) {
    return A.Unit < B.Unit || (A.Unit == B.Unit && A.Instr < B.Instr);
  });
  LocalDefsEnd[MBBNumber] = LocalDefs.size();

  // Save register clearances at end of MBB - used by enterBasicBlock().
  // While processing the basic block, we kept `Def` relative to the start
  // of the basic block for convenience. However, future use of this information
  // only cares about the clearance from the end of the block, so adjust
  // everything to be relative to the end of the basic block.
  int *Out = &OutRegs[MBBNumber * NumRegUnits];
  for (unsigned Unit = 0; Unit != NumRegUnits; ++Unit)
    Out[Unit] = LiveRegs[Unit] == ReachingDefDefaultVal
                    ? ReachingDefDefaultVal
                    : LiveRegs[Unit] - CurInstr;
  HasOutRegs[MBBNumber] = true;
}

void ReachingDefInfo::processDefs(MachineInstr *MI) {
  assert(!MI->isDebugInstr() && "Won't process debug instructions");

  for (auto &MO : MI->operands()) {
    if (!MO.isReg() || !MO.getReg() || !MO.isDef())
      continue;
    for (MCRegUnit Unit : TRI->regunits(MO.getReg().asMCReg())) {
      // This instruction explicitly defines the current reg unit.
      LLVM_DEBUG(dbgs() << printRegUnit(Unit, TRI) << ":\t" << CurInstr << '\t'
                        << *MI);

      // How many instructions since this reg unit was last written?
      if (LiveRegs[static_cast<unsigned>(Unit)] != CurInstr) {
        LiveRegs[static_cast<unsigned>(Unit)] = CurInstr;
        LocalDefs.push_back({static_cast<unsigned>(Unit), CurInstr});
      }
    }
  }
  InstIds[MI] = CurInstr;
  ++CurInstr;
}

void ReachingDefInfo::reprocessBasicBlock(MachineBasicBlock *MBB) {
  unsigned MBBNumber = MBB->getNumber();
  assert(MBBNumber < HasOutRegs.size() && "Unexpected basic block number.");
  int *In = &InDefs[MBBNumber * NumRegUnits];
  int *Out = &OutRegs[MBBNumber * NumRegUnits];

  // Count number of non-debug instructions for end of block adjustment.
  auto NonDbgInsts =
    instructionsWithoutDebug(MBB->instr_begin(), MBB->instr_end());
  int NumInsts = std::distance(NonDbgInsts.begin(), NonDbgInsts.end());

  // When reprocessing a block, the only thing we need to do is check whether
  // there is now a more recent incoming reaching definition from a predecessor.
  for (MachineBasicBlock *pred : MBB->predecessors()) {
    unsigned PredNumber = pred->getNumber();
    // Dead predecessors have no live-out row.
    if (!HasOutRegs[PredNumber])
      continue;
    const int *Incoming = &OutRegs[PredNumber * NumRegUnits];

    for (unsigned Unit = 0; Unit != NumRegUnits; ++Unit) {
      int Def = Incoming[Unit];
      // Keep the more recent reaching def from a predecessor.
      if (Def == ReachingDefDefaultVal ||
          (In[Unit] != ReachingDefDefaultVal && In[Unit] >= Def))
        continue;
      In[Unit] = Def;

      // Update reaching def at end of BB. Keep in mind that these are
      // adjusted relative to the end of the basic block.
      if (Out[Unit] < Def - NumInsts)
        Out[Unit] = Def - NumInsts;
    }
  }
}

void ReachingDefInfo::processBasicBlock(
    const LoopTraversal::TraversedMBBInfo &TraversedMBB) {
  MachineBasicBlock *MBB = TraversedMBB.MBB;
  LLVM_DEBUG(dbgs() << printMBBReference(*MBB)
                    << (!TraversedMBB.IsDone ? ": incomplete\n"
                                             : ": all preds known\n"));

  if (!TraversedMBB.PrimaryPass) {
    // Reprocess MBB that is part of a loop.
    reprocessBasicBlock(MBB);
    return;
  }

  enterBasicBlock(MBB);
  for (MachineInstr &MI :
       instructionsWithoutDebug(MBB->instr_begin(), MBB->instr_end()))
    processDefs(&MI);
  leaveBasicBlock(MBB);
}

void ReachingDefInfo::run(MachineFunction &mf) {
  MF = &mf;
  TRI = MF->getSubtarget().getRegisterInfo();
  LLVM_DEBUG(dbgs() << "********** REACHING DEFINITION ANALYSIS **********\n");
  init();
  traverse();
}

bool ReachingDefInfoWrapperPass::runOnMachineFunction(MachineFunction &mf) {
  RDI.run(mf);
  return false;
}

void ReachingDefInfo::releaseMemory() {
  // Keep the arrays' storage for the next function.
  InstIds.clear();
  LocalDefs.clear();
}

void ReachingDefInfo::init() {
  NumRegUnits = TRI->getNumRegUnits();
  unsigned NumBlockIDs = MF->getNumBlockIDs();
  unsigned NumInstrs = 0;
  for (const MachineBasicBlock &MBB : *MF)
    NumInstrs += MBB.size();
  InstIds.clear();
  InstIds.reserve(NumInstrs);
  LocalDefs.clear();
  LiveRegs.clear();
  OutRegs.resize_for_overwrite(NumBlockIDs * NumRegUnits);
  HasOutRegs.assign(NumBlockIDs, false);
  InDefs.assign(NumBlockIDs * NumRegUnits, ReachingDefDefaultVal);
  // Blocks never entered (dead or unnumbered) own an empty range.
  LocalDefsBegin.assign(NumBlockIDs, 0);
  LocalDefsEnd.assign(NumBlockIDs, 0);
  LoopTraversal Traversal;
  TraversedMBBOrder = Traversal.traverse(*MF);
}

void ReachingDefInfo::traverse() {
  // Traverse the basic blocks.
  for (LoopTraversal::TraversedMBBInfo TraversedMBB : TraversedMBBOrder)
    processBasicBlock(TraversedMBB);
}

int ReachingDefInfo::getReachingDef(MachineInstr *MI, Register Reg) const {
  assert(InstIds.count(MI) && "Unexpected machine instruction.");
  assert(Reg.isPhysical() && "Only physical registers are tracked.");
  int InstId = InstIds.lookup(MI);
  unsigned MBBNumber = MI->getParent()->getNumber();
  assert(MBBNumber < HasOutRegs.size() && "Unexpected basic block number.");
  const int *In = &InDefs[MBBNumber * NumRegUnits];
  const UnitDef *Begin = LocalDefs.begin() + LocalDefsBegin[MBBNumber];
  const UnitDef *End = LocalDefs.begin() + LocalDefsEnd[MBBNumber];
  int LatestDef = ReachingDefDefaultVal;

  for (MCRegUnit RegUnit : TRI->regunits(Reg)) {
    unsigned Unit = static_cast<unsigned>(RegUnit);
    // The unit's last def inside the block before MI, else the def reaching
    // the block (always before MI).
    const UnitDef *After = llvm::lower_bound(
        ArrayRef<UnitDef>(Begin, End), UnitDef{Unit, InstId},
        [](const UnitDef &A, const UnitDef &B) {
          return A.Unit < B.Unit || (A.Unit == B.Unit && A.Instr < B.Instr);
        });
    int Def = After != Begin && After[-1].Unit == Unit ? After[-1].Instr
                                                        : In[Unit];
    LatestDef = std::max(LatestDef, Def);
  }
  return LatestDef;
}

int ReachingDefInfo::getClearance(MachineInstr *MI, Register Reg) const {
  assert(InstIds.count(MI) && "Unexpected machine instruction.");
  return InstIds.lookup(MI) - getReachingDef(MI, Reg);
}
