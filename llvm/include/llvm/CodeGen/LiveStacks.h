//===- LiveStacks.h - Live Stack Slot Analysis ------------------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// This file implements the live stack slot analysis pass. It is analogous to
// live interval analysis except it's analyzing liveness of stack slots rather
// than registers.
//
//===----------------------------------------------------------------------===//

#ifndef LLVM_CODEGEN_LIVESTACKS_H
#define LLVM_CODEGEN_LIVESTACKS_H

#include "llvm/CodeGen/LiveInterval.h"
#include "llvm/CodeGen/MachineFunctionPass.h"
#include "llvm/IR/PassManager.h"
#include <cassert>
#include <memory>

namespace llvm {

class AnalysisUsage;
class MachineFunction;
class Module;
class raw_ostream;
class MCRegisterClass;
using TargetRegisterClass = MCRegisterClass;
class TargetRegisterInfo;

class LiveStacks {
  /// Special pool allocator for VNInfo's (LiveInterval val#).
  ///
  VNInfo::Allocator VNInfoAllocator;

  /// The live interval of each stack slot, indexed by the slot; null for a
  /// slot without one.
  SmallVector<std::unique_ptr<LiveInterval>, 0> S2IMap;

public:
  /// The intervals in slot order, with a null entry for each slot without one.
  ArrayRef<std::unique_ptr<LiveInterval>> slotIntervals() const {
    return S2IMap;
  }

  LLVM_ABI LiveInterval &getOrCreateInterval(int Slot);

  LiveInterval &getInterval(int Slot) const {
    assert(hasInterval(Slot) && "Interval does not exist for stack slot");
    return *S2IMap[Slot];
  }

  bool hasInterval(int Slot) const {
    return unsigned(Slot) < S2IMap.size() && S2IMap[Slot];
  }

  VNInfo::Allocator &getVNInfoAllocator() { return VNInfoAllocator; }
};

class LLVM_ABI LiveStacksWrapperLegacy : public MachineFunctionPass {
  LiveStacks Impl;

public:
  static const PassInfo ID; // Pass identification, replacement for typeid

  LiveStacksWrapperLegacy() : MachineFunctionPass(ID) {}

  LiveStacks &getLS() { return Impl; }
  const LiveStacks &getLS() const { return Impl; }

  void getAnalysisUsage(AnalysisUsage &AU) const override;
  void releaseMemory() override;

  /// runOnMachineFunction - pass entry point
  bool runOnMachineFunction(MachineFunction &) override;

};

} // end namespace llvm

#endif
