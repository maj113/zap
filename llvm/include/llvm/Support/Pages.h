//===- llvm/Support/Pages.h - Reserved and committed pages ------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
///
/// \file
/// Page-granular address space, the base of Arena and StableArray: a range is
/// reserved (no memory charged), committed in pieces (zeroed, read-write),
/// decommitted (contents dropped) and released whole. VirtualAlloc and
/// VirtualFree on Windows; mmap, mprotect, madvise and munmap system calls on
/// Linux. Sizes are multiples of the page size, addresses page aligned.
/// Failures are fatal (report_bad_alloc_error): callers need no checks.
///
//===----------------------------------------------------------------------===//

#ifndef LLVM_SUPPORT_PAGES_H
#define LLVM_SUPPORT_PAGES_H

#include "llvm/Support/Compiler.h"
#include <cstddef>

namespace llvm {
namespace pages {

/// The page size of x64 Windows and Linux.
inline constexpr size_t PageSize = 4096;

/// Reserves \p Bytes of address space without access.
LLVM_ABI void *reserve(size_t Bytes);
/// Commits [Address, Address + Bytes) of a reservation: zero pages.
LLVM_ABI void commit(void *Address, size_t Bytes);
/// Returns the pages to the system; they stay reserved, a later commit gives
/// zero pages.
LLVM_ABI void decommit(void *Address, size_t Bytes);
/// Releases a whole reservation of \p Bytes at \p Base.
LLVM_ABI void release(void *Base, size_t Bytes);

} // namespace pages
} // namespace llvm

#endif // LLVM_SUPPORT_PAGES_H
