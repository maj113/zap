//===- Pages.cpp - Reserved and committed pages ---------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "llvm/Support/Pages.h"
#include "llvm/Support/ErrorHandling.h"

#ifdef _WIN32
#include "llvm/Support/Windows/WindowsSupport.h"
#else
#include "LinuxSyscalls.h"
#endif

using namespace llvm;

void pages::commit(void *Address, size_t Bytes) {
  if (!tryCommit(Address, Bytes))
    report_bad_alloc_error("Cannot commit memory");
}

#ifdef _WIN32

void *pages::tryReserve(size_t Bytes) {
  return VirtualAlloc(nullptr, Bytes, MEM_RESERVE, PAGE_READWRITE);
}

void *pages::tryReserveAt(void *Address, size_t Bytes) {
  return VirtualAlloc(Address, Bytes, MEM_RESERVE, PAGE_READWRITE);
}

bool pages::tryCommit(void *Address, size_t Bytes) {
  return VirtualAlloc(Address, Bytes, MEM_COMMIT, PAGE_READWRITE) == Address;
}

void *pages::tryMap(size_t Bytes) {
  return VirtualAlloc(nullptr, Bytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
}

size_t pages::addressSpaceLimit() { return ~size_t(0); }

void pages::decommit(void *Address, size_t Bytes) {
  VirtualFree(Address, Bytes, MEM_DECOMMIT);
}

void pages::release(void *Base, size_t) { VirtualFree(Base, 0, MEM_RELEASE); }

#else

using namespace llvm::linux;

void *pages::tryReserve(size_t Bytes) {
  long Base = sysMmap(nullptr, Bytes, ProtNone,
                      MapPrivate | MapAnonymous | MapNoReserve);
  return syscallFailed(Base) ? nullptr : reinterpret_cast<void *>(Base);
}

void *pages::tryReserveAt(void *Address, size_t Bytes) {
  long Base = sysMmap(Address, Bytes, ProtNone,
                      MapPrivate | MapAnonymous | MapNoReserve |
                          MapFixedNoReplace);
  if (syscallFailed(Base))
    return nullptr;
  // A kernel before 4.17 takes the address as a hint only.
  if (reinterpret_cast<void *>(Base) != Address) {
    sysMunmap(reinterpret_cast<void *>(Base), Bytes);
    return nullptr;
  }
  return Address;
}

bool pages::tryCommit(void *Address, size_t Bytes) {
  return !syscallFailed(sysMprotect(Address, Bytes, ProtRead | ProtWrite));
}

void *pages::tryMap(size_t Bytes) {
  long Base =
      sysMmap(nullptr, Bytes, ProtRead | ProtWrite, MapPrivate | MapAnonymous);
  return syscallFailed(Base) ? nullptr : reinterpret_cast<void *>(Base);
}

// Read once: every arena asks at its first allocation.
size_t pages::addressSpaceLimit() {
  static size_t Cached; // 0 before the first call.
  size_t Limit = __atomic_load_n(&Cached, __ATOMIC_RELAXED);
  if (!Limit) {
    unsigned long Values[2]; // struct rlimit: the soft and the hard limit.
    Limit = syscallFailed(syscall6(97 /*getrlimit*/, 9 /*RLIMIT_AS*/,
                                   reinterpret_cast<long>(Values), 0, 0, 0, 0))
                ? ~size_t(0)
                : Values[0];
    __atomic_store_n(&Cached, Limit, __ATOMIC_RELAXED);
  }
  return Limit;
}

// The pages stay read-write (DecommitKeepsAccess): taking the access away
// would split the mapping, and every mprotect takes the process's mapping
// lock, which stalls the page faults of the other threads.
void pages::decommit(void *Address, size_t Bytes) {
  sysMadvise(Address, Bytes, MadviseDontNeed);
}

void pages::release(void *Base, size_t Bytes) { sysMunmap(Base, Bytes); }

#endif
