//===----------------------------------------------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef LLVM_LIB_TRANSFORMS_INSTRUMENTATION_INSTRUMENTATIONOPTIONS_H
#define LLVM_LIB_TRANSFORMS_INSTRUMENTATION_INSTRUMENTATIONOPTIONS_H

#include "llvm/Analysis/BlockFrequencyInfo.h"
#include <optional>

#define OPTIONS_STRUCT_DECL
#include "InstrumentationOptions.inc"

namespace llvm {

class Function;
class LLVMContext;
class Module;

const InstrumentationOptions &getInstrumentationOptions(const LLVMContext &C);
const InstrumentationOptions &getInstrumentationOptions(const Module &M);
const InstrumentationOptions &getInstrumentationOptions(const Function &F);

} // namespace llvm

#endif // LLVM_LIB_TRANSFORMS_INSTRUMENTATION_INSTRUMENTATIONOPTIONS_H
