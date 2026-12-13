//===- Locks.cpp - call_once and the mutexes of Mutex.h and RWMutex.h -----===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// Windows: INIT_ONCE and SRW locks, as MSVC's STL implements std::call_once,
// std::recursive_mutex and std::shared_mutex. Linux: futexes.
//
//===----------------------------------------------------------------------===//

#include "llvm/Support/Mutex.h"
#include "llvm/Support/RWMutex.h"
#include "llvm/Support/Threading.h"
#include <cassert>

#ifdef _WIN32
#include "llvm/Support/Windows/WindowsSupport.h"

bool llvm::detail::beginCallOnce(once_flag &Flag) {
  BOOL Pending = FALSE;
  BOOL Succeeded = InitOnceBeginInitialize(
      reinterpret_cast<PINIT_ONCE>(&Flag.State), 0, &Pending, nullptr);
  assert(Succeeded && "InitOnceBeginInitialize failed");
  (void)Succeeded;
  return Pending;
}

void llvm::detail::endCallOnce(once_flag &Flag) {
  InitOnceComplete(reinterpret_cast<PINIT_ONCE>(&Flag.State), 0, nullptr);
}

void llvm::sys::RecursiveMutex::lock() {
  DWORD Self = GetCurrentThreadId();
  if (__atomic_load_n(&Owner, __ATOMIC_RELAXED) == Self) {
    ++Count;
    return;
  }
  AcquireSRWLockExclusive(reinterpret_cast<PSRWLOCK>(&Lock));
  __atomic_store_n(&Owner, Self, __ATOMIC_RELAXED);
  Count = 1;
}

bool llvm::sys::RecursiveMutex::try_lock() {
  DWORD Self = GetCurrentThreadId();
  if (__atomic_load_n(&Owner, __ATOMIC_RELAXED) == Self) {
    ++Count;
    return true;
  }
  if (!TryAcquireSRWLockExclusive(reinterpret_cast<PSRWLOCK>(&Lock)))
    return false;
  __atomic_store_n(&Owner, Self, __ATOMIC_RELAXED);
  Count = 1;
  return true;
}

void llvm::sys::RecursiveMutex::unlock() {
  assert(Count && "Lock not acquired before release!");
  if (--Count)
    return;
  __atomic_store_n(&Owner, 0, __ATOMIC_RELAXED);
  ReleaseSRWLockExclusive(reinterpret_cast<PSRWLOCK>(&Lock));
}

void llvm::sys::SharedMutex::lock() {
  AcquireSRWLockExclusive(reinterpret_cast<PSRWLOCK>(&Lock));
}

bool llvm::sys::SharedMutex::try_lock() {
  return TryAcquireSRWLockExclusive(reinterpret_cast<PSRWLOCK>(&Lock));
}

void llvm::sys::SharedMutex::unlock() {
  ReleaseSRWLockExclusive(reinterpret_cast<PSRWLOCK>(&Lock));
}

void llvm::sys::SharedMutex::lock_shared() {
  AcquireSRWLockShared(reinterpret_cast<PSRWLOCK>(&Lock));
}

bool llvm::sys::SharedMutex::try_lock_shared() {
  return TryAcquireSRWLockShared(reinterpret_cast<PSRWLOCK>(&Lock));
}

void llvm::sys::SharedMutex::unlock_shared() {
  ReleaseSRWLockShared(reinterpret_cast<PSRWLOCK>(&Lock));
}
#elif defined(__linux__)
#include "LinuxSyscalls.h"

using namespace llvm::linux;

// A futex word as in Drepper's "Futexes Are Tricky": 0 free, 1 locked, 2
// locked with (possible) waiters.
static void lockWord(uint32_t *Word) {
  uint32_t Seen = 0;
  if (__atomic_compare_exchange_n(Word, &Seen, 1, false, __ATOMIC_ACQUIRE,
                                  __ATOMIC_RELAXED))
    return;
  if (Seen != 2)
    Seen = __atomic_exchange_n(Word, 2, __ATOMIC_ACQUIRE);
  while (Seen != 0) {
    sysFutexWait(Word, 2);
    Seen = __atomic_exchange_n(Word, 2, __ATOMIC_ACQUIRE);
  }
}

static bool tryLockWord(uint32_t *Word) {
  uint32_t Seen = 0;
  return __atomic_compare_exchange_n(Word, &Seen, 1, false, __ATOMIC_ACQUIRE,
                                     __ATOMIC_RELAXED);
}

static void unlockWord(uint32_t *Word) {
  if (__atomic_exchange_n(Word, 0, __ATOMIC_RELEASE) == 2)
    sysFutexWake(Word, 1);
}

// once_flag: 0 not run, 1 running, 2 running with waiters, 3 done.
bool llvm::detail::beginCallOnce(once_flag &Flag) {
  for (;;) {
    uint32_t Seen = __atomic_load_n(&Flag.State, __ATOMIC_ACQUIRE);
    if (Seen == 3)
      return false;
    if (Seen == 0) {
      if (__atomic_compare_exchange_n(&Flag.State, &Seen, 1, false,
                                      __ATOMIC_ACQUIRE, __ATOMIC_ACQUIRE))
        return true;
      continue;
    }
    if (Seen == 1 &&
        !__atomic_compare_exchange_n(&Flag.State, &Seen, 2, false,
                                     __ATOMIC_ACQUIRE, __ATOMIC_ACQUIRE))
      continue;
    sysFutexWait(&Flag.State, 2);
  }
}

void llvm::detail::endCallOnce(once_flag &Flag) {
  if (__atomic_exchange_n(&Flag.State, 3, __ATOMIC_RELEASE) == 2)
    sysFutexWake(&Flag.State, 0x7fffffff);
}

void llvm::sys::RecursiveMutex::lock() {
  unsigned long Self = sysGettid();
  if (__atomic_load_n(&Owner, __ATOMIC_RELAXED) == Self) {
    ++Count;
    return;
  }
  lockWord(&Lock);
  __atomic_store_n(&Owner, Self, __ATOMIC_RELAXED);
  Count = 1;
}

bool llvm::sys::RecursiveMutex::try_lock() {
  unsigned long Self = sysGettid();
  if (__atomic_load_n(&Owner, __ATOMIC_RELAXED) == Self) {
    ++Count;
    return true;
  }
  if (!tryLockWord(&Lock))
    return false;
  __atomic_store_n(&Owner, Self, __ATOMIC_RELAXED);
  Count = 1;
  return true;
}

void llvm::sys::RecursiveMutex::unlock() {
  assert(Count && "Lock not acquired before release!");
  if (--Count)
    return;
  __atomic_store_n(&Owner, 0, __ATOMIC_RELAXED);
  unlockWord(&Lock);
}

// SharedMutex's word: the reader count, WriterBit while a writer holds the
// lock, WaitingBit while a thread may wait (it keeps new readers out, so a
// waiting writer gets in). The unlock that frees the lock with WaitingBit set
// wakes every waiter; those that lose set it again.
static constexpr uint32_t WriterBit = 1u << 31, WaitingBit = 1u << 30;

/// Sets WaitingBit in \p Seen and sleeps while the word stays so; false when
/// the word changed first.
static bool waitOn(uint32_t *Word, uint32_t Seen) {
  if (!(Seen & WaitingBit)) {
    if (!__atomic_compare_exchange_n(Word, &Seen, Seen | WaitingBit, false,
                                     __ATOMIC_RELAXED, __ATOMIC_RELAXED))
      return false;
    Seen |= WaitingBit;
  }
  sysFutexWait(Word, Seen);
  return true;
}

void llvm::sys::SharedMutex::lock() {
  for (;;) {
    uint32_t Seen = __atomic_load_n(&Lock, __ATOMIC_RELAXED);
    if ((Seen & ~WaitingBit) == 0) {
      if (__atomic_compare_exchange_n(&Lock, &Seen, Seen | WriterBit, false,
                                      __ATOMIC_ACQUIRE, __ATOMIC_RELAXED))
        return;
      continue;
    }
    waitOn(&Lock, Seen);
  }
}

bool llvm::sys::SharedMutex::try_lock() {
  uint32_t Seen = __atomic_load_n(&Lock, __ATOMIC_RELAXED);
  return (Seen & ~WaitingBit) == 0 &&
         __atomic_compare_exchange_n(&Lock, &Seen, Seen | WriterBit, false,
                                     __ATOMIC_ACQUIRE, __ATOMIC_RELAXED);
}

void llvm::sys::SharedMutex::unlock() {
  if (__atomic_exchange_n(&Lock, 0, __ATOMIC_RELEASE) & WaitingBit)
    sysFutexWake(&Lock, 0x7fffffff);
}

void llvm::sys::SharedMutex::lock_shared() {
  for (;;) {
    uint32_t Seen = __atomic_load_n(&Lock, __ATOMIC_RELAXED);
    if (!(Seen & (WriterBit | WaitingBit))) {
      if (__atomic_compare_exchange_n(&Lock, &Seen, Seen + 1, false,
                                      __ATOMIC_ACQUIRE, __ATOMIC_RELAXED))
        return;
      continue;
    }
    waitOn(&Lock, Seen);
  }
}

bool llvm::sys::SharedMutex::try_lock_shared() {
  uint32_t Seen = __atomic_load_n(&Lock, __ATOMIC_RELAXED);
  return !(Seen & (WriterBit | WaitingBit)) &&
         __atomic_compare_exchange_n(&Lock, &Seen, Seen + 1, false,
                                     __ATOMIC_ACQUIRE, __ATOMIC_RELAXED);
}

void llvm::sys::SharedMutex::unlock_shared() {
  uint32_t Left = __atomic_sub_fetch(&Lock, 1, __ATOMIC_RELEASE);
  if (Left == WaitingBit)
    sysFutexWake(&Lock, 0x7fffffff);
}
#endif
