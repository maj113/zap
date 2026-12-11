//===- StandardInstrumentations.h ------------------------------*- C++ -*--===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
/// \file
///
/// This header defines the pass instrumentation the default pipelines need:
/// skipping optional passes on functions marked optnone.
///
//===----------------------------------------------------------------------===//

#ifndef LLVM_PASSES_STANDARDINSTRUMENTATIONS_H
#define LLVM_PASSES_STANDARDINSTRUMENTATIONS_H

#include "llvm/Support/Compiler.h"

namespace llvm {

class PassInstrumentationCallbacks;

/// Skips optional passes on IR units of functions marked optnone. This
/// implements the semantics of the optnone attribute in the new pass manager.
class StandardInstrumentations {
public:
  LLVM_ABI void registerCallbacks(PassInstrumentationCallbacks &PIC);
};

} // namespace llvm

#endif
