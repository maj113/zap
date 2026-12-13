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
#if !defined(LLVM_THREADING_OWN_PRIMITIVES)
#include <mutex>
#endif

namespace llvm
{
  namespace sys
  {
#if defined(LLVM_THREADING_OWN_PRIMITIVES)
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
#endif

    /// SmartMutex - A mutex with a compile time constant parameter that
    /// indicates whether this mutex should become a no-op when we're not
    /// running in multithreaded mode.
    template<bool mt_only>
    class SmartMutex {
#if defined(LLVM_THREADING_OWN_PRIMITIVES)
      RecursiveMutex impl;
#else
      std::recursive_mutex impl;
#endif
      unsigned acquired = 0;

    public:
      bool lock() {
        if (!mt_only || llvm_is_multithreaded()) {
          impl.lock();
          return true;
        }
        // Single-threaded debugging code.  This would be racy in
        // multithreaded mode, but provides not basic checks in single
        // threaded mode.
        ++acquired;
        return true;
      }

      bool unlock() {
        if (!mt_only || llvm_is_multithreaded()) {
          impl.unlock();
          return true;
        }
        // Single-threaded debugging code.  This would be racy in
        // multithreaded mode, but provides not basic checks in single
        // threaded mode.
        assert(acquired && "Lock not acquired before release!");
        --acquired;
        return true;
      }

      bool try_lock() {
        if (!mt_only || llvm_is_multithreaded())
          return impl.try_lock();
        return true;
      }
    };

    /// Mutex - A standard, always enforced mutex.
    using Mutex = SmartMutex<false>;

    template <bool mt_only>
#if defined(LLVM_THREADING_OWN_PRIMITIVES)
    using SmartScopedLock = LockGuard<SmartMutex<mt_only>>;
#else
    using SmartScopedLock = std::lock_guard<SmartMutex<mt_only>>;
#endif

    using ScopedLock = SmartScopedLock<false>;
  }
}

#endif
