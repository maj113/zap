//===--- GeneratePCH.cpp - Sema Consumer for PCH Generation -----*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
//  This file defines the PCHGenerator, which as a SemaConsumer that generates
//  a PCH file.
//
//===----------------------------------------------------------------------===//

#include "clang/AST/ASTContext.h"
#include "clang/Basic/DiagnosticFrontend.h"
#include "clang/Lex/HeaderSearch.h"
#include "clang/Lex/HeaderSearchOptions.h"
#include "clang/Lex/Preprocessor.h"
#include "clang/Sema/SemaConsumer.h"
#include "clang/Serialization/ASTWriter.h"
#include "llvm/Bitstream/BitstreamWriter.h"
#include "llvm/Support/raw_ostream.h"

using namespace clang;

PCHGenerator::PCHGenerator(
    Preprocessor &PP, StringRef OutputFile,
    StringRef isysroot, std::unique_ptr<raw_pwrite_stream> OS,
    const CodeGenOptions &CodeGenOpts, bool AllowASTWithErrors,
    bool IncludeTimestamps)
    : PP(PP), Subject(&PP), OutputFile(OutputFile), isysroot(isysroot.str()),
      OS(std::move(OS)), Stream(Buffer),
      Writer(Stream, Buffer, CodeGenOpts, IncludeTimestamps),
      AllowASTWithErrors(AllowASTWithErrors) {}

PCHGenerator::~PCHGenerator() {
}

void PCHGenerator::InitializeSema(Sema &S) { Subject = &S; }

void PCHGenerator::HandleTranslationUnit(ASTContext &Ctx) {
  // Don't create a PCH if an included file could not be entered.
  if (PP.hadFatalFailure())
    return;

  bool hasErrors = PP.getDiagnostics().hasErrorOccurred();
  if (hasErrors && !AllowASTWithErrors)
    return;

  // Errors that do not prevent the PCH from being written should not cause the
  // overall compilation to fail either.
  if (AllowASTWithErrors)
    PP.getDiagnostics().getClient()->clear();

  Writer.WriteAST(Subject, OutputFile, isysroot);

  // Make sure it hits disk now.
  *OS << Buffer;
  OS->flush();
  // Free the space of the temporary buffer.
  llvm::SmallVector<char, 0> Empty;
  Buffer = std::move(Empty);
}

ASTMutationListener *PCHGenerator::GetASTMutationListener() {
  return &Writer;
}

void PCHGenerator::anchor() {}
