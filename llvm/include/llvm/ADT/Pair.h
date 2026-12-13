//===- llvm/ADT/Pair.h - A pair of values -----------------------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
///
/// \file
/// llvm::Pair, the pair of the base layer's containers: their buckets and what
/// their insert functions return. It converts to and from std::pair.
///
//===----------------------------------------------------------------------===//

#ifndef LLVM_ADT_PAIR_H
#define LLVM_ADT_PAIR_H

#include "llvm/Support/type_traits.h"

namespace llvm {

namespace detail {
template <typename KeyT, typename ValueT> struct DenseMapPair;
template <typename T> inline constexpr bool IsDenseMapPair = false;
template <typename KeyT, typename ValueT>
inline constexpr bool IsDenseMapPair<DenseMapPair<KeyT, ValueT>> = true;

// A bucket holds a key and a value. Don't use std::pair, which has a
// non-trivial copy assignment, which costs is_trivially_copyable.
template <typename KeyT, typename ValueT> struct DenseMapPair {
  using first_type = KeyT;
  using second_type = ValueT;

  KeyT first;
  ValueT second;

  DenseMapPair() : first(), second() {}
  DenseMapPair(const KeyT &Key, const ValueT &Value)
      : first(Key), second(Value) {}
  /// From a key and a value forwarded, as std::pair's constructor, so that a
  /// braced {Key, Value} moves and does not narrow.
  template <typename U1, typename U2,
            typename = enable_if_t<is_constructible_v<KeyT, U1 &&> &&
                                   is_constructible_v<ValueT, U2 &&>>>
  DenseMapPair(U1 &&Key, U2 &&Value)
      : first(static_cast<U1 &&>(Key)), second(static_cast<U2 &&>(Value)) {}
  /// From a std::pair or another pair whose members convert to KeyT and
  /// ValueT.
  template <typename P, typename = enable_if_t<
                            IsPair<remove_cvref_t<P>> &&
                            !is_same_v<remove_cvref_t<P>, DenseMapPair>>>
  DenseMapPair(P &&Other)
      : first(static_cast<P &&>(Other).first),
        second(static_cast<P &&>(Other).second) {}

  /// To a std::pair whose members can be made from first and second.
  template <typename P,
            typename = enable_if_t<
                IsPair<P> && !IsDenseMapPair<P> &&
                is_constructible_v<P, const KeyT &, const ValueT &>>>
  operator P() const {
    return P(first, second);
  }

  /// To a two-element std::tuple of references to first and second, so that
  /// std::tie(A, B) = Pair assigns them as from a std::pair.
  template <typename T,
            typename = enable_if_t<IsTuple<T> &&
                                   std::tuple_size<T>::value == 2 &&
                                   is_constructible_v<T, KeyT &, ValueT &>>>
  operator T() {
    return T(first, second);
  }

  friend bool operator==(const DenseMapPair &LHS, const DenseMapPair &RHS) {
    return LHS.first == RHS.first && LHS.second == RHS.second;
  }
  friend bool operator!=(const DenseMapPair &LHS, const DenseMapPair &RHS) {
    return !(LHS == RHS);
  }

  KeyT &getFirst() { return first; }
  const KeyT &getFirst() const { return first; }
  ValueT &getSecond() { return second; }
  const ValueT &getSecond() const { return second; }
};

} // end namespace detail

/// A pair of values, with first and second as std::pair.
template <typename T1, typename T2> using Pair = detail::DenseMapPair<T1, T2>;

} // end namespace llvm

#endif // LLVM_ADT_PAIR_H
