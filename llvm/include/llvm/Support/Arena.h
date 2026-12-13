//===- llvm/Support/Arena.h - Bump arena on reserved pages ------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
///
/// \file
/// Arena: a bump allocator in one reserved address range, committed on demand
/// and freed in bulk (reset, rewind to a mark, or release). Data whose
/// lifetime is the work (a job, a module, a function, a pass) lives in one
/// arena and is never freed object by object; destructors do not run.
///
/// An allocation is an add and a compare inline; committing more pages is the
/// one out-of-line, cold path. The address range is reserved at the first
/// allocation, so an unused arena costs nothing. Exhausting the reservation
/// or the system's memory is fatal: callers need no checks.
///
//===----------------------------------------------------------------------===//

#ifndef LLVM_SUPPORT_ARENA_H
#define LLVM_SUPPORT_ARENA_H

#include "llvm/ADT/StringRef.h"
#include "llvm/Support/Compiler.h"
#include "llvm/Support/Freestanding.h"
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <new>

namespace llvm {

class Arena {
  char *Cur = nullptr;   // The next free byte.
  char *Limit = nullptr; // The end of the committed pages.
  char *Base = nullptr;
  size_t Reserved;
  size_t CommitStep;

  /// Reserves at the first allocation and commits through \p Start +
  /// \p Bytes, then returns the allocation at \p Start.
  LLVM_ABI LLVM_ATTRIBUTE_NOINLINE void *commitAndPlace(char *Start,
                                                        size_t Bytes);

public:
  /// An arena of up to \p ReserveBytes (64 GiB of address space by default),
  /// committing \p CommitStep bytes at a time (a power of two of at least a
  /// page).
  constexpr explicit Arena(size_t ReserveBytes = size_t(64) << 30,
                           size_t CommitStep = size_t(64) << 10)
      : Reserved(ReserveBytes), CommitStep(CommitStep) {}
  Arena(const Arena &) = delete;
  Arena &operator=(const Arena &) = delete;
  Arena(Arena &&Other)
      : Cur(Other.Cur), Limit(Other.Limit), Base(Other.Base),
        Reserved(Other.Reserved), CommitStep(Other.CommitStep) {
    Other.Cur = Other.Limit = Other.Base = nullptr;
  }
  ~Arena() { release(); }

  /// \p Bytes aligned to \p Alignment (a power of two).
  void *allocate(size_t Bytes, size_t Alignment) {
    char *Start = reinterpret_cast<char *>(
        (reinterpret_cast<uintptr_t>(Cur) + Alignment - 1) & ~(Alignment - 1));
    if (LLVM_UNLIKELY(ptrdiff_t(Bytes) > Limit - Start))
      return commitAndPlace(Start, Bytes);
    Cur = Start + Bytes;
    return Start;
  }

  /// Uninitialized storage for \p Count objects of type T.
  template <typename T> T *allocate(size_t Count = 1) {
    return static_cast<T *>(allocate(sizeof(T) * Count, alignof(T)));
  }

  /// A T constructed from \p A; its destructor never runs.
  template <typename T, typename... Args> T *create(Args &&...A) {
    return ::new (allocate(sizeof(T), alignof(T)), PlacementNew)
        T(static_cast<Args &&>(A)...);
  }

  /// A copy of \p S, null-terminated, that lives as long as the arena.
  StringRef copy(StringRef S) {
    char *To = static_cast<char *>(allocate(S.size() + 1, 1));
    if (!S.empty())
      __builtin_memcpy(To, S.data(), S.size());
    To[S.size()] = '\0';
    return StringRef(To, S.size());
  }

  /// The bytes allocated so far, as a mark to rewind to.
  size_t mark() const { return Cur - Base; }
  /// Frees everything allocated after \p Mark; the pages stay committed.
  void rewind(size_t Mark) {
    assert(Mark <= mark() && "rewind past the allocations");
    Cur = Base + Mark;
  }
  /// Frees everything; the pages stay committed.
  void reset() { Cur = Base; }
  /// Frees everything allocated after \p Mark and decommits the whole pages
  /// past it.
  LLVM_ABI void trim(size_t Mark);
  /// Returns the address range to the system; the arena can be used again.
  LLVM_ABI void release();

  /// The start of the range: the first allocation, null before it.
  char *base() const { return Base; }
  size_t bytesAllocated() const { return Cur - Base; }
  size_t bytesCommitted() const { return Limit - Base; }

  /// As an LLVM allocator (AllocatorBase): Deallocate does nothing.
  void *Allocate(size_t Bytes, size_t Alignment) {
    return allocate(Bytes, Alignment);
  }
  void Deallocate(const void *, size_t, size_t) {}
};

} // namespace llvm

#endif // LLVM_SUPPORT_ARENA_H
