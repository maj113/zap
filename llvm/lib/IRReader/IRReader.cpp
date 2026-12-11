//===---- IRReader.cpp - Reader for IR files ------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "llvm/IRReader/IRReader.h"
#include "llvm/Bitcode/BitcodeReader.h"
#include "llvm/IR/LLVMContext.h"
#include "llvm/IR/Module.h"
#include "llvm/Support/MemoryBuffer.h"
#include "llvm/Support/SourceMgr.h"
#include <system_error>

using namespace llvm;

static bool checkBitcode(MemoryBufferRef Buffer, SMDiagnostic &Err) {
  if (isBitcode((const unsigned char *)Buffer.getBufferStart(),
                (const unsigned char *)Buffer.getBufferEnd()))
    return true;
  Err = SMDiagnostic(Buffer.getBufferIdentifier(), SourceMgr::DK_Error,
                     "expected a bitcode file");
  return false;
}

static void setError(Error E, StringRef Identifier, SMDiagnostic &Err) {
  handleAllErrors(std::move(E), [&](ErrorInfoBase &EIB) {
    Err = SMDiagnostic(Identifier, SourceMgr::DK_Error, EIB.message());
  });
}

std::unique_ptr<Module>
llvm::getLazyIRModule(std::unique_ptr<MemoryBuffer> Buffer, SMDiagnostic &Err,
                      LLVMContext &Context, bool ShouldLazyLoadMetadata) {
  if (!checkBitcode(Buffer->getMemBufferRef(), Err))
    return nullptr;
  std::string Identifier = Buffer->getBufferIdentifier().str();
  Expected<std::unique_ptr<Module>> ModuleOrErr = getOwningLazyBitcodeModule(
      std::move(Buffer), Context, ShouldLazyLoadMetadata);
  if (Error E = ModuleOrErr.takeError()) {
    setError(std::move(E), Identifier, Err);
    return nullptr;
  }
  return std::move(ModuleOrErr.get());
}

std::unique_ptr<Module> llvm::getLazyIRFileModule(StringRef Filename,
                                                  SMDiagnostic &Err,
                                                  LLVMContext &Context,
                                                  bool ShouldLazyLoadMetadata) {
  ErrorOr<std::unique_ptr<MemoryBuffer>> FileOrErr =
      MemoryBuffer::getFileOrSTDIN(Filename);
  if (std::error_code EC = FileOrErr.getError()) {
    Err = SMDiagnostic(Filename, SourceMgr::DK_Error,
                       "Could not open input file: " + EC.message());
    return nullptr;
  }

  return getLazyIRModule(std::move(FileOrErr.get()), Err, Context,
                         ShouldLazyLoadMetadata);
}

std::unique_ptr<Module> llvm::parseIR(MemoryBufferRef Buffer, SMDiagnostic &Err,
                                      LLVMContext &Context,
                                      ParserCallbacks Callbacks) {
  if (!checkBitcode(Buffer, Err))
    return nullptr;
  Expected<std::unique_ptr<Module>> ModuleOrErr =
      parseBitcodeFile(Buffer, Context, Callbacks);
  if (Error E = ModuleOrErr.takeError()) {
    setError(std::move(E), Buffer.getBufferIdentifier(), Err);
    return nullptr;
  }
  return std::move(ModuleOrErr.get());
}

std::unique_ptr<Module> llvm::parseIRFile(StringRef Filename, SMDiagnostic &Err,
                                          LLVMContext &Context,
                                          ParserCallbacks Callbacks) {
  ErrorOr<std::unique_ptr<MemoryBuffer>> FileOrErr =
      MemoryBuffer::getFileOrSTDIN(Filename);
  if (std::error_code EC = FileOrErr.getError()) {
    Err = SMDiagnostic(Filename, SourceMgr::DK_Error,
                       "Could not open input file: " + EC.message());
    return nullptr;
  }

  return parseIR(FileOrErr.get()->getMemBufferRef(), Err, Context, Callbacks);
}
