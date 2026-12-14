//===- MustExecute.h - Is an instruction known to execute--------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
/// \file
/// Contains a collection of routines for determining if a given instruction is
/// guaranteed to execute if a given point in control flow is reached. The most
/// common example is an instruction within a loop being provably executed if we
/// branch to the header of it's containing loop.
///
/// The loop-centric interface derives from LoopSafetyInfo; please refer to the
/// class comments for more information.
///
//===----------------------------------------------------------------------===//

#ifndef LLVM_ANALYSIS_MUSTEXECUTE_H
#define LLVM_ANALYSIS_MUSTEXECUTE_H

#include "llvm/ADT/DenseMap.h"
#include "llvm/ADT/DenseSet.h"
#include "llvm/Analysis/InstructionPrecedenceTracking.h"
#include "llvm/IR/EHPersonalities.h"
#include "llvm/IR/PassManager.h"
#include "llvm/Support/Compiler.h"
#include "llvm/Support/DeferredObject.h"
#include <functional>
#include <optional>

namespace llvm {

class BasicBlock;
class DominatorTree;
class Loop;
class LoopInfo;
class PostDominatorTree;
class raw_ostream;

/// Captures loop safety information.
/// It keep information for loop blocks may throw exception or otherwise
/// exit abnormally on any iteration of the loop which might actually execute
/// at runtime.  The primary way to consume this information is via
/// isGuaranteedToExecute below, but some callers bailout or fallback to
/// alternate reasoning if a loop contains any implicit control flow.
/// NOTE: LoopSafetyInfo contains cached information regarding loops and their
/// particular blocks. Cached information may not be valid after control flow
/// changes.
class LoopSafetyInfo {
  // Used to update funclet bundle operands.
  mutable DeferredObject<DenseMap<BasicBlock *, ColorVector>> BlockColors;

  // Cache whether (the start of) this block is guaranteed to execute if the
  // loop is entered.
  mutable DenseMap<const BasicBlock *, bool> GuaranteedToExecute;

  bool allLoopPathsLeadToBlockImpl(const BasicBlock *BB,
                                   const DominatorTree *DT) const;

  /// Computes block colors.
  void computeBlockColors() const;

protected:
  const Loop *CurLoop;

public:
  /// Returns block colors map that is used to update funclet operand bundles.
  LLVM_ABI const DenseMap<BasicBlock *, ColorVector> &getBlockColors() const;

  /// Copy colors of block \p Old into the block \p New.
  LLVM_ABI void copyColors(BasicBlock *New, BasicBlock *Old);

  /// Returns true iff the block \p BB potentially may throw exception. It can
  /// be false-positive in cases when we want to avoid complex analysis.
  virtual bool blockMayThrow(const BasicBlock *BB) const = 0;

  /// Returns true iff any block of the loop for which this info is contains an
  /// instruction that may throw or otherwise exit abnormally.
  virtual bool anyBlockMayThrow() const = 0;

  /// Return true if we must reach the block \p BB under assumption that the
  /// loop is entered.
  LLVM_ABI bool allLoopPathsLeadToBlock(const BasicBlock *BB,
                                        const DominatorTree *DT) const;

  /// Returns true if the instruction in a loop is guaranteed to execute at
  /// least once (under the assumption that the loop is entered).
  virtual bool isGuaranteedToExecute(const Instruction &Inst,
                                     const DominatorTree *DT) const = 0;

  LoopSafetyInfo(const Loop *CurLoop) : CurLoop(CurLoop) {}

  virtual ~LoopSafetyInfo() = default;
};


/// Simple and conservative implementation of LoopSafetyInfo that can give
/// false-positive answers to its queries in order to avoid complicated
/// analysis.
class LLVM_ABI SimpleLoopSafetyInfo : public LoopSafetyInfo {
  bool MayThrow = false;       // The current loop contains an instruction which
                               // may throw.
  bool HeaderMayThrow = false; // Same as previous, but specific to loop header

  void computeLoopSafetyInfo();

public:
  explicit SimpleLoopSafetyInfo(const Loop *L) : LoopSafetyInfo(L) {
    computeLoopSafetyInfo();
  }

  bool blockMayThrow(const BasicBlock *BB) const override;

  bool anyBlockMayThrow() const override;

  bool isGuaranteedToExecute(const Instruction &Inst,
                             const DominatorTree *DT) const override;
};

/// This implementation of LoopSafetyInfo use ImplicitControlFlowTracking to
/// give precise answers on "may throw" queries. This implementation uses cache
/// that should be invalidated by calling the methods insertInstructionTo and
/// removeInstruction whenever we modify a basic block's contents by adding or
/// removing instructions.
class LLVM_ABI ICFLoopSafetyInfo : public LoopSafetyInfo {
  bool MayThrow = false;       // The current loop contains an instruction which
                               // may throw.
  // Contains information about implicit control flow in this loop's blocks.
  mutable ImplicitControlFlowTracking ICF;
  // Contains information about instruction that may possibly write memory.
  mutable MemoryWriteTracking MW;

  void computeLoopSafetyInfo();

public:
  explicit ICFLoopSafetyInfo(const Loop *L) : LoopSafetyInfo(L) {
    computeLoopSafetyInfo();
  }

  bool blockMayThrow(const BasicBlock *BB) const override;

  bool anyBlockMayThrow() const override;

  bool isGuaranteedToExecute(const Instruction &Inst,
                             const DominatorTree *DT) const override;

  /// Returns true if we could not execute a memory-modifying instruction before
  /// we enter \p BB under assumption that the loop is entered.
  bool doesNotWriteMemoryBefore(const BasicBlock *BB) const;

  /// Returns true if we could not execute a memory-modifying instruction before
  /// we execute \p I under assumption that the loop is entered.
  bool doesNotWriteMemoryBefore(const Instruction &I) const;

  /// Inform the safety info that we are planning to insert a new instruction
  /// \p Inst into the basic block \p BB. It will make all cache updates to keep
  /// it correct after this insertion.
  void insertInstructionTo(const Instruction *Inst, const BasicBlock *BB);

  /// Inform safety info that we are planning to remove the instruction \p Inst
  /// from its block. It will make all cache updates to keep it correct after
  /// this removal.
  void removeInstruction(const Instruction *Inst);
};

} // namespace llvm

#endif
