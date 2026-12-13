//===- llvm/ADT/ReverseIterator.h - Reverse pointer iterator ----*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
///
/// \file
/// The reverse iterator of the containers that iterate by pointer
/// (SmallVector, ArrayRef, StringRef, ...): std::reverse_iterator<T *> without
/// <iterator>.
///
//===----------------------------------------------------------------------===//

#ifndef LLVM_ADT_REVERSEITERATOR_H
#define LLVM_ADT_REVERSEITERATOR_H

#include "llvm/Support/Freestanding.h"
#include "llvm/Support/type_traits.h"

namespace llvm {

/// Iterates backwards over the elements before the pointer it holds, as
/// std::reverse_iterator<T *>: it refers to the element before base().
template <typename T> class ReverseIterator {
  T *Current = nullptr;

public:
  using iterator_category = std::random_access_iterator_tag;
  using iterator_type = T *;
  using value_type = remove_cv_t<T>;
  using difference_type = ptrdiff_t;
  using pointer = T *;
  using reference = T &;

  constexpr ReverseIterator() = default;
  constexpr explicit ReverseIterator(T *P) : Current(P) {}
  template <typename U, typename = enable_if_t<is_convertible_v<U *, T *>>>
  constexpr ReverseIterator(const ReverseIterator<U> &Other)
      : Current(Other.base()) {}

  constexpr T *base() const { return Current; }
  constexpr T &operator*() const { return Current[-1]; }
  constexpr T *operator->() const { return Current - 1; }
  constexpr T &operator[](difference_type N) const { return Current[-N - 1]; }

  constexpr ReverseIterator &operator++() {
    --Current;
    return *this;
  }
  constexpr ReverseIterator &operator--() {
    ++Current;
    return *this;
  }
  constexpr ReverseIterator operator++(int) { return ReverseIterator(Current--); }
  constexpr ReverseIterator operator--(int) { return ReverseIterator(Current++); }
  constexpr ReverseIterator &operator+=(difference_type N) {
    Current -= N;
    return *this;
  }
  constexpr ReverseIterator &operator-=(difference_type N) {
    Current += N;
    return *this;
  }
  constexpr ReverseIterator operator+(difference_type N) const {
    return ReverseIterator(Current - N);
  }
  constexpr ReverseIterator operator-(difference_type N) const {
    return ReverseIterator(Current + N);
  }
  friend constexpr ReverseIterator operator+(difference_type N,
                                             const ReverseIterator &I) {
    return ReverseIterator(I.Current - N);
  }
};

template <typename T, typename U>
constexpr ptrdiff_t operator-(const ReverseIterator<T> &L,
                              const ReverseIterator<U> &R) {
  return R.base() - L.base();
}
template <typename T, typename U>
constexpr bool operator==(const ReverseIterator<T> &L,
                          const ReverseIterator<U> &R) {
  return L.base() == R.base();
}
template <typename T, typename U>
constexpr bool operator!=(const ReverseIterator<T> &L,
                          const ReverseIterator<U> &R) {
  return L.base() != R.base();
}
template <typename T, typename U>
constexpr bool operator<(const ReverseIterator<T> &L,
                         const ReverseIterator<U> &R) {
  return L.base() > R.base();
}
template <typename T, typename U>
constexpr bool operator>(const ReverseIterator<T> &L,
                         const ReverseIterator<U> &R) {
  return L.base() < R.base();
}
template <typename T, typename U>
constexpr bool operator<=(const ReverseIterator<T> &L,
                          const ReverseIterator<U> &R) {
  return L.base() >= R.base();
}
template <typename T, typename U>
constexpr bool operator>=(const ReverseIterator<T> &L,
                          const ReverseIterator<U> &R) {
  return L.base() <= R.base();
}

/// Iterates backwards over the elements before the bidirectional iterator it
/// holds, as std::reverse_iterator<It>.
template <typename It> class ReverseAdaptor {
  It Current = It();
  using Traits = detail::IteratorTraits<It>;

public:
  using iterator_category = typename Traits::iterator_category;
  using iterator_type = It;
  using value_type = typename Traits::value_type;
  using difference_type = typename Traits::difference_type;
  using pointer = typename Traits::pointer;
  using reference = typename Traits::reference;

  constexpr ReverseAdaptor() = default;
  constexpr explicit ReverseAdaptor(It I) : Current(I) {}

  constexpr It base() const { return Current; }
  constexpr reference operator*() const {
    It Tmp = Current;
    return *--Tmp;
  }
  constexpr auto operator->() const {
    It Tmp = Current;
    --Tmp;
    if constexpr (__is_pointer(It))
      return Tmp;
    else
      return Tmp.operator->();
  }
  constexpr reference operator[](difference_type N) const {
    return *(*this + N);
  }

  constexpr ReverseAdaptor &operator++() {
    --Current;
    return *this;
  }
  constexpr ReverseAdaptor &operator--() {
    ++Current;
    return *this;
  }
  constexpr ReverseAdaptor operator++(int) {
    ReverseAdaptor Old = *this;
    --Current;
    return Old;
  }
  constexpr ReverseAdaptor operator--(int) {
    ReverseAdaptor Old = *this;
    ++Current;
    return Old;
  }
  constexpr ReverseAdaptor &operator+=(difference_type N) {
    Current -= N;
    return *this;
  }
  constexpr ReverseAdaptor &operator-=(difference_type N) {
    Current += N;
    return *this;
  }
  constexpr ReverseAdaptor operator+(difference_type N) const {
    return ReverseAdaptor(Current - N);
  }
  constexpr ReverseAdaptor operator-(difference_type N) const {
    return ReverseAdaptor(Current + N);
  }
  friend constexpr difference_type operator-(const ReverseAdaptor &L,
                                             const ReverseAdaptor &R) {
    return R.Current - L.Current;
  }
  friend constexpr bool operator==(const ReverseAdaptor &L,
                                   const ReverseAdaptor &R) {
    return L.Current == R.Current;
  }
  friend constexpr bool operator!=(const ReverseAdaptor &L,
                                   const ReverseAdaptor &R) {
    return !(L.Current == R.Current);
  }
  friend constexpr bool operator<(const ReverseAdaptor &L,
                                  const ReverseAdaptor &R) {
    return R.Current < L.Current;
  }
};

/// A reverse iterator over [.., I), as std::make_reverse_iterator(I).
template <typename It> constexpr auto makeReverseIterator(It I) {
  if constexpr (__is_pointer(It))
    return ReverseIterator<remove_pointer_t<It>>(I);
  else
    return ReverseAdaptor<It>(I);
}

} // namespace llvm

#endif // LLVM_ADT_REVERSEITERATOR_H
