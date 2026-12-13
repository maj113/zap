//===- llvm/ADT/DenseMapInfo.h - Type traits for DenseMap -------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
///
/// \file
/// This file defines DenseMapInfo traits for DenseMap.
///
//===----------------------------------------------------------------------===//

#ifndef LLVM_ADT_DENSEMAPINFO_H
#define LLVM_ADT_DENSEMAPINFO_H

#include "llvm/Support/Freestanding.h"
#include "llvm/Support/type_traits.h"

namespace llvm {

namespace densemap::detail {
// A bit mixer with very low latency using one multiplications and one
// xor-shift. The constant is from splitmix64.
inline uint64_t mix(uint64_t x) {
  x *= 0xbf58476d1ce4e5b9u;
  x ^= x >> 31;
  return x;
}
} // namespace densemap::detail

namespace detail {

/// Simplistic combination of 32-bit hash values into 32-bit hash values.
inline unsigned combineHashValue(unsigned a, unsigned b) {
  uint64_t x = (uint64_t)a << 32 | (uint64_t)b;
  return (unsigned)densemap::detail::mix(x);
}

} // end namespace detail

/// An information struct used to provide DenseMap with the various necessary
/// components for a given value type `T`. `Enable` is an optional additional
/// parameter that is used to support SFINAE (generally using enable_if_t)
/// in derived DenseMapInfo specializations; in non-SFINAE use cases this should
/// just be `void`.
template <typename T, typename Enable = void> struct DenseMapInfo {
  // static unsigned getHashValue(const T &Val);
  // static bool isEqual(const T &LHS, const T &RHS);
};

// Provide DenseMapInfo for all pointers. Avoid requiring T to be complete so
// clients can instantiate DenseMap<T*, ...> with forward declared key types.
template <typename T> struct DenseMapInfo<T *> {
  // Select InlinePtrHash in DenseMap.cpp.
  using PointerValueHash = DenseMapInfo;

  static unsigned getHashValue(const T *PtrVal) {
    return densemap::detail::mix(reinterpret_cast<uintptr_t>(PtrVal));
  }

  static bool isEqual(const T *LHS, const T *RHS) { return LHS == RHS; }
};

// Provide DenseMapInfo for all integral types.
template <typename T>
struct DenseMapInfo<T, enable_if_t<is_integral_v<T>>> {
  static unsigned getHashValue(const T &Val) {
    if constexpr (is_unsigned_v<T> && sizeof(T) > sizeof(unsigned))
      return densemap::detail::mix(Val);
    else
      return static_cast<unsigned>(Val *
                                   static_cast<make_unsigned_t<T>>(37U));
  }

  static bool isEqual(const T &LHS, const T &RHS) { return LHS == RHS; }
};

// Provide DenseMapInfo for all pairs whose members have info.
template <typename Pair>
struct DenseMapInfo<Pair, enable_if_t<detail::IsPair<Pair>>> {
  using T = typename Pair::first_type;
  using U = typename Pair::second_type;
  using FirstInfo = DenseMapInfo<T>;
  using SecondInfo = DenseMapInfo<U>;

  static unsigned getHashValue(const Pair& PairVal) {
    return detail::combineHashValue(FirstInfo::getHashValue(PairVal.first),
                                    SecondInfo::getHashValue(PairVal.second));
  }

  // Expose an additional function intended to be used by other
  // specializations of DenseMapInfo without needing to know how
  // to combine hash values manually
  static unsigned getHashValuePiecewise(const T &First, const U &Second) {
    return detail::combineHashValue(FirstInfo::getHashValue(First),
                                    SecondInfo::getHashValue(Second));
  }

  static bool isEqual(const Pair &LHS, const Pair &RHS) {
    return FirstInfo::isEqual(LHS.first, RHS.first) &&
           SecondInfo::isEqual(LHS.second, RHS.second);
  }
};

// Provide DenseMapInfo for all tuples whose members have info.
template <typename Tuple>
struct DenseMapInfo<Tuple, enable_if_t<detail::IsTuple<Tuple>>> {
  template <unsigned I> static unsigned getHashValueImpl(const Tuple &values) {
    if constexpr (I == std::tuple_size<Tuple>::value) {
      return 0;
    } else {
      using detail::get;
      using EltType = typename std::tuple_element<I, Tuple>::type;
      return detail::combineHashValue(
          DenseMapInfo<EltType>::getHashValue(get<I>(values)),
          getHashValueImpl<I + 1>(values));
    }
  }

  static unsigned getHashValue(const Tuple &values) {
    return getHashValueImpl<0>(values);
  }

  template <size_t... Is>
  static bool isEqualImpl(const Tuple &lhs, const Tuple &rhs,
                          index_sequence<Is...>) {
    using detail::get;
    return (DenseMapInfo<typename std::tuple_element<Is, Tuple>::type>::isEqual(
                get<Is>(lhs), get<Is>(rhs)) &&
            ...);
  }

  static bool isEqual(const Tuple &lhs, const Tuple &rhs) {
    return isEqualImpl(lhs, rhs,
                       make_index_sequence<std::tuple_size<Tuple>::value>{});
  }
};

// Provide DenseMapInfo for all optionals whose value has info.
template <typename Optional>
struct DenseMapInfo<Optional, enable_if_t<detail::IsOptional<Optional>>> {
  using Info = DenseMapInfo<typename Optional::value_type>;

  static unsigned getHashValue(const Optional &OptionalVal) {
    if (OptionalVal)
      return detail::combineHashValue(1, Info::getHashValue(*OptionalVal));
    return 0;
  }

  static bool isEqual(const Optional &LHS, const Optional &RHS) {
    if (LHS && RHS) {
      return Info::isEqual(LHS.value(), RHS.value());
    }
    return !LHS && !RHS;
  }
};

// Provide DenseMapInfo for enum classes.
template <typename Enum>
struct DenseMapInfo<Enum, enable_if_t<is_enum_v<Enum>>> {
  using UnderlyingType = underlying_type_t<Enum>;
  using Info = DenseMapInfo<UnderlyingType>;

  static unsigned getHashValue(const Enum &Val) {
    return Info::getHashValue(static_cast<UnderlyingType>(Val));
  }

  static bool isEqual(const Enum &LHS, const Enum &RHS) { return LHS == RHS; }
};

} // end namespace llvm

#endif // LLVM_ADT_DENSEMAPINFO_H
