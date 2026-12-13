//==--- llvm/CodeGen/ReachingDefAnalysis.h - Reaching Def Analysis -*- C++ -*---==//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
/// \file Reaching Defs Analysis pass.
///
/// This pass tracks for each instruction what is the "closest" reaching def of
/// a given register. It is used by BreakFalseDeps (for clearance calculation)
/// and ExecutionDomainFix (for arbitrating conflicting domains).
///
/// Note that this is different from the usual definition notion of liveness.
/// The CPU doesn't care whether or not we consider a register killed.
///
//
//===----------------------------------------------------------------------===//

#ifndef LLVM_CODEGEN_REACHINGDEFANALYSIS_H
#define LLVM_CODEGEN_REACHINGDEFANALYSIS_H

#include "llvm/ADT/DenseMap.h"
#include "llvm/ADT/SmallVector.h"
#include "llvm/CodeGen/LoopTraversal.h"
#include "llvm/CodeGen/MachineFunctionPass.h"
#include "llvm/InitializePasses.h"

namespace llvm {

class MachineBasicBlock;
class MachineInstr;

/// This class provides the reaching def analysis.
///
/// The storage is a few flat arrays per function, kept across functions:
/// block-by-unit tables for the def reaching each block and the defs leaving
/// it, and one array of the defs made inside blocks, sorted by unit within
/// each block.
class ReachingDefInfo {
private:
  /// A def of a register unit inside a block, numbered from the block start.
  struct UnitDef {
    unsigned Unit;
    int Instr;
  };

  MachineFunction *MF = nullptr;
  const TargetRegisterInfo *TRI = nullptr;
  LoopTraversal::TraversalOrder TraversedMBBOrder;
  unsigned NumRegUnits = 0;

  /// Instruction that defined each register unit, relative to the beginning
  /// of the current basic block.
  SmallVector<int, 0> LiveRegs;

  /// Row MBBNumber holds the clearance of every unit at the end of that block,
  /// relative to its end (so negative). Note that this is different from the
  /// usual definition notion of liveness. The CPU doesn't care whether or not
  /// we consider a register killed.
  SmallVector<int, 0> OutRegs;
  /// Whether a block's OutRegs row is filled.
  SmallVector<bool, 0> HasOutRegs;

  /// Row MBBNumber holds, per unit, the def reaching the block from its
  /// predecessors (negative: relative to the block start) or
  /// ReachingDefDefaultVal.
  SmallVector<int, 0> InDefs;

  /// Defs inside blocks; block MBBNumber owns
  /// [LocalDefsBegin[MBBNumber], LocalDefsEnd[MBBNumber]), sorted by unit and
  /// then instruction.
  SmallVector<UnitDef, 0> LocalDefs;
  SmallVector<unsigned, 0> LocalDefsBegin;
  SmallVector<unsigned, 0> LocalDefsEnd;

  /// Current instruction number.
  /// The first instruction in each basic block is 0.
  int CurInstr = -1;

  /// Maps instructions to their instruction Ids, relative to the beginning of
  /// their basic blocks.
  DenseMap<MachineInstr *, int> InstIds;

  /// Default values are 'nothing happened a long time ago'.
  static constexpr int ReachingDefDefaultVal = -(1 << 21);
  /// Special values for function live-ins.
  static constexpr int FunctionLiveInMarker = -1;

public:
  LLVM_ABI ReachingDefInfo();
  LLVM_ABI ReachingDefInfo(ReachingDefInfo &&);
  LLVM_ABI ~ReachingDefInfo();

  LLVM_ABI void run(MachineFunction &mf);
  LLVM_ABI void releaseMemory();

  /// Initialize data structures.
  LLVM_ABI void init();

  /// Traverse the machine function, mapping definitions.
  LLVM_ABI void traverse();

  /// Provides the instruction id of the closest reaching def instruction of
  /// Reg that reaches MI, relative to the begining of MI's basic block.
  /// Note that Reg may represent a stack slot.
  LLVM_ABI int getReachingDef(MachineInstr *MI, Register Reg) const;

  /// Provides the clearance - the number of instructions since the closest
  /// reaching def instruction of Reg that reaches MI.
  LLVM_ABI int getClearance(MachineInstr *MI, Register Reg) const;

private:
  /// Set up LiveRegs by merging predecessor live-out values.
  void enterBasicBlock(MachineBasicBlock *MBB);

  /// Update live-out values.
  void leaveBasicBlock(MachineBasicBlock *MBB);

  /// Process the given basic block.
  void processBasicBlock(const LoopTraversal::TraversedMBBInfo &TraversedMBB);

  /// Process block that is part of a loop again.
  void reprocessBasicBlock(MachineBasicBlock *MBB);

  /// Update def-ages for registers defined by MI.
  void processDefs(MachineInstr *);
};

class LLVM_ABI ReachingDefInfoWrapperPass : public MachineFunctionPass {
  ReachingDefInfo RDI;

public:
  static char ID;

  ReachingDefInfoWrapperPass();

  void getAnalysisUsage(AnalysisUsage &AU) const override;
  MachineFunctionProperties getRequiredProperties() const override;
  bool runOnMachineFunction(MachineFunction &F) override;
  void releaseMemory() override { RDI.releaseMemory(); }

  ReachingDefInfo &getRDI() { return RDI; }
  const ReachingDefInfo &getRDI() const { return RDI; }
};

} // namespace llvm

#endif // LLVM_CODEGEN_REACHINGDEFANALYSIS_H
