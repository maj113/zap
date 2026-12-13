//===- DiagnosticHandler.h - DiagnosticHandler class for LLVM -------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
//
//===----------------------------------------------------------------------===//
#include "llvm/IR/DiagnosticHandler.h"
#include "llvm/Support/CommandLine.h"
#include "llvm/Support/Regex.h"
#include <memory>

using namespace llvm;

// No pass names a remark: the -pass-remarks* options are gone.
bool DiagnosticHandler::isAnalysisRemarkEnabled(StringRef PassName) const {
  return false;
}
bool DiagnosticHandler::isMissedOptRemarkEnabled(StringRef PassName) const {
  return false;
}
bool DiagnosticHandler::isPassedOptRemarkEnabled(StringRef PassName) const {
  return false;
}

bool DiagnosticHandler::isAnyRemarkEnabled() const { return false; }
