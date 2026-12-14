//===-- llvm/Support/MathFunctions.h - Correctly rounded math --*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// The C library's math functions that LLVM evaluates while it compiles
// (constant folding, library call simplification), correctly rounded, so that
// the results are the same on every host and need no C library: LLVM libc's
// implementations (libc/src/__support/math) and CORE-MATH's erf
// (third-party/core-math). Like the C library's, they set the floating-point
// exception flags, and record domain, pole and range errors (errno's EDOM and
// ERANGE) for hadErrors.
//
//===----------------------------------------------------------------------===//

#ifndef LLVM_SUPPORT_MATHFUNCTIONS_H
#define LLVM_SUPPORT_MATHFUNCTIONS_H

#include "llvm/Support/Compiler.h"

namespace llvm {
namespace math {

LLVM_ABI double acos(double X);
LLVM_ABI double asin(double X);
LLVM_ABI double atan(double X);
LLVM_ABI double atan2(double Y, double X);
LLVM_ABI double cos(double X);
LLVM_ABI double cosh(double X);
LLVM_ABI double erf(double X);
LLVM_ABI double exp(double X);
LLVM_ABI double exp2(double X);
LLVM_ABI double ldexp(double X, int Exp);
LLVM_ABI double log(double X);
LLVM_ABI double log10(double X);
LLVM_ABI double log1p(double X);
LLVM_ABI double log2(double X);
LLVM_ABI float log2(float X);
LLVM_ABI double logb(double X);
LLVM_ABI double pow(double X, double Y);
LLVM_ABI double sin(double X);
LLVM_ABI double sinh(double X);
LLVM_ABI double sqrt(double X);
LLVM_ABI double tan(double X);
LLVM_ABI double tanh(double X);

/// Clears the floating-point exception flags and the error the functions
/// above recorded.
LLVM_ABI void clearErrors();

/// Whether a function above, since clearErrors, had a domain, pole or range
/// error or raised a floating-point exception other than inexact.
LLVM_ABI bool hadErrors();

} // namespace math
} // namespace llvm

#endif // LLVM_SUPPORT_MATHFUNCTIONS_H
