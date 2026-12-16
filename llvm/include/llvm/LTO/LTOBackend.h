//===-LTOBackend.h - LLVM Link Time Optimizer Backend ---------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// This file implements the "backend" phase of LTO, i.e. it performs
// optimization and code generation on the combined module.
//
//===----------------------------------------------------------------------===//

#ifndef LLVM_LTO_LTOBACKEND_H
#define LLVM_LTO_LTOBACKEND_H

#include "llvm/LTO/LTO.h"
#include "llvm/Support/Compiler.h"

namespace llvm {

class Error;
class Module;
class TargetMachine;

namespace lto {

/// Runs the full LTO backend: optimization followed by code generation of
/// \p M into \p OS.
LLVM_ABI Error backend(const Config &C, raw_pwrite_stream &OS, Module &M,
                       ArrayRef<StringRef> BitcodeLibFuncs);
} // namespace lto
} // namespace llvm

#endif
