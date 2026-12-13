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

#ifdef _WIN32

void *pages::reserve(size_t Bytes) {
  void *Base = VirtualAlloc(nullptr, Bytes, MEM_RESERVE, PAGE_READWRITE);
  if (!Base)
    report_bad_alloc_error("Cannot reserve address space");
  return Base;
}

void pages::commit(void *Address, size_t Bytes) {
  if (VirtualAlloc(Address, Bytes, MEM_COMMIT, PAGE_READWRITE) != Address)
    report_bad_alloc_error("Cannot commit memory");
}

void pages::decommit(void *Address, size_t Bytes) {
  VirtualFree(Address, Bytes, MEM_DECOMMIT);
}

void pages::release(void *Base, size_t) { VirtualFree(Base, 0, MEM_RELEASE); }

#else

using namespace llvm::linux;

void *pages::reserve(size_t Bytes) {
  long Base = sysMmap(nullptr, Bytes, ProtNone,
                      MapPrivate | MapAnonymous | MapNoReserve);
  if (syscallFailed(Base))
    report_bad_alloc_error("Cannot reserve address space");
  return reinterpret_cast<void *>(Base);
}

void pages::commit(void *Address, size_t Bytes) {
  if (syscallFailed(sysMprotect(Address, Bytes, ProtRead | ProtWrite)))
    report_bad_alloc_error("Cannot commit memory");
}

void pages::decommit(void *Address, size_t Bytes) {
  sysMadvise(Address, Bytes, MadviseDontNeed);
  sysMprotect(Address, Bytes, ProtNone);
}

void pages::release(void *Base, size_t Bytes) { sysMunmap(Base, Bytes); }

#endif
