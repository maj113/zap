//===- STLForwardCompat.h - Library features from future STLs ------C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
///
/// \file
/// This file contains library features backported from future STL versions.
///
/// These should be replaced with their STL counterparts as the C++ version LLVM
/// is compiled with is updated.
///
//===----------------------------------------------------------------------===//

#ifndef LLVM_ADT_STLFORWARDCOMPAT_H
#define LLVM_ADT_STLFORWARDCOMPAT_H

#include "llvm/Support/Compiler.h"
#include "llvm/Support/type_traits.h"

namespace llvm {

//===----------------------------------------------------------------------===//
//     Features from C++20
//===----------------------------------------------------------------------===//

namespace numbers {
// clang-format off
template <typename T, typename = enable_if_t<is_floating_point_v<T>>>
inline constexpr T e_v          = T(0x1.5bf0a8b145769P+1); // (2.7182818284590452354) https://oeis.org/A001113
template <typename T, typename = enable_if_t<is_floating_point_v<T>>>
inline constexpr T egamma_v     = T(0x1.2788cfc6fb619P-1); // (.57721566490153286061) https://oeis.org/A001620
template <typename T, typename = enable_if_t<is_floating_point_v<T>>>
inline constexpr T ln2_v        = T(0x1.62e42fefa39efP-1); // (.69314718055994530942) https://oeis.org/A002162
template <typename T, typename = enable_if_t<is_floating_point_v<T>>>
inline constexpr T ln10_v       = T(0x1.26bb1bbb55516P+1); // (2.3025850929940456840) https://oeis.org/A002392
template <typename T, typename = enable_if_t<is_floating_point_v<T>>>
inline constexpr T log2e_v      = T(0x1.71547652b82feP+0); // (1.4426950408889634074)
template <typename T, typename = enable_if_t<is_floating_point_v<T>>>
inline constexpr T log10e_v     = T(0x1.bcb7b1526e50eP-2); // (.43429448190325182765)
template <typename T, typename = enable_if_t<is_floating_point_v<T>>>
inline constexpr T pi_v         = T(0x1.921fb54442d18P+1); // (3.1415926535897932385) https://oeis.org/A000796
template <typename T, typename = enable_if_t<is_floating_point_v<T>>>
inline constexpr T inv_pi_v     = T(0x1.45f306dc9c883P-2); // (.31830988618379067154) https://oeis.org/A049541
template <typename T, typename = enable_if_t<is_floating_point_v<T>>>
inline constexpr T inv_sqrtpi_v = T(0x1.20dd750429b6dP-1); // (.56418958354775628695) https://oeis.org/A087197
template <typename T, typename = enable_if_t<is_floating_point_v<T>>>
inline constexpr T sqrt2_v      = T(0x1.6a09e667f3bcdP+0); // (1.4142135623730950488) https://oeis.org/A00219
template <typename T, typename = enable_if_t<is_floating_point_v<T>>>
inline constexpr T inv_sqrt2_v  = T(0x1.6a09e667f3bcdP-1); // (.70710678118654752440)
template <typename T, typename = enable_if_t<is_floating_point_v<T>>>
inline constexpr T sqrt3_v      = T(0x1.bb67ae8584caaP+0); // (1.7320508075688772935) https://oeis.org/A002194
template <typename T, typename = enable_if_t<is_floating_point_v<T>>>
inline constexpr T inv_sqrt3_v  = T(0x1.279a74590331cP-1); // (.57735026918962576451)
template <typename T, typename = enable_if_t<is_floating_point_v<T>>>
inline constexpr T phi_v        = T(0x1.9e3779b97f4a8P+0); // (1.6180339887498948482) https://oeis.org/A001622

inline constexpr double e          = e_v<double>;
inline constexpr double egamma     = egamma_v<double>;
inline constexpr double ln2        = ln2_v<double>;
inline constexpr double ln10       = ln10_v<double>;
inline constexpr double log2e      = log2e_v<double>;
inline constexpr double log10e     = log10e_v<double>;
inline constexpr double pi         = pi_v<double>;
inline constexpr double inv_pi     = inv_pi_v<double>;
inline constexpr double inv_sqrtpi = inv_sqrtpi_v<double>;
inline constexpr double sqrt2      = sqrt2_v<double>;
inline constexpr double inv_sqrt2  = inv_sqrt2_v<double>;
inline constexpr double sqrt3      = sqrt3_v<double>;
inline constexpr double inv_sqrt3  = inv_sqrt3_v<double>;
inline constexpr double phi        = phi_v<double>;
// clang-format on
} // namespace numbers

struct identity // NOLINT(readability-identifier-naming)
{
  using is_transparent = void;

  template <typename T> constexpr T &&operator()(T &&self) const noexcept {
    return static_cast<T &&>(self);
  }
};

namespace detail {
/// The default comparator of is_sorted_constexpr, as std::less<>.
struct LessThan {
  template <typename A, typename B>
  constexpr bool operator()(const A &L, const B &R) const {
    return L < R;
  }
};
} // namespace detail

/// Check if elements in range \p First to \p Last are sorted with respect to a
/// comparator \p C. constexpr allows use in static_assert
/// TODO: Use std::is_sorted once upgraded to C++20 since that becomes constexpr
template <typename ForwardIterator, typename Cmp = detail::LessThan>
constexpr bool is_sorted_constexpr(ForwardIterator First, ForwardIterator Last,
                                   Cmp C = Cmp{}) {
  if (First == Last)
    return true;
  ForwardIterator Prev = First;
  ForwardIterator I = First;
  for (++I; I != Last; ++I) {
    if (C(*I, *Prev))
      return false;
    Prev = I;
  }
  return true;
}

//===----------------------------------------------------------------------===//
//     Features from C++23
//===----------------------------------------------------------------------===//

/// Returns underlying integer value of an enum. Backport of C++23
/// std::to_underlying.
template <typename Enum>
[[nodiscard]] constexpr underlying_type_t<Enum> to_underlying(Enum E) {
  return static_cast<underlying_type_t<Enum>>(E);
}

// A tag for constructors accepting ranges.
struct from_range_t {
  explicit from_range_t() = default;
};
inline constexpr from_range_t from_range{};

//===----------------------------------------------------------------------===//
//     Bind functions from C++20 / C++26, with the one bound argument their
//     users pass
//===----------------------------------------------------------------------===//

namespace detail {
template <typename FnT, typename ArgT> class BindFrontStorage {
  FnT Fn;
  ArgT Bound;

public:
  template <typename FnArgT, typename BoundArgT>
  constexpr BindFrontStorage(FnArgT &&F, BoundArgT &&B)
      : Fn(static_cast<FnArgT &&>(F)), Bound(static_cast<BoundArgT &&>(B)) {}

  template <typename... CallArgsT>
  constexpr decltype(auto) operator()(CallArgsT &&...CallArgs) const {
    return Fn(Bound, static_cast<CallArgsT &&>(CallArgs)...);
  }
};

template <auto ConstFn, typename ArgT> class BindBackConstantStorage {
  ArgT Bound;

public:
  template <typename BoundArgT>
  constexpr explicit BindBackConstantStorage(BoundArgT &&B)
      : Bound(static_cast<BoundArgT &&>(B)) {}

  template <typename... CallArgsT>
  constexpr decltype(auto) operator()(CallArgsT &&...CallArgs) const {
    return ConstFn(static_cast<CallArgsT &&>(CallArgs)..., Bound);
  }
};
} // end namespace detail

/// C++20 bind_front with one bound argument. The callable and the argument
/// are stored by value.
template <typename FnT, typename BindArgT>
constexpr auto bind_front(FnT &&Fn, // NOLINT(readability-identifier-naming)
                          BindArgT &&BindArg) {
  return detail::BindFrontStorage<decay_t<FnT>, decay_t<BindArgT>>(
      static_cast<FnT &&>(Fn), static_cast<BindArgT &&>(BindArg));
}

/// C++26 bind_back with a compile-time callable and one bound argument, stored
/// by value.
template <auto ConstFn, typename BindArgT>
constexpr auto
bind_back(BindArgT &&BindArg) { // NOLINT(readability-identifier-naming)
  static_assert(ConstFn != nullptr);
  return detail::BindBackConstantStorage<ConstFn, decay_t<BindArgT>>(
      static_cast<BindArgT &&>(BindArg));
}
} // namespace llvm

#endif // LLVM_ADT_STLFORWARDCOMPAT_H
