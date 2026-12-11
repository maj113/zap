//===---- llvm/IRReader/IRReader.h - Reader for IR files ------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// This file defines functions for reading IR files. Zap reads bitcode only;
// textual IR input is rejected.
//
//===----------------------------------------------------------------------===//

#ifndef LLVM_IRREADER_IRREADER_H
#define LLVM_IRREADER_IRREADER_H

#include "llvm/ADT/StringRef.h"
#include "llvm/Bitcode/BitcodeReader.h"
#include "llvm/Support/Compiler.h"
#include <memory>

namespace llvm {

class MemoryBuffer;
class MemoryBufferRef;
class Module;
class SMDiagnostic;
class LLVMContext;

/// Read the bitcode in \p Buffer lazily: function bodies are materialized on
/// demand.
LLVM_ABI std::unique_ptr<Module>
getLazyIRModule(std::unique_ptr<MemoryBuffer> Buffer, SMDiagnostic &Err,
                LLVMContext &Context, bool ShouldLazyLoadMetadata = false);

/// Like getLazyIRModule, reading the bitcode from \p Filename.
LLVM_ABI std::unique_ptr<Module>
getLazyIRFileModule(StringRef Filename, SMDiagnostic &Err, LLVMContext &Context,
                    bool ShouldLazyLoadMetadata = false);

/// Read the bitcode in \p Buffer.
LLVM_ABI std::unique_ptr<Module> parseIR(MemoryBufferRef Buffer,
                                         SMDiagnostic &Err,
                                         LLVMContext &Context,
                                         ParserCallbacks Callbacks = {});

/// Like parseIR, reading the bitcode from \p Filename.
LLVM_ABI std::unique_ptr<Module> parseIRFile(StringRef Filename,
                                             SMDiagnostic &Err,
                                             LLVMContext &Context,
                                             ParserCallbacks Callbacks = {});
} // namespace llvm

#endif
