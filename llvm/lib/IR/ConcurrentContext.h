//===- ConcurrentContext.h - LLVMContext lock for parallel codegen --------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
///
/// \file
/// While machine code generation runs on several threads
/// (llvm/CodeGen/ParallelMachineCodeGen.h), the context's uniquing tables
/// (constants, types, metadata, attributes) are used under one recursive
/// lock, and so are the value handles of a value that every function can use
/// (a constant, metadata as a value, inline asm); the handle maps have a lock
/// per shard (Value.cpp). Metadata attachments are added and freed under it
/// too; their readers do not lock (LLVMContextImpl's MDAttachmentStore). The
/// value name table, which passes change when they create global values, is
/// read under a shared lock and changed under an exclusive one.
/// Outside that phase the guard only tests a flag.
///
//===----------------------------------------------------------------------===//

#ifndef LLVM_LIB_IR_CONCURRENTCONTEXT_H
#define LLVM_LIB_IR_CONCURRENTCONTEXT_H

#include "llvm/Support/RWMutex.h"
#include <atomic>
#include <cstdint>
#include <mutex>

namespace llvm {

class DiagnosticInfo;
class LLVMContext;

struct ConcurrentContextState {
  std::recursive_mutex Lock;
  /// Guards LLVMContextImpl::ValueNames.
  sys::RWMutex NamesLock;
  bool Concurrent = false;
  /// Takes the diagnostics while concurrent (LLVMContext::setConcurrent).
  void (*DiagnosticSink)(void *SinkCtx, const DiagnosticInfo &DI) = nullptr;
  void *DiagnosticSinkCtx = nullptr;
  /// The current concurrent phase's number, unique in the process (across
  /// contexts too): per-thread caches of a phase start empty, and a thread's
  /// cache never outlives its context's phase.
  uint64_t Epoch = 0;
};

ConcurrentContextState &getConcurrentContextState(LLVMContext &C);

/// The number of contexts that are concurrent now: objects without a context,
/// such as a module's DataLayout, lock their caches while it is not zero.
extern std::atomic<unsigned> ConcurrentContextCount;

class ConcurrentContextGuard {
  std::recursive_mutex *Lock = nullptr;

public:
  explicit ConcurrentContextGuard(ConcurrentContextState &S) {
    if (S.Concurrent) {
      Lock = &S.Lock;
      Lock->lock();
    }
  }
  ConcurrentContextGuard(const ConcurrentContextGuard &) = delete;
  ConcurrentContextGuard &operator=(const ConcurrentContextGuard &) = delete;
  ~ConcurrentContextGuard() {
    if (Lock)
      Lock->unlock();
  }
};

} // end namespace llvm

#endif // LLVM_LIB_IR_CONCURRENTCONTEXT_H
