//===- llvm/Support/Mutex.h - Mutex Operating System Concept -----*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// This file declares the llvm::sys::Mutex class.
//
//===----------------------------------------------------------------------===//

#ifndef LLVM_SUPPORT_MUTEX_H
#define LLVM_SUPPORT_MUTEX_H

#include "llvm/Support/Threading.h"
#include <cassert>

namespace llvm
{
  namespace sys
  {
    /// As std::recursive_mutex, constant-initialized: on an SRW lock (as
    /// MSVC's STL) on Windows, a futex word on Linux.
    class RecursiveMutex {
#if defined(_WIN32)
      void *Lock = nullptr;     // SRWLOCK
#else
      uint32_t Lock = 0;        // 0 free, 1 locked, 2 locked with waiters.
#endif
      unsigned long Owner = 0;  // Thread id; accessed atomically.
      unsigned Count = 0;

    public:
      constexpr RecursiveMutex() = default;
      RecursiveMutex(const RecursiveMutex &) = delete;
      RecursiveMutex &operator=(const RecursiveMutex &) = delete;

      LLVM_ABI void lock();
      LLVM_ABI bool try_lock();
      LLVM_ABI void unlock();
    };

    /// As std::lock_guard.
    template <typename MutexT> class LockGuard {
      MutexT &M;

    public:
      using mutex_type = MutexT;
      explicit LockGuard(MutexT &M) : M(M) { M.lock(); }
      LockGuard(const LockGuard &) = delete;
      LockGuard &operator=(const LockGuard &) = delete;
      ~LockGuard() { M.unlock(); }
    };

    /// Mutex - A standard, always enforced mutex.
    using Mutex = RecursiveMutex;

    using ScopedLock = LockGuard<Mutex>;
  }
}

#endif
