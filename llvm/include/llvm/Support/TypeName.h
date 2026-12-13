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

#if !defined(__clang__) && !defined(__GNUC__) && defined(_MSC_VER)
#include <string_view>
#endif

// Versions of GCC prior to GCC 9 don't declare __PRETTY_FUNCTION__ as
// constexpr, and versions of MSVC prior to VS2017 15.3 (_MSC_VER 1910) don't
// declare __FUNCSIG__ as constexpr.
#if defined(__clang__) || (defined(__GNUC__) && __GNUC__ >= 9) ||              \
    (defined(_MSC_VER) && _MSC_VER >= 1910)
#define LLVM_GET_TYPE_NAME_CONSTEXPR constexpr
#define LLVM_GET_TYPE_NAME_STATIC_ASSERT 1
#else
#define LLVM_GET_TYPE_NAME_CONSTEXPR
#define LLVM_GET_TYPE_NAME_STATIC_ASSERT 0
#endif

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
inline LLVM_GET_TYPE_NAME_CONSTEXPR StringRef getTypeName() {
#if defined(__clang__) || defined(__GNUC__)
  // The name is what follows the key, up to the closing ']'.
  LLVM_GET_TYPE_NAME_CONSTEXPR size_t NameLength =
      sizeof(__PRETTY_FUNCTION__) - 1;
  LLVM_GET_TYPE_NAME_CONSTEXPR size_t KeyPos =
      detail::findInTypeName(__PRETTY_FUNCTION__, "DesiredTypeName = ");
#if LLVM_GET_TYPE_NAME_STATIC_ASSERT
  static_assert(KeyPos != size_t(-1), "Unable to find the template parameter!");
#else
  assert(KeyPos != size_t(-1) && "Unable to find the template parameter!");
#endif

  LLVM_GET_TYPE_NAME_CONSTEXPR size_t Start =
      KeyPos + sizeof("DesiredTypeName = ") - 1;

#if LLVM_GET_TYPE_NAME_STATIC_ASSERT
  static_assert(Start < NameLength && __PRETTY_FUNCTION__[NameLength - 1] == ']',
                "Name doesn't end in the substitution key!");
#else
  assert(Start < NameLength && __PRETTY_FUNCTION__[NameLength - 1] == ']' &&
         "Name doesn't end in the substitution key!");
#endif

  return StringRef(__PRETTY_FUNCTION__ + Start, NameLength - 1 - Start);
#elif defined(_MSC_VER)
  LLVM_GET_TYPE_NAME_CONSTEXPR std::string_view Name = __FUNCSIG__;

  LLVM_GET_TYPE_NAME_CONSTEXPR std::string_view Key = "getTypeName<";
  LLVM_GET_TYPE_NAME_CONSTEXPR std::string_view::size_type KeyPos =
      Name.find(Key);
#if LLVM_GET_TYPE_NAME_STATIC_ASSERT
  static_assert(KeyPos != std::string_view::npos,
                "Unable to find the template parameter!");
#else
  assert(KeyPos != std::string_view::npos &&
         "Unable to find the template parameter!");
#endif

  LLVM_GET_TYPE_NAME_CONSTEXPR std::string_view GetTypeNameStart =
      Name.substr(KeyPos);

  LLVM_GET_TYPE_NAME_CONSTEXPR std::string_view SubstitutionKey =
      GetTypeNameStart.substr(Key.size());

  // starts_with() only available in c++20
  LLVM_GET_TYPE_NAME_CONSTEXPR std::string_view RmPrefixClass =
      SubstitutionKey.find("class ") == 0
          ? SubstitutionKey.substr(sizeof("class ") - 1)
          : SubstitutionKey;
  LLVM_GET_TYPE_NAME_CONSTEXPR std::string_view RmPrefixStruct =
      RmPrefixClass.find("struct ") == 0
          ? RmPrefixClass.substr(sizeof("struct ") - 1)
          : RmPrefixClass;
  LLVM_GET_TYPE_NAME_CONSTEXPR std::string_view RmPrefixUnion =
      RmPrefixStruct.find("union ") == 0
          ? RmPrefixStruct.substr(sizeof("union ") - 1)
          : RmPrefixStruct;
  LLVM_GET_TYPE_NAME_CONSTEXPR std::string_view RmPrefixEnum =
      RmPrefixUnion.find("enum ") == 0
          ? RmPrefixUnion.substr(sizeof("enum ") - 1)
          : RmPrefixUnion;

  LLVM_GET_TYPE_NAME_CONSTEXPR auto AnglePos = RmPrefixEnum.rfind('>');
#if LLVM_GET_TYPE_NAME_STATIC_ASSERT
  static_assert(AnglePos != std::string_view::npos,
                "Unable to find the closing '>'!");
#else
  assert(AnglePos != std::string_view::npos &&
         "Unable to find the closing '>'!");
#endif

  return RmPrefixEnum.substr(0, AnglePos);
#else
  // No known technique for statically extracting a type name on this compiler.
  // We return a string that is unlikely to look like any type in LLVM.
  return "UNKNOWN_TYPE";
#endif
}

} // namespace llvm

// Don't leak out of this header file
#undef LLVM_GET_TYPE_NAME_CONSTEXPR
#undef LLVM_GET_TYPE_NAME_STATIC_ASSERT

#endif
