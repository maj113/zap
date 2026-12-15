//===- RWMutex.h - Reader/Writer Mutual Exclusion Lock ----------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// This file declares the llvm::sys::RWMutex class.
//
//===----------------------------------------------------------------------===//

#ifndef LLVM_SUPPORT_RWMUTEX_H
#define LLVM_SUPPORT_RWMUTEX_H

#include "llvm/Config/llvm-config.h"
#include "llvm/Support/Mutex.h"
#include "llvm/Support/Threading.h"
#include <cassert>

namespace llvm {
namespace sys {

/// As std::shared_mutex, constant-initialized: on an SRW lock (as MSVC's STL)
/// on Windows, a futex word on Linux.
class SharedMutex {
#if defined(_WIN32)
  void *Lock = nullptr; // SRWLOCK
#else
  // The reader count, WriterBit while a writer holds it, WaitingBit while
  // a thread waits.
  uint32_t Lock = 0;
#endif

public:
  constexpr SharedMutex() = default;
  SharedMutex(const SharedMutex &) = delete;
  SharedMutex &operator=(const SharedMutex &) = delete;

  LLVM_ABI void lock();
  LLVM_ABI bool try_lock();
  LLVM_ABI void unlock();
  LLVM_ABI void lock_shared();
  LLVM_ABI bool try_lock_shared();
  LLVM_ABI void unlock_shared();
};

using RWMutex = SharedMutex;

/// ScopedReader - RAII acquisition of a reader lock
struct ScopedReader {
  RWMutex &mutex;

  explicit ScopedReader(RWMutex &m) : mutex(m) { mutex.lock_shared(); }

  ~ScopedReader() { mutex.unlock_shared(); }
};

/// ScopedWriter - RAII acquisition of a writer lock
using ScopedWriter = LockGuard<RWMutex>;

} // end namespace sys
} // end namespace llvm

#endif // LLVM_SUPPORT_RWMUTEX_H
