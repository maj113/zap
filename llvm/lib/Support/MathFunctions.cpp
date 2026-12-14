//===-- MathFunctions.cpp - Math functions LLVM evaluates -------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "llvm/Support/MathFunctions.h"
#include <cerrno>
#include <cfenv>
#include <cmath>

double llvm::math::acos(double X) { return std::acos(X); }
double llvm::math::asin(double X) { return std::asin(X); }
double llvm::math::atan(double X) { return std::atan(X); }
double llvm::math::atan2(double Y, double X) { return std::atan2(Y, X); }
double llvm::math::cos(double X) { return std::cos(X); }
double llvm::math::cosh(double X) { return std::cosh(X); }
double llvm::math::erf(double X) { return std::erf(X); }
double llvm::math::exp(double X) { return std::exp(X); }
double llvm::math::exp2(double X) { return std::exp2(X); }
double llvm::math::ldexp(double X, int Exp) { return std::ldexp(X, Exp); }
double llvm::math::log(double X) { return std::log(X); }
double llvm::math::log10(double X) { return std::log10(X); }
double llvm::math::log1p(double X) { return std::log1p(X); }
double llvm::math::log2(double X) { return std::log2(X); }
float llvm::math::log2(float X) { return std::log2(X); }
double llvm::math::logb(double X) { return std::logb(X); }
double llvm::math::pow(double X, double Y) { return std::pow(X, Y); }
double llvm::math::sin(double X) { return std::sin(X); }
double llvm::math::sinh(double X) { return std::sinh(X); }
double llvm::math::sqrt(double X) { return std::sqrt(X); }
double llvm::math::tan(double X) { return std::tan(X); }
double llvm::math::tanh(double X) { return std::tanh(X); }

void llvm::math::clearErrors() {
  std::feclearexcept(FE_ALL_EXCEPT);
  errno = 0;
}

bool llvm::math::hadErrors() {
  return errno == ERANGE || errno == EDOM ||
         std::fetestexcept(FE_ALL_EXCEPT & ~FE_INEXACT);
}
