//===- TypeName.h -----------------------------------------------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef LLVM_SUPPORT_TYPENAME_H
#define LLVM_SUPPORT_TYPENAME_H

#include <cassert>
#include <cstddef>

#include "llvm/ADT/StringRef.h"

namespace llvm {

namespace detail {
/// The position of the first \p Key in \p Name, or -1, in constant
/// expressions too.
template <size_t NameSize, size_t KeySize>
constexpr size_t findInTypeName(const char (&Name)[NameSize],
                                const char (&Key)[KeySize]) {
  for (size_t I = 0; I + KeySize - 1 <= NameSize - 1; ++I) {
    size_t J = 0;
    while (J != KeySize - 1 && Name[I + J] == Key[J])
      ++J;
    if (J == KeySize - 1)
      return I;
  }
  return size_t(-1);
}
} // namespace detail

/// We provide a function which tries to compute the (demangled) name of a type
/// statically.
///
/// This routine may fail on some platforms or for particularly unusual types.
/// Do not use it for anything other than logging and debugging aids. It isn't
/// portable or dependendable in any real sense.
///
/// The returned StringRef will point into a static storage duration string.
/// However, it may not be null terminated and may be some strangely aligned
/// inner substring of a larger string.
template <typename DesiredTypeName>
constexpr StringRef getTypeName() {
  // The name is what follows the key, up to the closing ']'.
  constexpr size_t NameLength = sizeof(__PRETTY_FUNCTION__) - 1;
  constexpr size_t KeyPos =
      detail::findInTypeName(__PRETTY_FUNCTION__, "DesiredTypeName = ");
  static_assert(KeyPos != size_t(-1), "Unable to find the template parameter!");

  constexpr size_t Start = KeyPos + sizeof("DesiredTypeName = ") - 1;

  static_assert(Start < NameLength && __PRETTY_FUNCTION__[NameLength - 1] == ']',
                "Name doesn't end in the substitution key!");

  return StringRef(__PRETTY_FUNCTION__ + Start, NameLength - 1 - Start);
}

} // namespace llvm

#endif
