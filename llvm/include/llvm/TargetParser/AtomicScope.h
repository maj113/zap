//===-- llvm/TargetParser/AtomicScope.h ---Atomic Scope--------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef LLVM_TARGETPARSER_ATOMICSCOPE_H
#define LLVM_TARGETPARSER_ATOMICSCOPE_H

namespace llvm {

/// Target-neutral memory synchronization scopes.
///
/// The underlying values are ABI-sensitive and should not be changed.
enum class AtomicScope : unsigned {
  System = 0,    // __MEMORY_SCOPE_SYSTEM
  Device = 1,    // __MEMORY_SCOPE_DEVICE
  Workgroup = 2, // __MEMORY_SCOPE_WRKGRP
  Wavefront = 3, // __MEMORY_SCOPE_WVFRNT
  Single = 4,    // __MEMORY_SCOPE_SINGLE
  Cluster = 5,   // __MEMORY_SCOPE_CLUSTR
};

} // end namespace llvm

#endif // LLVM_TARGETPARSER_ATOMICSCOPE_H
