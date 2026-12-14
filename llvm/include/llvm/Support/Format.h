//===- Format.h - Efficient printf-style formatting for streams -*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// This file implements the format() function, which can be used with other
// LLVM subsystems to provide printf-style formatting.  This gives all the power
// and risk of printf.  This can be used like this (with raw_ostreams as an
// example):
//
//    OS << "mynumber: " << format("%4.5f", 1234.412) << '\n';
//
// Or if you prefer:
//
//  OS << format("mynumber: %4.5f\n", 1234.412);
//
//===----------------------------------------------------------------------===//

#ifndef LLVM_SUPPORT_FORMAT_H
#define LLVM_SUPPORT_FORMAT_H

#include "llvm/ADT/ArrayRef.h"
#include "llvm/ADT/STLExtras.h"
#include "llvm/ADT/StringRef.h"
#include "llvm/Support/Compiler.h"
#include "llvm/Support/DataTypes.h"
#include "llvm/Support/Printf.h"
#include "llvm/Support/raw_ostream.h"
#include <cassert>
#include <cstddef>
#include <utility>

namespace llvm {

/// These are templated helper classes used by the format function that
/// capture the object to be formatted and the format string. When actually
/// printed, this synthesizes the string into a temporary buffer provided and
/// returns whether or not it is big enough.

namespace detail {
template <typename T> struct decay_if_c_char_array {
  using type = T;
};
template <std::size_t N> struct decay_if_c_char_array<char[N]> {
  using type = const char *;
};
template <typename T>
using decay_if_c_char_array_t = typename decay_if_c_char_array<T>::type;

/// One argument of a format_object, told apart from the others by its index.
template <std::size_t I, typename T> struct FormatArgument {
  T Value;
};

/// A format_object's arguments: plain members, one base each, rather than a
/// std::tuple, whose instantiation costs far more than the formatting does.
template <typename Indices, typename... Ts> struct FormatArguments;
template <std::size_t... Is, typename... Ts>
struct FormatArguments<std::index_sequence<Is...>, Ts...>
    : FormatArgument<Is, Ts>... {
  explicit FormatArguments(const Ts &...Vals)
      : FormatArgument<Is, Ts>{Vals}... {}
};
} // namespace detail

template <typename... Ts> class format_object {
  const char *Fmt;
  detail::FormatArguments<std::index_sequence_for<Ts...>,
                          detail::decay_if_c_char_array_t<Ts>...>
      Vals;

  template <std::size_t... Is>
  int snprint_tuple(char *Buffer, unsigned BufferSize,
                    std::index_sequence<Is...>) const {
    // Without arguments the string is text (createStringError's plain
    // message): no conversion may read an argument that is not there.
    if constexpr (sizeof...(Is) == 0)
      return formatToBuffer(Buffer, BufferSize, "%s", Fmt);
    else
      return formatToBuffer(
          Buffer, BufferSize, Fmt,
          static_cast<const detail::FormatArgument<
              Is, detail::decay_if_c_char_array_t<Ts>> &>(Vals)
              .Value...);
  }

public:
  format_object(const char *fmt, const Ts &...vals) : Fmt(fmt), Vals(vals...) {
    static_assert(
        (std::is_scalar_v<detail::decay_if_c_char_array_t<Ts>> && ...),
        "format can't be used with non fundamental / non pointer type");
  }

  int snprint(char *Buffer, unsigned BufferSize) const {
    return snprint_tuple(Buffer, BufferSize, std::index_sequence_for<Ts...>());
  }
};

template <typename... Ts>
raw_ostream &operator<<(raw_ostream &OS, format_object<Ts...> Fmt) {
  // Stream through an explicitly-typed function_ref. Passing the lambda
  // directly is ambiguous when block pointer conversions are enabled due to a
  // competing raw_ostream::operator<<(const void *) candidate. This ambiguity
  // affects the Swift compiler because it contains Swift code that
  // interoperates with C++ code that instantiates this template, and Swift's
  // C++ interoperability enables block pointer conversions.
  auto Print = [&Fmt](char *Buf, size_t Size) -> int {
    return Fmt.snprint(Buf, Size);
  };
  OS << function_ref<int(char *, size_t)>(Print);
  return OS;
}

/// These are helper functions used to produce formatted output.  They use
/// template type deduction to construct the appropriate instance of the
/// format_object class to simplify their construction.
///
/// This is typically used like:
/// \code
///   OS << format("%0.4f", myfloat) << '\n';
/// \endcode

template <typename... Ts>
inline format_object<Ts...> format(const char *Fmt, const Ts &... Vals) {
  return format_object<Ts...>(Fmt, Vals...);
}

/// This is a helper class for left_justify, right_justify, and center_justify.
class FormattedString {
public:
  enum Justification { JustifyNone, JustifyLeft, JustifyRight, JustifyCenter };
  FormattedString(StringRef S, unsigned W, Justification J)
      : Str(S), Width(W), Justify(J) {}

private:
  StringRef Str;
  unsigned Width;
  Justification Justify;
  friend class raw_ostream;
};

/// left_justify - append spaces after string so total output is
/// \p Width characters.  If \p Str is larger that \p Width, full string
/// is written with no padding.
inline FormattedString left_justify(StringRef Str, unsigned Width) {
  return FormattedString(Str, Width, FormattedString::JustifyLeft);
}

/// right_justify - add spaces before string so total output is
/// \p Width characters.  If \p Str is larger that \p Width, full string
/// is written with no padding.
inline FormattedString right_justify(StringRef Str, unsigned Width) {
  return FormattedString(Str, Width, FormattedString::JustifyRight);
}

/// center_justify - add spaces before and after string so total output is
/// \p Width characters.  If \p Str is larger that \p Width, full string
/// is written with no padding.
inline FormattedString center_justify(StringRef Str, unsigned Width) {
  return FormattedString(Str, Width, FormattedString::JustifyCenter);
}

/// This is a helper class used for format_hex() and format_decimal().
class FormattedNumber {
  uint64_t HexValue;
  int64_t DecValue;
  unsigned Width;
  bool Hex;
  bool Upper;
  bool HexPrefix;
  friend class raw_ostream;

public:
  FormattedNumber(uint64_t HV, int64_t DV, unsigned W, bool H, bool U,
                  bool Prefix)
      : HexValue(HV), DecValue(DV), Width(W), Hex(H), Upper(U),
        HexPrefix(Prefix) {}
};

/// format_hex - Output \p N as a fixed width hexadecimal. If number will not
/// fit in width, full number is still printed.  Examples:
///   OS << format_hex(255, 4)              => 0xff
///   OS << format_hex(255, 4, true)        => 0xFF
///   OS << format_hex(255, 6)              => 0x00ff
///   OS << format_hex(255, 2)              => 0xff
inline FormattedNumber format_hex(uint64_t N, unsigned Width,
                                  bool Upper = false) {
  assert(Width <= 18 && "hex width must be <= 18");
  return FormattedNumber(N, 0, Width, true, Upper, true);
}

/// format_hex_no_prefix - Output \p N as a fixed width hexadecimal. Does not
/// prepend '0x' to the outputted string.  If number will not fit in width,
/// full number is still printed.  Examples:
///   OS << format_hex_no_prefix(255, 2)              => ff
///   OS << format_hex_no_prefix(255, 2, true)        => FF
///   OS << format_hex_no_prefix(255, 4)              => 00ff
///   OS << format_hex_no_prefix(255, 1)              => ff
inline FormattedNumber format_hex_no_prefix(uint64_t N, unsigned Width,
                                            bool Upper = false) {
  assert(Width <= 16 && "hex width must be <= 16");
  return FormattedNumber(N, 0, Width, true, Upper, false);
}

/// format_decimal - Output \p N as a right justified, fixed-width decimal. If
/// number will not fit in width, full number is still printed.  Examples:
///   OS << format_decimal(0, 5)     => "    0"
///   OS << format_decimal(255, 5)   => "  255"
///   OS << format_decimal(-1, 3)    => " -1"
///   OS << format_decimal(12345, 3) => "12345"
inline FormattedNumber format_decimal(int64_t N, unsigned Width) {
  return FormattedNumber(0, N, Width, false, false, false);
}

} // end namespace llvm

#endif
