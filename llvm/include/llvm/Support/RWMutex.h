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
#if !defined(LLVM_THREADING_OWN_PRIMITIVES)
#include <mutex>
#include <shared_mutex>
#endif

namespace llvm {
namespace sys {

#if defined(LLVM_THREADING_OWN_PRIMITIVES)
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
#endif

/// SmartMutex - An R/W mutex with a compile time constant parameter that
/// indicates whether this mutex should become a no-op when we're not
/// running in multithreaded mode.
template <bool mt_only> class SmartRWMutex {
#if defined(LLVM_THREADING_OWN_PRIMITIVES)
  SharedMutex impl;
#else
  std::shared_mutex impl;
#endif
  unsigned readers = 0;
  unsigned writers = 0;

public:
  bool lock_shared() {
    if (!mt_only || llvm_is_multithreaded()) {
      impl.lock_shared();
      return true;
    }

    // Single-threaded debugging code.  This would be racy in multithreaded
    // mode, but provides not basic checks in single threaded mode.
    ++readers;
    return true;
  }

  bool unlock_shared() {
    if (!mt_only || llvm_is_multithreaded()) {
      impl.unlock_shared();
      return true;
    }

    // Single-threaded debugging code.  This would be racy in multithreaded
    // mode, but provides not basic checks in single threaded mode.
    assert(readers > 0 && "Reader lock not acquired before release!");
    --readers;
    return true;
  }

  bool try_lock_shared() { return impl.try_lock_shared(); }

  bool lock() {
    if (!mt_only || llvm_is_multithreaded()) {
      impl.lock();
      return true;
    }

    // Single-threaded debugging code.  This would be racy in multithreaded
    // mode, but provides not basic checks in single threaded mode.
    assert(writers == 0 && "Writer lock already acquired!");
    ++writers;
    return true;
  }

  bool unlock() {
    if (!mt_only || llvm_is_multithreaded()) {
      impl.unlock();
      return true;
    }

    // Single-threaded debugging code.  This would be racy in multithreaded
    // mode, but provides not basic checks in single threaded mode.
    assert(writers == 1 && "Writer lock not acquired before release!");
    --writers;
    return true;
  }

  bool try_lock() { return impl.try_lock(); }
};

using RWMutex = SmartRWMutex<false>;

/// ScopedReader - RAII acquisition of a reader lock
#if !defined(LLVM_USE_RW_MUTEX_IMPL) && !defined(LLVM_THREADING_OWN_PRIMITIVES)
template <bool mt_only>
using SmartScopedReader = const std::shared_lock<SmartRWMutex<mt_only>>;
#else
template <bool mt_only> struct SmartScopedReader {
  SmartRWMutex<mt_only> &mutex;

  explicit SmartScopedReader(SmartRWMutex<mt_only> &m) : mutex(m) {
    mutex.lock_shared();
  }

  ~SmartScopedReader() { mutex.unlock_shared(); }
};
#endif
using ScopedReader = SmartScopedReader<false>;

/// ScopedWriter - RAII acquisition of a writer lock
#if defined(LLVM_THREADING_OWN_PRIMITIVES)
template <bool mt_only>
using SmartScopedWriter = LockGuard<SmartRWMutex<mt_only>>;
#else
template <bool mt_only>
using SmartScopedWriter = std::lock_guard<SmartRWMutex<mt_only>>;
#endif
using ScopedWriter = SmartScopedWriter<false>;

} // end namespace sys
} // end namespace llvm

#endif // LLVM_SUPPORT_RWMUTEX_H
