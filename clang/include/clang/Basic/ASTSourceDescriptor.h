//===- ASTSourceDescriptor.h -----------------------------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
/// \file
/// Defines the clang::ASTSourceDescriptor class, which abstracts clang modules
/// and precompiled header files
//
//===----------------------------------------------------------------------===//

#ifndef LLVM_CLANG_BASIC_ASTSOURCEDESCRIPTOR_H
#define LLVM_CLANG_BASIC_ASTSOURCEDESCRIPTOR_H

#include "llvm/ADT/StringRef.h"

namespace clang {

/// Abstracts precompiled header files and holds everything needed to generate
/// debug info for an imported PCH.
class ASTSourceDescriptor {
  StringRef PCHModuleName;
  StringRef Path;
  StringRef ASTFile;

public:
  ASTSourceDescriptor() = default;
  ASTSourceDescriptor(StringRef Name, StringRef Path, StringRef ASTFile)
      : PCHModuleName(Name), Path(Path), ASTFile(ASTFile) {}

  StringRef getModuleName() const { return PCHModuleName; }
  StringRef getPath() const { return Path; }
  StringRef getASTFile() const { return ASTFile; }
};

} // namespace clang

#endif // LLVM_CLANG_BASIC_ASTSOURCEDESCRIPTOR_H
