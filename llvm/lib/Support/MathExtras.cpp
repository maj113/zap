//===-- MathExtras.cpp - Implement the MathExtras header --------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// This file implements the MathExtras.h header
//
//===----------------------------------------------------------------------===//

#include "llvm/Support/MathExtras.h"
#include "llvm/ADT/APInt.h"

#ifdef _MSC_VER
#include <limits>
#else
#include <cmath>
#endif

namespace llvm {

#if defined(_MSC_VER)
  // Visual Studio defines the HUGE_VAL class of macros using purposeful
  // constant arithmetic overflow, which it then warns on when encountered.
  const float huge_valf = std::numeric_limits<float>::infinity();
#else
  const float huge_valf = HUGE_VALF;
#endif

} // namespace llvm

uint64_t llvm::mulDivNearest(uint64_t X, uint64_t Y, uint64_t Z) {
  assert(Z && "Division by zero");
  bool Overflowed = false;
  uint64_t Product = SaturatingMultiply(X, Y, &Overflowed);
  if (!Overflowed)
    return divideNearest(Product, Z);
  // Adding Z / 2 before the division rounds half up, like divideNearest.
  APInt WideProduct = APInt(128, X) * APInt(128, Y);
  APInt Divisor(128, Z);
  return (WideProduct + Divisor.lshr(1)).udiv(Divisor).getLimitedValue();
}
