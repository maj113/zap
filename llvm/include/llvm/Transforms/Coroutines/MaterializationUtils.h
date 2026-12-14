//===- MaterializationUtils.h - Utilities for doing materialization -------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "llvm/Support/Compiler.h"
#include "llvm/Transforms/Coroutines/SuspendCrossingInfo.h"

#ifndef LLVM_TRANSFORMS_COROUTINES_MATERIALIZATIONUTILS_H
#define LLVM_TRANSFORMS_COROUTINES_MATERIALIZATIONUTILS_H

namespace llvm::coro {

// Performs rematerialization of trivially rematerializable instructions,
// invoked from buildCoroutineFrame.
LLVM_ABI void doRematerializations(Function &F, SuspendCrossingInfo &Checker);

} // namespace llvm::coro

#endif // LLVM_TRANSFORMS_COROUTINES_MATERIALIZATIONUTILS_H
