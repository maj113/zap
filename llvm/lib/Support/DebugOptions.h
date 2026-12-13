//===-- DebugOptions.h - Global Command line opt for libSupport  *- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// This file declares the libSupport internals behind its command-line options.
//
//===----------------------------------------------------------------------===//

#ifndef LLVM_SUPPORT_DEBUGOPTIONS_H
#define LLVM_SUPPORT_DEBUGOPTIONS_H

#include "llvm/ADT/StringRef.h"

namespace llvm {

// These are invoked internally before parsing command line options.
// This enables lazy-initialization of all the globals in libSupport, instead
// of eagerly loading everything on program startup.
void initSignalsOptions();

/// -debug-only=<type[:level],...>: enable the debug output of the
/// comma-separated debug types, as if -debug were given for just them.
void addDebugOnlyTypes(StringRef Types);

} // namespace llvm

#endif // LLVM_SUPPORT_DEBUGOPTIONS_H
