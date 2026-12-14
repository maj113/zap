//===- Printf.cpp - Zap's own printf formatting ---------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// The printf conversions as the Universal C runtime formats them, so Zap's
// output stays byte for byte the same without the C library: flags, width,
// precision, the length modifiers (with Microsoft's I, I32 and I64), integers,
// characters and strings (wide ones of the C locale), pointers as 16 upper
// case hex digits, and floating point exactly: the decimal digits of a double
// come from its exact value in a big integer, rounded half to even.
//
//===----------------------------------------------------------------------===//

#include "llvm/Support/Printf.h"
#include "llvm/Support/ErrorHandling.h"
#include <cstdint>
#include <cstring>

using namespace llvm;

namespace {

/// The formatted text, counted in full and stored up to the buffer's size.
struct Output {
  char *Buffer;
  size_t Size;
  size_t Length = 0;

  void put(char C) {
    if (Length < Size)
      Buffer[Length] = C;
    ++Length;
  }
  void put(const char *Text, size_t N) {
    for (size_t I = 0; I != N; ++I)
      put(Text[I]);
  }
  void fill(char C, size_t N) {
    for (; N; --N)
      put(C);
  }
};

enum : unsigned {
  LeftAlign = 1,
  ForceSign = 2,
  SpaceSign = 4,
  Alternate = 8,
  ZeroPad = 16,
};

struct Spec {
  unsigned Flags = 0;
  size_t Width = 0;
  int Precision = -1; // None.
};

/// Writes Prefix (sign, 0x), then Body padded to the width: spaces before the
/// prefix, zeros between prefix and body, or spaces after.
void emit(Output &O, const Spec &S, const char *Prefix, size_t PrefixLength,
          const char *Body, size_t BodyLength, size_t Zeros, bool ZeroFill) {
  size_t Total = PrefixLength + Zeros + BodyLength;
  size_t Padding = S.Width > Total ? S.Width - Total : 0;
  if (!(S.Flags & LeftAlign) && !ZeroFill)
    O.fill(' ', Padding);
  O.put(Prefix, PrefixLength);
  if (!(S.Flags & LeftAlign) && ZeroFill)
    O.fill('0', Padding);
  O.fill('0', Zeros);
  O.put(Body, BodyLength);
  if (S.Flags & LeftAlign)
    O.fill(' ', Padding);
}

void formatInteger(Output &O, const Spec &S, uint64_t Value, bool Negative,
                   char Conversion) {
  char Digits[24];
  char *End = Digits + sizeof(Digits), *P = End;
  unsigned Base = Conversion == 'o' ? 8 : (Conversion == 'x' || Conversion == 'X') ? 16 : 10;
  const char *Hex = Conversion == 'X' ? "0123456789ABCDEF" : "0123456789abcdef";
  for (uint64_t V = Value; V; V /= Base)
    *--P = Hex[V % Base];
  size_t Length = End - P;
  size_t Precision = S.Precision < 0 ? 1 : size_t(S.Precision);
  size_t Zeros = Precision > Length ? Precision - Length : 0;
  char Prefix[2];
  size_t PrefixLength = 0;
  if (Conversion == 'd' || Conversion == 'i') {
    if (Negative)
      Prefix[PrefixLength++] = '-';
    else if (S.Flags & ForceSign)
      Prefix[PrefixLength++] = '+';
    else if (S.Flags & SpaceSign)
      Prefix[PrefixLength++] = ' ';
  } else if (S.Flags & Alternate) {
    if (Base == 16 && Value) {
      Prefix[PrefixLength++] = '0';
      Prefix[PrefixLength++] = Conversion;
    } else if (Base == 8 && !Zeros && (!Length || *P != '0')) {
      Zeros = 1; // The first digit of %#o is 0.
    }
  }
  emit(O, S, Prefix, PrefixLength, P, Length, Zeros,
       (S.Flags & ZeroPad) && S.Precision < 0);
}

/// A non-negative big integer in base 10^9, least significant limb first.
class Decimal {
  uint32_t Limbs[130];
  unsigned Count = 0;

public:
  explicit Decimal(uint64_t Value) {
    for (; Value; Value /= 1000000000)
      Limbs[Count++] = uint32_t(Value % 1000000000);
  }
  void multiply(uint32_t Factor) {
    uint64_t Carry = 0;
    for (unsigned I = 0; I != Count; ++I) {
      uint64_t Product = uint64_t(Limbs[I]) * Factor + Carry;
      Limbs[I] = uint32_t(Product % 1000000000);
      Carry = Product / 1000000000;
    }
    for (; Carry; Carry /= 1000000000)
      Limbs[Count++] = uint32_t(Carry % 1000000000);
  }
  /// The decimal digits, without leading zeros; returns their count.
  unsigned digits(char *Out) const {
    if (!Count) {
      Out[0] = '0';
      return 1;
    }
    char *P = Out;
    char Top[10];
    int TopLength = 0;
    for (uint32_t V = Limbs[Count - 1]; V; V /= 10)
      Top[TopLength++] = char('0' + V % 10);
    while (TopLength)
      *P++ = Top[--TopLength];
    for (unsigned I = Count - 1; I-- != 0;) {
      uint32_t V = Limbs[I];
      for (int D = 8; D >= 0; --D) {
        P[D] = char('0' + V % 10);
        V /= 10;
      }
      P += 9;
    }
    return unsigned(P - Out);
  }
};

/// The exact decimal expansion of a finite positive double: the value is
/// 0.Digits * 10^Point.
struct Expansion {
  char Digits[800];
  unsigned Count;
  int Point;

  explicit Expansion(double Value) {
    uint64_t Bits;
    memcpy(&Bits, &Value, sizeof(Bits));
    int Exponent = int(Bits >> 52 & 0x7FF);
    uint64_t Mantissa = Bits & ((uint64_t(1) << 52) - 1);
    if (Exponent)
      Mantissa |= uint64_t(1) << 52;
    else
      Exponent = 1;
    Exponent -= 1075; // Value = Mantissa * 2^Exponent.
    Decimal D(Mantissa);
    int Fraction = 0;
    if (Exponent >= 0) {
      for (; Exponent >= 29; Exponent -= 29)
        D.multiply(uint32_t(1) << 29);
      D.multiply(uint32_t(1) << Exponent);
    } else {
      // Mantissa / 2^k = Mantissa * 5^k / 10^k.
      Fraction = -Exponent;
      int K = Fraction;
      for (; K >= 13; K -= 13)
        D.multiply(1220703125); // 5^13
      uint32_t Rest = 1;
      for (; K; --K)
        Rest *= 5;
      D.multiply(Rest);
    }
    Count = D.digits(Digits);
    Point = int(Count) - Fraction;
  }

  /// Rounds to the first Keep digits, half to even; Keep may be 0 or less.
  void round(int Keep) {
    if (Keep >= int(Count))
      return;
    if (Keep < 0) {
      Count = 1;
      Digits[0] = '0';
      Point += 1 - Keep; // Any value: the digits are zero.
      return;
    }
    bool Up;
    char Next = Digits[Keep];
    if (Next != '5') {
      Up = Next > '5';
    } else {
      Up = false;
      for (unsigned I = Keep + 1; I < Count; ++I)
        if (Digits[I] != '0') {
          Up = true;
          break;
        }
      if (!Up)
        Up = Keep > 0 && (Digits[Keep - 1] - '0') % 2;
    }
    Count = unsigned(Keep);
    if (!Up) {
      if (!Count) {
        Digits[0] = '0';
        Count = 1;
      }
      return;
    }
    int I = Keep - 1;
    for (; I >= 0 && Digits[I] == '9'; --I)
      Digits[I] = '0';
    if (I >= 0) {
      ++Digits[I];
      return;
    }
    // All nines (or no digits): 1 followed by zeros, one place higher.
    for (unsigned J = Count; J; --J)
      Digits[J] = Digits[J - 1];
    Digits[0] = '1';
    ++Count;
    ++Point;
  }

  bool isZero() const { return Count == 1 && Digits[0] == '0'; }
  char digit(int I) const {
    return I >= 0 && unsigned(I) < Count ? Digits[I] : '0';
  }
};

/// The body of %f: Precision digits after the point.
size_t fixedBody(char *Out, const Expansion &E, int Precision, bool Point) {
  char *P = Out;
  if (E.isZero() || E.Point <= 0) {
    *P++ = '0';
  } else {
    for (int I = 0; I < E.Point; ++I)
      *P++ = E.digit(I);
  }
  if (Precision || Point)
    *P++ = '.';
  int Leading = E.isZero() ? 0 : E.Point;
  for (int I = 0; I < Precision; ++I)
    *P++ = E.isZero() ? '0' : E.digit(Leading + I);
  return P - Out;
}

/// The body of %e: one digit, the point, Precision digits, the exponent.
size_t exponentBody(char *Out, const Expansion &E, int Precision, bool Point,
                    char Letter) {
  char *P = Out;
  *P++ = E.digit(0);
  if (Precision || Point)
    *P++ = '.';
  for (int I = 1; I <= Precision; ++I)
    *P++ = E.digit(I);
  int Exponent = E.isZero() ? 0 : E.Point - 1;
  *P++ = Letter;
  *P++ = Exponent < 0 ? '-' : '+';
  unsigned Magnitude = unsigned(Exponent < 0 ? -Exponent : Exponent);
  char Digits[4];
  int N = 0;
  for (; Magnitude; Magnitude /= 10)
    Digits[N++] = char('0' + Magnitude % 10);
  while (N < 2)
    Digits[N++] = '0';
  while (N)
    *P++ = Digits[--N];
  return P - Out;
}

/// %a: 0x, one hex digit, the point, Precision hex digits (13 by default),
/// p and the binary exponent.
size_t hexBody(char *Out, uint64_t Bits, int Precision, bool Point,
               bool Upper) {
  const char *Hex = Upper ? "0123456789ABCDEF" : "0123456789abcdef";
  int Exponent = int(Bits >> 52 & 0x7FF);
  uint64_t Mantissa = Bits & ((uint64_t(1) << 52) - 1);
  unsigned Lead = Exponent ? 1 : 0;
  if (!Exponent && Mantissa)
    Exponent = 1;
  int Binary = (Exponent || Mantissa) ? Exponent - 1023 : 0;
  if (Precision < 0)
    Precision = 13;
  if (Precision < 13) {
    // Round the mantissa to Precision hex digits, half to even.
    unsigned Drop = unsigned(13 - Precision) * 4;
    uint64_t Half = uint64_t(1) << (Drop - 1);
    uint64_t Rest = Mantissa & ((Half << 1) - 1);
    Mantissa >>= Drop;
    // The parity is the last kept digit's: the leading one without others.
    bool Odd = Precision ? Mantissa & 1 : Lead & 1;
    if (Rest > Half || (Rest == Half && Odd))
      ++Mantissa;
    if (Mantissa >> (Precision * 4)) {
      Mantissa &= (uint64_t(1) << (Precision * 4)) - 1;
      ++Lead;
    }
    Mantissa <<= Drop;
  }
  char *P = Out;
  *P++ = '0';
  *P++ = Upper ? 'X' : 'x';
  *P++ = Hex[Lead];
  if (Precision || Point)
    *P++ = '.';
  for (int I = 0; I < Precision; ++I)
    *P++ = I < 13 ? Hex[Mantissa >> (48 - 4 * I) & 15] : '0';
  *P++ = Upper ? 'P' : 'p';
  *P++ = Binary < 0 ? '-' : '+';
  unsigned Magnitude = unsigned(Binary < 0 ? -Binary : Binary);
  char Digits[6];
  int N = 0;
  do
    Digits[N++] = char('0' + Magnitude % 10);
  while (Magnitude /= 10);
  while (N)
    *P++ = Digits[--N];
  return P - Out;
}

void formatFloat(Output &O, const Spec &S, double Value, char Conversion) {
  uint64_t Bits;
  memcpy(&Bits, &Value, sizeof(Bits));
  bool Negative = Bits >> 63;
  bool Upper = Conversion >= 'A' && Conversion <= 'Z';
  char Prefix[1];
  size_t PrefixLength = 0;
  if (Negative)
    Prefix[PrefixLength++] = '-';
  else if (S.Flags & ForceSign)
    Prefix[PrefixLength++] = '+';
  else if (S.Flags & SpaceSign)
    Prefix[PrefixLength++] = ' ';

  if ((Bits >> 52 & 0x7FF) == 0x7FF) {
    uint64_t Payload = Bits & ((uint64_t(1) << 52) - 1);
    const char *Text;
    if (!Payload)
      Text = Upper ? "INF" : "inf";
    else if (!(Payload >> 51))
      Text = Upper ? "NAN(SNAN)" : "nan(snan)";
    else if (Negative && Payload == uint64_t(1) << 51)
      Text = Upper ? "NAN(IND)" : "nan(ind)";
    else
      Text = Upper ? "NAN" : "nan";
    size_t TextLength = strlen(Text);
    char Lower = char(Conversion | 0x20);
    if (!(S.Flags & Alternate) || S.Precision != 0 || Lower == 'g') {
      emit(O, S, Prefix, PrefixLength, Text, TextLength, 0, false);
      return;
    }
    // '#' with precision 0 puts the point into the text as into digits:
    // after the sign of a negative value (and %a's 0x, which only a negative
    // value gets), with the width's zeros before it; else after the text's
    // first letter.
    char Body[12];
    if (Negative) {
      char Lead[3] = {'-', '0', Upper ? 'X' : 'x'};
      Body[0] = '.';
      memcpy(Body + 1, Text, TextLength);
      emit(O, S, Lead, Lower == 'a' ? 3 : 1, Body, TextLength + 1, 0,
           S.Flags & ZeroPad);
    } else {
      Body[0] = Text[0];
      Body[1] = '.';
      memcpy(Body + 2, Text + 1, TextLength - 1);
      emit(O, S, Prefix, PrefixLength, Body, TextLength + 1, 0, false);
    }
    return;
  }

  bool Point = S.Flags & Alternate;
  bool ZeroFill = S.Flags & ZeroPad;
  char Body[1200];
  size_t Length;
  char Lower = char(Conversion | 0x20);
  if (Lower == 'a') {
    // The zeros of the width go between 0x and the digits.
    Length = hexBody(Body, Bits, S.Precision, Point, Upper);
    char Lead[3];
    size_t LeadLength = 0;
    if (PrefixLength)
      Lead[LeadLength++] = Prefix[0];
    Lead[LeadLength++] = Body[0];
    Lead[LeadLength++] = Body[1];
    emit(O, S, Lead, LeadLength, Body + 2, Length - 2, 0, ZeroFill);
    return;
  }

  int Precision = S.Precision < 0 ? 6 : S.Precision;
  Expansion E(Negative ? -Value : Value);
  if (Lower == 'f') {
    E.round(E.isZero() ? 0 : E.Point + Precision);
    Length = fixedBody(Body, E, Precision, Point);
  } else if (Lower == 'e') {
    E.round(Precision + 1);
    Length = exponentBody(Body, E, Precision, Point, Upper ? 'E' : 'e');
  } else {
    int Significant = Precision ? Precision : 1;
    E.round(Significant);
    int Exponent = E.isZero() ? 0 : E.Point - 1;
    if (Exponent < Significant && Exponent >= -4)
      Length = fixedBody(Body, E, Significant - 1 - Exponent, Point);
    else
      Length = exponentBody(Body, E, Significant - 1, Point, Upper ? 'E' : 'e');
    if (!Point) {
      // Without '#', no trailing zeros after the point, nor a bare point.
      size_t Mantissa = 0;
      while (Mantissa < Length && (Body[Mantissa] | 0x20) != 'e')
        ++Mantissa;
      size_t Dot = 0;
      while (Dot < Mantissa && Body[Dot] != '.')
        ++Dot;
      if (Dot < Mantissa) {
        size_t Keep = Mantissa;
        while (Keep > Dot + 1 && Body[Keep - 1] == '0')
          --Keep;
        if (Keep == Dot + 1)
          Keep = Dot;
        memmove(Body + Keep, Body + Mantissa, Length - Mantissa);
        Length -= Mantissa - Keep;
      }
    }
  }
  emit(O, S, Prefix, PrefixLength, Body, Length, 0, ZeroFill);
}

/// A wide character of the C locale as one byte: false if it has none.
bool narrow(wchar_t C, char &Out) {
  if (unsigned(C) > 0xFF)
    return false;
  Out = char(C);
  return true;
}

} // namespace

int llvm::formatPrintf(char *Buffer, size_t Size, const char *Format,
                       va_list Args) {
  Output O{Buffer, Size};
  for (const char *F = Format; *F; ++F) {
    if (*F != '%') {
      O.put(*F);
      continue;
    }
    ++F;
    Spec S;
    for (;; ++F) {
      if (*F == '-')
        S.Flags |= LeftAlign;
      else if (*F == '+')
        S.Flags |= ForceSign;
      else if (*F == ' ')
        S.Flags |= SpaceSign;
      else if (*F == '#')
        S.Flags |= Alternate;
      else if (*F == '0')
        S.Flags |= ZeroPad;
      else
        break;
    }
    if (*F == '*') {
      int Width = va_arg(Args, int);
      if (Width < 0) {
        S.Flags |= LeftAlign;
        Width = -Width;
      }
      S.Width = size_t(Width);
      ++F;
    } else {
      for (; *F >= '0' && *F <= '9'; ++F)
        S.Width = S.Width * 10 + size_t(*F - '0');
    }
    if (*F == '.') {
      ++F;
      if (*F == '*') {
        int Precision = va_arg(Args, int);
        S.Precision = Precision < 0 ? -1 : Precision;
        ++F;
      } else {
        S.Precision = 0;
        for (; *F >= '0' && *F <= '9'; ++F)
          S.Precision = S.Precision * 10 + (*F - '0');
      }
    }
    if (S.Flags & LeftAlign)
      S.Flags &= ~ZeroPad;
    if (S.Flags & ForceSign)
      S.Flags &= ~SpaceSign;

    // The argument's size: 1, 2, 4 or 8 bytes, 0 for int; and for characters
    // and strings, wide (l, w) or narrow (h).
    unsigned ArgSize = 0;
    bool Wide = false, Narrow = false;
    switch (*F) {
    case 'h':
      if (F[1] == 'h') {
        ArgSize = 1;
        ++F;
      } else {
        ArgSize = 2;
        Narrow = true;
      }
      ++F;
      break;
    case 'l':
      if (F[1] == 'l') {
        ArgSize = 8;
        ++F;
      } else {
        ArgSize = sizeof(long); // 4 on Windows, 8 on Linux.
        Wide = true;
      }
      ++F;
      break;
    case 'j':
    case 'z':
    case 't':
      ArgSize = 8;
      ++F;
      break;
    case 'L':
      ++F;
      break;
    case 'w':
      Wide = true;
      ++F;
      break;
    case 'I':
      if (F[1] == '6' && F[2] == '4') {
        ArgSize = 8;
        F += 3;
      } else if (F[1] == '3' && F[2] == '2') {
        ArgSize = 4;
        F += 3;
      } else {
        ArgSize = 8;
        ++F;
      }
      break;
    default:
      break;
    }

    char C = *F;
    switch (C) {
    case '%':
      O.put('%');
      break;
    case 'd':
    case 'i': {
      int64_t V = ArgSize == 8 ? va_arg(Args, int64_t) : va_arg(Args, int);
      if (ArgSize == 1)
        V = int8_t(V);
      else if (ArgSize == 2)
        V = int16_t(V);
      uint64_t Magnitude = V < 0 ? 0 - uint64_t(V) : uint64_t(V);
      formatInteger(O, S, Magnitude, V < 0, C);
      break;
    }
    case 'u':
    case 'o':
    case 'x':
    case 'X': {
      uint64_t V =
          ArgSize == 8 ? va_arg(Args, uint64_t) : va_arg(Args, unsigned);
      if (ArgSize == 1)
        V = uint8_t(V);
      else if (ArgSize == 2)
        V = uint16_t(V);
      formatInteger(O, S, V, false, C);
      break;
    }
    case 'p': {
      uint64_t V = uint64_t(va_arg(Args, void *));
      char Digits[16];
      for (int I = 15; I >= 0; --I, V >>= 4)
        Digits[I] = "0123456789ABCDEF"[V & 15];
      emit(O, S, nullptr, 0, Digits, 16, 0, false);
      break;
    }
    case 'c':
    case 'C': {
      char Ch;
      if (Wide || (C == 'C' && !Narrow)) {
        // A wide character without a byte prints nothing, padding included.
        if (!narrow(wchar_t(va_arg(Args, int)), Ch))
          break;
      } else {
        Ch = char(va_arg(Args, int));
      }
      emit(O, S, nullptr, 0, &Ch, 1, 0, S.Flags & ZeroPad);
      break;
    }
    case 's':
    case 'S': {
      size_t Max = S.Precision < 0 ? size_t(-1) : size_t(S.Precision);
      if (Wide || (C == 'S' && !Narrow)) {
        const wchar_t *Text = va_arg(Args, const wchar_t *);
        if (!Text)
          Text = L"(null)";
        size_t N = 0;
        while (N < Max && Text[N])
          ++N;
        char Byte;
        for (size_t I = 0; I != N; ++I)
          if (!narrow(Text[I], Byte))
            return -1;
        size_t Padding = S.Width > N ? S.Width - N : 0;
        if (!(S.Flags & LeftAlign))
          O.fill(S.Flags & ZeroPad ? '0' : ' ', Padding);
        for (size_t I = 0; I != N; ++I)
          O.put(char(Text[I]));
        if (S.Flags & LeftAlign)
          O.fill(' ', Padding);
      } else {
        const char *Text = va_arg(Args, const char *);
        if (!Text)
          Text = "(null)";
        size_t N = 0;
        while (N < Max && Text[N])
          ++N;
        emit(O, S, nullptr, 0, Text, N, 0, S.Flags & ZeroPad);
      }
      break;
    }
    case 'e':
    case 'E':
    case 'f':
    case 'F':
    case 'g':
    case 'G':
    case 'a':
    case 'A':
      formatFloat(O, S, va_arg(Args, double), C);
      break;
    case 'n':
      // The C runtime refuses %n unless a program enables it; Zap does not.
      report_fatal_error("printf: %n is not supported");
    default:
      // The C runtime's invalid parameter handler ends the program.
      report_fatal_error("printf: invalid conversion");
    }
  }
  return int(O.Length);
}

int llvm::formatToBufferV(char *Buffer, size_t Size, const char *Format,
                          va_list Args) {
  int Length = formatPrintf(Buffer, Size, Format, Args);
  if (Length >= 0 && Size)
    Buffer[size_t(Length) < Size ? size_t(Length) : Size - 1] = '\0';
  return Length;
}

int llvm::formatToBuffer(char *Buffer, size_t Size, const char *Format, ...) {
  va_list Args;
  va_start(Args, Format);
  int Length = formatToBufferV(Buffer, Size, Format, Args);
  va_end(Args);
  return Length;
}
