//===-- MathFunctions.cpp - Correctly rounded math --------------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// LLVM libc's math, built as its full build does (its own macros and
// floating-point environment, no C library headers), with errno kept here;
// CORE-MATH's erf compiled as C++, its fused multiply-adds through libc's
// (software where the processor has none, as Zap's builds target).
//
//===----------------------------------------------------------------------===//

#include "llvm/Support/MathFunctions.h"

#define LIBC_NAMESPACE __llvm_libc
#define LIBC_FULL_BUILD
#define LIBC_ERRNO_MODE LIBC_ERRNO_MODE_EXTERNAL
#include "src/__support/FPUtil/FEnvImpl.h"
#include "src/__support/FPUtil/FMA.h"
#include "src/__support/FPUtil/NearestIntegerOperations.h"
#include "src/__support/math/acos.h"
#include "src/__support/math/asin.h"
#include "src/__support/math/atan.h"
#include "src/__support/math/atan2.h"
#include "src/__support/math/cos.h"
#include "src/__support/math/cosh.h"
#include "src/__support/math/exp.h"
#include "src/__support/math/exp2.h"
#include "src/__support/math/ldexp.h"
#include "src/__support/math/log.h"
#include "src/__support/math/log10.h"
#include "src/__support/math/log1p.h"
#include "src/__support/math/log2.h"
#include "src/__support/math/log2f.h"
#include "src/__support/math/logb.h"
#include "src/__support/math/pow.h"
#include "src/__support/math/sin.h"
#include "src/__support/math/sinh.h"
#include "src/__support/math/sqrt.h"
#include "src/__support/math/tan.h"
#include "src/__support/math/tanh.h"
#include <stdint.h>

/// The errno of libc's functions.
static thread_local int MathErrno;

extern "C" int *__llvm_libc::__llvm_libc_errno() noexcept {
  return &MathErrno;
}

namespace coremath {
static double fusedMultiplyAdd(double X, double Y, double Z) {
  return __llvm_libc::fputil::fma<double>(X, Y, Z);
}
#define __builtin_fma fusedMultiplyAdd
#include "erf.c"
#undef __builtin_fma
} // namespace coremath

namespace libc = __llvm_libc::math;

double llvm::math::acos(double X) { return libc::acos(X); }
double llvm::math::asin(double X) { return libc::asin(X); }
double llvm::math::atan(double X) { return libc::atan(X); }
double llvm::math::atan2(double Y, double X) { return libc::atan2(Y, X); }
double llvm::math::cos(double X) { return libc::cos(X); }
double llvm::math::cosh(double X) { return libc::cosh(X); }
double llvm::math::erf(double X) { return coremath::cr_erf(X); }
double llvm::math::exp(double X) { return libc::exp(X); }
double llvm::math::exp2(double X) { return libc::exp2(X); }
double llvm::math::ldexp(double X, int Exp) { return libc::ldexp(X, Exp); }
double llvm::math::log(double X) { return libc::log(X); }
double llvm::math::log10(double X) { return libc::log10(X); }
double llvm::math::log1p(double X) { return libc::log1p(X); }
double llvm::math::log2(double X) { return libc::log2(X); }
float llvm::math::log2(float X) { return libc::log2f(X); }
double llvm::math::logb(double X) { return libc::logb(X); }
double llvm::math::pow(double X, double Y) { return libc::pow(X, Y); }
double llvm::math::sin(double X) { return libc::sin(X); }
double llvm::math::sinh(double X) { return libc::sinh(X); }
double llvm::math::sqrt(double X) { return libc::sqrt(X); }
double llvm::math::tan(double X) { return libc::tan(X); }
double llvm::math::tanh(double X) { return libc::tanh(X); }

void llvm::math::clearErrors() {
  __llvm_libc::fputil::clear_except(FE_ALL_EXCEPT);
  MathErrno = 0;
}

bool llvm::math::hadErrors() {
  // Not libc's FE_DENORM (x86's denormal operand flag), which C's
  // FE_ALL_EXCEPT leaves out.
  return MathErrno == EDOM || MathErrno == ERANGE ||
         __llvm_libc::fputil::test_except(FE_DIVBYZERO | FE_INVALID |
                                          FE_OVERFLOW | FE_UNDERFLOW);
}

#ifndef _WIN32
// The C library's rounding functions and logl, which Zap's code calls on
// Linux, where x86-64's baseline has no rounding instruction and no math
// library is linked: exact, as the C library's.
extern "C" double floor(double X) { return __llvm_libc::fputil::floor(X); }
extern "C" double ceil(double X) { return __llvm_libc::fputil::ceil(X); }
extern "C" double round(double X) { return __llvm_libc::fputil::round(X); }
extern "C" double trunc(double X) { return __llvm_libc::fputil::trunc(X); }
extern "C" double rint(double X) {
  return __llvm_libc::fputil::round_using_current_rounding_mode(X);
}

/// The x87's ln 2 * log2 X, within an ulp of glibc's logl: its one caller,
/// libstdc++'s generate_canonical, counts the bits of a random engine's
/// range with it.
extern "C" long double logl(long double X) {
  long double Result;
  __asm__("fldln2\n\tfxch\n\tfyl2x" : "=t"(Result) : "0"(X));
  return Result;
}
#endif
