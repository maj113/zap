//===- clang/Lex/DependencyDirectivesScanner.h ---------------------*- C++ -*-//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
///
/// \file
/// Scans the start of a source buffer for C++20 module directives.
///
//===----------------------------------------------------------------------===//

#ifndef LLVM_CLANG_LEX_DEPENDENCYDIRECTIVESSCANNER_H
#define LLVM_CLANG_LEX_DEPENDENCYDIRECTIVESSCANNER_H

#include "clang/Basic/LLVM.h"
#include "llvm/ADT/StringRef.h"

namespace clang {

namespace tok {
enum TokenKind : unsigned short;
}

namespace dependency_directives_scan {

/// Token lexed as part of dependency directive scanning.
struct Token {
  /// Offset into the original source input.
  unsigned Offset;
  unsigned Length;
  tok::TokenKind Kind;
  unsigned short Flags;

  Token(unsigned Offset, unsigned Length, tok::TokenKind Kind,
        unsigned short Flags)
      : Offset(Offset), Length(Length), Kind(Kind), Flags(Flags) {}

  unsigned getEnd() const { return Offset + Length; }

  bool is(tok::TokenKind K) const { return Kind == K; }
  bool isNot(tok::TokenKind K) const { return Kind != K; }
  template <typename... Ts> bool isOneOf(Ts... Ks) const {
    static_assert(sizeof...(Ts) > 0,
                  "requires at least one tok::TokenKind specified");
    return (is(Ks) || ...);
  }
};

/// The C++20 module directives the scanner recognises.
enum DirectiveKind : uint8_t {
  cxx_module_decl,
  cxx_import_decl,
  cxx_export_module_decl,
  cxx_export_import_decl,
};

} // end namespace dependency_directives_scan

/// Describes how a source input starts a C++20 module unit.
enum class ModuleUnitKind {
  NotModuleUnit,
  HasGlobalModuleFragment,
  NamedModuleWithoutGlobalModuleFragment,
};

/// Scan an input source buffer to determine whether it starts a C++20 module
/// unit, and whether that module unit has a global module fragment.
///
/// \param Source The input source buffer.
///
/// \returns the kind of C++20 module unit found in the input.
ModuleUnitKind scanInputForCXX20ModuleUnit(StringRef Source);

/// Scan an input source buffer, and check whether the input source is a
/// preprocessed output.
///
/// \param Source The input source buffer.
///
/// \returns true if any '__preprocessed_module' or '__preprocessed_import'
/// directive was found.
bool isPreprocessedModuleFile(StringRef Source);

} // end namespace clang

#endif // LLVM_CLANG_LEX_DEPENDENCYDIRECTIVESSCANNER_H
