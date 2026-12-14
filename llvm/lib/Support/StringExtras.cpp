//===-- StringExtras.cpp - Implement the StringExtras header --------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// This file implements the StringExtras.h header
//
//===----------------------------------------------------------------------===//

#include "llvm/ADT/StringExtras.h"
#include "llvm/ADT/APFloat.h"
#include "llvm/ADT/SmallVector.h"
#include "llvm/Support/Error.h"
#include "llvm/Support/raw_ostream.h"
#include <cctype>
#include <string>

using namespace llvm;

/// strtod and strtof in the C locale, as the UCRT reads them: the digits of
/// a decimal or hex number go to APFloat (correctly rounded, half to even);
/// "nan" is the NaN with every payload bit set, "nan(ind)" the negative
/// default NaN whatever the sign, "nan(snan)" a signalling one.
template <typename T, typename Bits>
static T parseCNumber(StringRef S, size_t &Length, const fltSemantics &Sem,
                      Bits AllOnesNaN, Bits Indefinite, Bits Signalling) {
  Length = 0;
  size_t I = 0;
  while (I < S.size() && isSpace(S[I]))
    ++I;
  bool Negative = false;
  if (I < S.size() && (S[I] == '+' || S[I] == '-'))
    Negative = S[I++] == '-';
  StringRef R = S.substr(I);
  auto StartsWith = [&](StringRef Word) {
    return R.size() >= Word.size() &&
           R.take_front(Word.size()).equals_insensitive(Word);
  };
  auto FromBits = [&](Bits B) {
    T Value;
    memcpy(&Value, &B, sizeof(Value));
    return Value;
  };
  Bits SignBit = Bits(1) << (sizeof(Bits) * 8 - 1);

  if (StartsWith("inf")) {
    Length = I + (StartsWith("infinity") ? 8 : 3);
    return FromBits(
        Bits(APFloat::getInf(Sem, Negative).bitcastToAPInt().getZExtValue()));
  }
  if (StartsWith("nan")) {
    size_t N = 3;
    StringRef Chars;
    if (R.size() > 3 && R[3] == '(') {
      size_t J = 4;
      while (J < R.size() && (isAlnum(R[J]) || R[J] == '_'))
        ++J;
      if (J < R.size() && R[J] == ')') {
        Chars = R.slice(4, J);
        N = J + 1;
      }
    }
    Length = I + N;
    if (Chars.equals_insensitive("ind"))
      return FromBits(Indefinite);
    Bits B = Chars.equals_insensitive("snan") ? Signalling : AllOnesNaN;
    return FromBits(Negative ? B | SignBit : B);
  }

  SmallString<64> Number;
  size_t N = 0;
  auto ScanExponent = [&](char Letter) {
    if (N < R.size() && (R[N] | 0x20) == Letter) {
      size_t K = N + 1;
      if (K < R.size() && (R[K] == '+' || R[K] == '-'))
        ++K;
      if (K < R.size() && isDigit(R[K])) {
        while (K < R.size() && isDigit(R[K]))
          ++K;
        Number += 'p' == Letter ? "p" : "e";
        Number += R.slice(N + 1, K);
        N = K;
        return;
      }
    }
    if ('p' == Letter)
      Number += "p0"; // APFloat needs a hex number's exponent.
  };
  auto HexMantissa = [&](size_t J) {
    return J < R.size() &&
           (isHexDigit(R[J]) ||
            (R[J] == '.' && J + 1 < R.size() && isHexDigit(R[J + 1])));
  };
  if (R.size() >= 2 && R[0] == '0' && (R[1] | 0x20) == 'x' && HexMantissa(2)) {
    N = 2;
    while (N < R.size() && isHexDigit(R[N]))
      ++N;
    if (N < R.size() && R[N] == '.') {
      ++N;
      while (N < R.size() && isHexDigit(R[N]))
        ++N;
    }
    Number = R.take_front(N);
    ScanExponent('p');
  } else {
    size_t Digits = 0;
    while (N < R.size() && isDigit(R[N]))
      ++N, ++Digits;
    if (N < R.size() && R[N] == '.') {
      ++N;
      while (N < R.size() && isDigit(R[N]))
        ++N, ++Digits;
    }
    if (!Digits)
      return T(0);
    Number = R.take_front(N);
    ScanExponent('e');
  }
  APFloat Value(Sem);
  // A well-formed number: APFloat's only failure would be a parse error.
  (void)cantFail(
      Value.convertFromString(Number, APFloat::rmNearestTiesToEven));
  if (Negative)
    Value.changeSign();
  Length = I + N;
  return FromBits(Bits(Value.bitcastToAPInt().getZExtValue()));
}

double llvm::parseDoublePrefix(StringRef S, size_t &Length) {
  return parseCNumber<double, uint64_t>(
      S, Length, APFloat::IEEEdouble(), 0x7FFFFFFFFFFFFFFFULL,
      0xFFF8000000000000ULL, 0x7FF0000000000001ULL);
}

float llvm::parseFloatPrefix(StringRef S, size_t &Length) {
  return parseCNumber<float, uint32_t>(S, Length, APFloat::IEEEsingle(),
                                       0x7FFFFFFFU, 0xFFC00000U, 0x7F800001U);
}

/// getToken - This function extracts one token from source, ignoring any
/// leading characters that appear in the Delimiters string, and ending the
/// token at any of the characters that appear in the Delimiters string.  If
/// there are no tokens in the source string, an empty string is returned.
/// The function returns a pair containing the extracted token and the
/// remaining tail string.
std::pair<StringRef, StringRef> llvm::getToken(StringRef Source,
                                               StringRef Delimiters) {
  // Figure out where the token starts.
  StringRef::size_type Start = Source.find_first_not_of(Delimiters);

  // Find the next occurrence of the delimiter.
  StringRef::size_type End = Source.find_first_of(Delimiters, Start);

  return {Source.slice(Start, End), Source.substr(End)};
}

/// SplitString - Split up the specified string according to the specified
/// delimiters, appending the result fragments to the output list.
void llvm::SplitString(StringRef Source,
                       SmallVectorImpl<StringRef> &OutFragments,
                       StringRef Delimiters) {
  std::pair<StringRef, StringRef> S = getToken(Source, Delimiters);
  while (!S.first.empty()) {
    OutFragments.push_back(S.first);
    S = getToken(S.second, Delimiters);
  }
}

void llvm::printEscapedString(StringRef Name, raw_ostream &Out) {
  for (unsigned char C : Name) {
    if (C == '\\')
      Out << '\\' << C;
    else if (isPrint(C) && C != '"')
      Out << C;
    else
      Out << '\\' << hexdigit(C >> 4) << hexdigit(C & 0x0F);
  }
}

void llvm::printLowerCase(StringRef String, raw_ostream &Out) {
  for (const char C : String)
    Out << toLower(C);
}
