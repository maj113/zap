//===- llvm/Support/StableArray.h - Array that never moves ------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
///
/// \file
/// StableArray: an array of unbounded size at a fixed address. It grows by
/// committing the pages of its own reserved range, so it never reallocates or
/// copies, and pointers and references to its elements stay valid until it
/// is cleared. For the few arrays whose size is not known in advance; when it
/// is, count first and allocate the array once from an Arena.
///
//===----------------------------------------------------------------------===//

#ifndef LLVM_SUPPORT_STABLEARRAY_H
#define LLVM_SUPPORT_STABLEARRAY_H

#include "llvm/Support/Arena.h"
#include <cassert>
#include <cstdint>

namespace llvm {

template <typename T> class StableArray {
  Arena Storage;
  uint32_t Size = 0;

  T *base() const { return reinterpret_cast<T *>(Storage.base()); }

  void destroyAll() {
    if constexpr (!__is_trivially_destructible(T))
      for (T *I = begin(), *E = end(); I != E; ++I)
        I->~T();
  }

public:
  /// An array of up to \p MaxElements elements (the reserved address space),
  /// committing at least \p CommitStep bytes at a time (see Arena).
  constexpr explicit StableArray(uint32_t MaxElements = uint32_t(1) << 31,
                                 size_t CommitStep = size_t(64) << 10)
      : Storage(sizeof(T) * size_t(MaxElements), CommitStep) {}
  StableArray(const StableArray &) = delete;
  StableArray &operator=(const StableArray &) = delete;
  ~StableArray() { destroyAll(); }

  template <typename... Args> T &emplace_back(Args &&...A) {
    // The elements are contiguous: the range starts at a page and sizeof(T) is
    // a multiple of alignof(T).
    T *Slot = static_cast<T *>(Storage.allocate(sizeof(T), 1));
    ++Size;
    return *::new (Slot, PlacementNew) T(static_cast<Args &&>(A)...);
  }
  T &push_back(const T &Value) { return emplace_back(Value); }
  T &push_back(T &&Value) { return emplace_back(static_cast<T &&>(Value)); }

  /// Destroys the elements from \p N on, last first; their pages stay committed.
  void truncate(uint32_t N) {
    assert(N <= Size && "truncating past the end");
    if constexpr (!__is_trivially_destructible(T))
      for (T *I = end(), *E = begin() + N; I != E;)
        (--I)->~T();
    Storage.rewind(sizeof(T) * size_t(N));
    Size = N;
  }

  /// Truncates to \p N elements, or appends default-constructed ones up to it.
  void resize(uint32_t N) {
    if (N <= Size) {
      truncate(N);
      return;
    }
    while (Size < N)
      emplace_back();
  }

  /// Destroys the elements; the committed pages stay for the next ones.
  void clear() {
    destroyAll();
    Storage.reset();
    Size = 0;
  }

  uint32_t size() const { return Size; }
  bool empty() const { return Size == 0; }
  T *data() { return base(); }
  const T *data() const { return base(); }
  T *begin() { return base(); }
  T *end() { return base() + Size; }
  const T *begin() const { return base(); }
  const T *end() const { return base() + Size; }
  T &operator[](uint32_t I) {
    assert(I < Size && "index out of range");
    return base()[I];
  }
  const T &operator[](uint32_t I) const {
    assert(I < Size && "index out of range");
    return base()[I];
  }
  T &back() { return (*this)[Size - 1]; }
};

} // namespace llvm

#endif // LLVM_SUPPORT_STABLEARRAY_H
