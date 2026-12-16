//===- llvm/PassSupport.h - Pass Support code -------------------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// This file defines stuff that is used to define and "use" Passes.  This file
// is automatically #included by Pass.h, so:
//
//           NO .CPP FILES SHOULD INCLUDE THIS FILE DIRECTLY
//
// Instead, #include Pass.h.
//
// This file defines the macro that defines a pass's identity.
//
//===----------------------------------------------------------------------===//

#if !defined(LLVM_PASS_H) || defined(LLVM_PASSSUPPORT_H)
#error "Do not include <PassSupport.h>; include <Pass.h> instead"
#endif

#ifndef LLVM_PASSSUPPORT_H
#define LLVM_PASSSUPPORT_H

#include "llvm/PassInfo.h"
#include "llvm/Support/Compiler.h"
#include "llvm/Support/ErrorHandling.h"

namespace llvm {

class Pass;

/// Defines passName::ID, the pass's constant identity: its name, how the pass
/// manager creates it when another pass requires it, and whether it is a
/// CFG-only pass and an analysis.
#define PASS_INFO(passName, name, cfg, analysis)                               \
  LLVM_REQUIRE_CONSTANT_INITIALIZATION const ::llvm::PassInfo passName::ID(    \
      name, ::llvm::callDefaultCtor<passName>, cfg, analysis);

template <class PassName> Pass *callDefaultCtor() {
  if constexpr (__is_constructible(PassName))
    return new PassName();
  else
    report_fatal_error("pass without a default constructor");
}

} // end namespace llvm

#endif // LLVM_PASSSUPPORT_H
