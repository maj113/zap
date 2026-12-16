//===- llvm/Support/Pages.h - Reserved and committed pages ------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
///
/// \file
/// Page-granular address space, the base of Arena and ZapAlloc's heap: a range
/// is reserved (no memory charged), committed in pieces (zeroed, read-write),
/// decommitted (contents dropped) and released whole. VirtualAlloc and
/// VirtualFree on Windows; mmap, mprotect, madvise and munmap system calls on
/// Linux. Sizes are multiples of the page size, addresses page aligned.
/// Failures are fatal (report_bad_alloc_error), so callers need no checks,
/// except in the try forms, which the heap uses (malloc returns null).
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

/// Whether decommitted pages stay accessible: on Linux they stay mapped
/// read-write (only their contents go: they read as zeros), so they need no
/// commit before they are used again; on Windows they do.
#ifdef _WIN32
inline constexpr bool DecommitKeepsAccess = false;
#else
inline constexpr bool DecommitKeepsAccess = true;
#endif

/// Reserves \p Bytes of address space without access, null when the system
/// refuses (an address-space limit on Linux: callers try smaller sizes).
LLVM_ABI void *tryReserve(size_t Bytes);
/// As tryReserve, at \p Address (a multiple of 64 KiB), null when the range
/// is taken or the system refuses.
LLVM_ABI void *tryReserveAt(void *Address, size_t Bytes);
/// The process's address-space limit (Linux: RLIMIT_AS, which counts
/// reservations), the largest size_t when there is none. Reservations take a
/// share of it so that the others still fit.
LLVM_ABI size_t addressSpaceLimit();
/// Commits [Address, Address + Bytes) of a reservation: zero pages.
LLVM_ABI void commit(void *Address, size_t Bytes);
/// As commit, false when the system refuses.
LLVM_ABI bool tryCommit(void *Address, size_t Bytes);
/// Returns the pages to the system; they stay reserved, a later commit gives
/// zero pages.
LLVM_ABI void decommit(void *Address, size_t Bytes);
/// Reserves and commits \p Bytes in one call (zero pages), null when the
/// system refuses. Windows reserves in steps of 64 KiB, so the mapping starts
/// at a multiple of 64 KiB there.
LLVM_ABI void *tryMap(size_t Bytes);
/// Releases a whole reservation of \p Bytes at \p Base.
LLVM_ABI void release(void *Base, size_t Bytes);

} // namespace pages
} // namespace llvm

#endif // LLVM_SUPPORT_PAGES_H
