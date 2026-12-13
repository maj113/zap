//===-- BlockCoverageInference.h - Minimal Execution Coverage ---*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
///
/// \file
/// This file finds the minimum set of blocks on a CFG that must be instrumented
/// to infer execution coverage for the whole graph.
///
//===----------------------------------------------------------------------===//

#ifndef LLVM_TRANSFORMS_INSTRUMENTATION_BLOCKCOVERAGEINFERENCE_H
#define LLVM_TRANSFORMS_INSTRUMENTATION_BLOCKCOVERAGEINFERENCE_H

#include "llvm/ADT/ArrayRef.h"
#include "llvm/ADT/DenseMap.h"
#include "llvm/ADT/SetVector.h"
#include "llvm/Support/Compiler.h"
#include "llvm/Support/raw_ostream.h"
#include <string>

namespace llvm {

class Function;
class BasicBlock;
class BlockCoverageInference {
public:
  using BlockSet = SmallSetVector<const BasicBlock *, 4>;

  LLVM_ABI BlockCoverageInference(const Function &F, bool ForceInstrumentEntry);

  /// \return true if \p BB should be instrumented for coverage.
  LLVM_ABI bool shouldInstrumentBlock(const BasicBlock &BB) const;

  /// \return the set of blocks \p Deps such that \p BB is covered iff any
  /// blocks in \p Deps are covered.
  LLVM_ABI BlockSet getDependencies(const BasicBlock &BB) const;

  /// \return a hash that depends on the set of instrumented blocks.
  LLVM_ABI uint64_t getInstrumentedBlocksHash() const;

  /// Dump the inference graph.
  LLVM_ABI void dump(raw_ostream &OS) const;


private:
  const Function &F;
  bool ForceInstrumentEntry;

  /// Maps blocks to a minimal list of predecessors that can be used to infer
  /// this block's coverage.
  DenseMap<const BasicBlock *, BlockSet> PredecessorDependencies;

  /// Maps blocks to a minimal list of successors that can be used to infer
  /// this block's coverage.
  DenseMap<const BasicBlock *, BlockSet> SuccessorDependencies;

  /// Compute \p PredecessorDependencies and \p SuccessorDependencies.
  void findDependencies();

  /// Find the set of basic blocks that are reachable from \p Start without the
  /// basic block \p Avoid.
  void getReachableAvoiding(const BasicBlock &Start, const BasicBlock &Avoid,
                            bool IsForward, BlockSet &Reachable) const;

  LLVM_ABI static std::string getBlockNames(ArrayRef<const BasicBlock *> BBs);
  static std::string getBlockNames(BlockSet BBs) {
    return getBlockNames(ArrayRef<const BasicBlock *>(BBs.begin(), BBs.end()));
  }
};

} // end namespace llvm

#endif // LLVM_TRANSFORMS_INSTRUMENTATION_BLOCKCOVERAGEINFERENCE_H
