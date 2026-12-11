//===- Standard pass instrumentations handling ----------------*- C++ -*--===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
/// \file
///
/// This file defines the optnone instrumentation: optional passes do not run
/// on functions (or loops of functions) marked optnone.
///
//===----------------------------------------------------------------------===//

#include "llvm/Passes/StandardInstrumentations.h"
#include "llvm/Analysis/LoopInfo.h"
#include "llvm/IR/Function.h"
#include "llvm/IR/PassInstrumentation.h"

using namespace llvm;

static bool shouldRunOnIR(StringRef, IRUnitRef IR) {
  if (const auto *F = dyn_cast<Function>(IR))
    return !F->hasOptNone();
  if (const auto *L = dyn_cast<Loop>(IR))
    return !L->getHeader()->getParent()->hasOptNone();
  return true;
}

void StandardInstrumentations::registerCallbacks(
    PassInstrumentationCallbacks &PIC) {
  PIC.registerShouldRunOptionalPassCallback(shouldRunOnIR);
}
