//===-- llvm/Support/Threading.cpp- Control multithreading mode --*- C++ -*-==//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// This file defines helper functions for running LLVM in a multi-threaded
// environment.
//
//===----------------------------------------------------------------------===//

#include "llvm/Support/Threading.h"
#include "llvm/Config/config.h"
#include "llvm/Config/llvm-config.h"
#include "llvm/Support/Jobserver.h"

#include <cassert>
#include <optional>
#include <stdlib.h>
#include <vector>

//===----------------------------------------------------------------------===//
//=== WARNING: Implementation here must contain only TRULY operating system
//===          independent code.
//===----------------------------------------------------------------------===//

#if LLVM_ENABLE_THREADS == 0 ||                                                \
    (!defined(_WIN32) && !defined(HAVE_PTHREAD_H))

using namespace llvm;

uint64_t llvm::get_threadid() { return 0; }

uint32_t llvm::get_max_thread_name_length() { return 0; }

void llvm::set_thread_name(const Twine &Name) {}

void llvm::get_thread_name(SmallVectorImpl<char> &Name) { Name.clear(); }

llvm::BitVector llvm::get_thread_affinity_mask() { return {}; }

unsigned llvm::ThreadPoolStrategy::compute_thread_count() const {
  // When threads are disabled, ensure clients will loop at least once.
  return 1;
}

// Unknown if threading turned off
int llvm::get_physical_cores() { return -1; }

#else

static int computeHostNumHardwareThreads();

// Include the platform-specific parts of this class.
#ifdef LLVM_ON_UNIX
#include "Unix/Threading.inc"
#endif
#ifdef _WIN32
#include "Windows/Threading.inc"
#endif

using namespace llvm;

unsigned llvm::ThreadPoolStrategy::compute_thread_count() const {
  if (UseJobserver)
    if (auto JS = JobserverClient::getInstance())
      return JS->getNumJobs();

  int MaxThreadCount =
      UseHyperThreads ? computeHostNumHardwareThreads() : get_physical_cores();
  if (MaxThreadCount <= 0)
    MaxThreadCount = 1;
  if (ThreadsRequested == 0)
    return MaxThreadCount;
  if (!Limit)
    return ThreadsRequested;
  return std::min((unsigned)MaxThreadCount, ThreadsRequested);
}

#if defined(__APPLE__)
  // Darwin's default stack size for threads except the main one is only 512KB,
  // which is not enough for some/many normal LLVM compilations. This implements
  // the same interface as std::thread but requests the same stack size as the
  // main thread (8MB) before creation.
const std::optional<unsigned> llvm::thread::DefaultStackSize = 8 * 1024 * 1024;
#else
const std::optional<unsigned> llvm::thread::DefaultStackSize;
#endif


#endif

ThreadPoolStrategy llvm::heavyweight_hardware_concurrency(StringRef Num) {
  std::optional<ThreadPoolStrategy> S =
      get_threadpool_strategy(Num, heavyweight_hardware_concurrency());
  if (S)
    return *S;
  return heavyweight_hardware_concurrency();
}

ThreadPoolStrategy llvm::hardware_concurrency(StringRef Num) {
  std::optional<ThreadPoolStrategy> S =
      get_threadpool_strategy(Num, hardware_concurrency());
  if (S)
    return *S;
  return hardware_concurrency();
}

std::optional<ThreadPoolStrategy>
llvm::get_threadpool_strategy(StringRef Num, ThreadPoolStrategy Default) {
  if (Num == "all")
    return llvm::hardware_concurrency();
  if (Num.empty())
    return Default;
  unsigned V;
  if (Num.getAsInteger(10, V))
    return std::nullopt; // malformed 'Num' value
  if (V == 0)
    return Default;

  // Do not take the Default into account. This effectively disables
  // heavyweight_hardware_concurrency() if the user asks for any number of
  // threads on the cmd-line.
  ThreadPoolStrategy S = llvm::hardware_concurrency();
  S.ThreadsRequested = V;
  return S;
}

#ifdef _WIN32
#include "llvm/Support/Mutex.h"
#include "llvm/Support/RWMutex.h"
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
#endif
