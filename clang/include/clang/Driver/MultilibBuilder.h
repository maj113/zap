//===- MultilibBuilder.h ----------------------------------------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef LLVM_CLANG_DRIVER_MULTILIBBUILDER_H
#define LLVM_CLANG_DRIVER_MULTILIBBUILDER_H

#include "clang/Driver/Multilib.h"

namespace clang {
namespace driver {

/// Builds a single GCC multilib: set its suffixes and flags, then
/// makeMultilib().
class MultilibBuilder {
  std::string GCCSuffix;
  std::string IncludeSuffix;
  Multilib::flags_list Flags;

public:
  /// Set the GCC installation path suffix ("/dir" or empty).
  MultilibBuilder &gccSuffix(StringRef S) {
    GCCSuffix = S.str();
    return *this;
  }

  /// Set the include directory suffix ("/dir" or empty).
  MultilibBuilder &includeSuffix(StringRef S) {
    IncludeSuffix = S.str();
    return *this;
  }

  /// Add a flag to the flags list
  /// \p Flag must be a flag accepted by the driver.
  /// \p Disallow defines whether the flag is negated and therefore disallowed.
  MultilibBuilder &flag(StringRef Flag, bool Disallow = false);

  Multilib makeMultilib() const {
    return Multilib(GCCSuffix, /*OSSuffix=*/{}, IncludeSuffix, Flags);
  }
};

} // namespace driver
} // namespace clang

#endif // LLVM_CLANG_DRIVER_MULTILIBBUILDER_H
