//===- llvm/ADT/ADL.h - Argument dependent lookup utilities -----*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef LLVM_ADT_ADL_H
#define LLVM_ADT_ADL_H

#include "llvm/Support/type_traits.h"

namespace llvm {

// Only used by compiler if both template types are the same.  Useful when
// using SFINAE to test for the existence of member functions.
template <typename T, T> struct SameType;

namespace adl_detail {

// What std::begin and the other std:: range accessors do: the member function,
// called on a const lvalue when the range is an rvalue (std::begin takes
// `C &` or `const C &`), or on an array its bounds; otherwise the function
// argument-dependent lookup finds.
template <typename RangeT>
using MemberRange = conditional_t<is_lvalue_reference_v<RangeT>, RangeT,
                                  const remove_reference_t<RangeT> &>;

template <typename RangeT>
constexpr auto begin_impl(RangeT &&range, int)
    -> decltype(static_cast<MemberRange<RangeT>>(range).begin()) {
  return static_cast<MemberRange<RangeT>>(range).begin();
}
template <typename T, size_t N> constexpr T *begin_impl(T (&range)[N], int) {
  return range;
}
template <typename RangeT>
constexpr auto begin_impl(RangeT &&range, long)
    -> decltype(begin(static_cast<RangeT &&>(range))) {
  return begin(static_cast<RangeT &&>(range));
}

template <typename RangeT>
constexpr auto end_impl(RangeT &&range, int)
    -> decltype(static_cast<MemberRange<RangeT>>(range).end()) {
  return static_cast<MemberRange<RangeT>>(range).end();
}
template <typename T, size_t N> constexpr T *end_impl(T (&range)[N], int) {
  return range + N;
}
template <typename RangeT>
constexpr auto end_impl(RangeT &&range, long)
    -> decltype(end(static_cast<RangeT &&>(range))) {
  return end(static_cast<RangeT &&>(range));
}

template <typename RangeT>
constexpr auto rbegin_impl(RangeT &&range, int)
    -> decltype(static_cast<MemberRange<RangeT>>(range).rbegin()) {
  return static_cast<MemberRange<RangeT>>(range).rbegin();
}
template <typename RangeT>
constexpr auto rbegin_impl(RangeT &&range, long)
    -> decltype(rbegin(static_cast<RangeT &&>(range))) {
  return rbegin(static_cast<RangeT &&>(range));
}

template <typename RangeT>
constexpr auto rend_impl(RangeT &&range, int)
    -> decltype(static_cast<MemberRange<RangeT>>(range).rend()) {
  return static_cast<MemberRange<RangeT>>(range).rend();
}
template <typename RangeT>
constexpr auto rend_impl(RangeT &&range, long)
    -> decltype(rend(static_cast<RangeT &&>(range))) {
  return rend(static_cast<RangeT &&>(range));
}

template <typename RangeT>
constexpr auto size_impl(RangeT &&range, int)
    -> decltype(static_cast<MemberRange<RangeT>>(range).size()) {
  return static_cast<MemberRange<RangeT>>(range).size();
}
template <typename T, size_t N>
constexpr size_t size_impl(T (&)[N], int) {
  return N;
}
template <typename RangeT>
constexpr auto size_impl(RangeT &&range, long)
    -> decltype(size(static_cast<RangeT &&>(range))) {
  return size(static_cast<RangeT &&>(range));
}

} // end namespace adl_detail

/// Returns the begin iterator to \p range using `std::begin` and
/// function found through Argument-Dependent Lookup (ADL).
template <typename RangeT>
constexpr auto adl_begin(RangeT &&range)
    -> decltype(adl_detail::begin_impl(static_cast<RangeT &&>(range), 0)) {
  return adl_detail::begin_impl(static_cast<RangeT &&>(range), 0);
}

/// Returns the end iterator to \p range using `std::end` and
/// functions found through Argument-Dependent Lookup (ADL).
template <typename RangeT>
constexpr auto adl_end(RangeT &&range)
    -> decltype(adl_detail::end_impl(static_cast<RangeT &&>(range), 0)) {
  return adl_detail::end_impl(static_cast<RangeT &&>(range), 0);
}

/// Returns the reverse-begin iterator to \p range using `std::rbegin` and
/// function found through Argument-Dependent Lookup (ADL).
template <typename RangeT>
constexpr auto adl_rbegin(RangeT &&range)
    -> decltype(adl_detail::rbegin_impl(static_cast<RangeT &&>(range), 0)) {
  return adl_detail::rbegin_impl(static_cast<RangeT &&>(range), 0);
}

/// Returns the reverse-end iterator to \p range using `std::rend` and
/// functions found through Argument-Dependent Lookup (ADL).
template <typename RangeT>
constexpr auto adl_rend(RangeT &&range)
    -> decltype(adl_detail::rend_impl(static_cast<RangeT &&>(range), 0)) {
  return adl_detail::rend_impl(static_cast<RangeT &&>(range), 0);
}

/// Returns the size of \p range using `std::size` and functions found through
/// Argument-Dependent Lookup (ADL).
template <typename RangeT>
constexpr auto adl_size(RangeT &&range)
    -> decltype(adl_detail::size_impl(static_cast<RangeT &&>(range), 0)) {
  return adl_detail::size_impl(static_cast<RangeT &&>(range), 0);
}

namespace detail {

template <typename RangeT>
using IterOfRange = decltype(adl_begin(declval<RangeT &>()));

template <typename RangeT>
using ValueOfRange =
    remove_reference_t<decltype(*adl_begin(declval<RangeT &>()))>;

} // namespace detail
} // namespace llvm

#endif // LLVM_ADT_ADL_H
