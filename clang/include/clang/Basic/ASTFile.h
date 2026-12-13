//===- ASTFile.h - Identify a loaded AST file -------------------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
/// \file
/// Defines the key and name of a loaded AST (PCH) file.
//
//===----------------------------------------------------------------------===//

#ifndef LLVM_CLANG_BASIC_ASTFILE_H
#define LLVM_CLANG_BASIC_ASTFILE_H

#include "clang/Basic/LLVM.h"
#include "llvm/ADT/DenseMapInfo.h"
#include "llvm/ADT/StringRef.h"
#include <string>
#include <utility>

namespace clang {

/// Deduplication key for a loaded AST file in \c ModuleManager.
///
/// For a file on disk, this is its \c FileEntry, which uses \c FileManager's
/// inode-based canonicalization of the user-provided path. For an in-memory
/// file, this is the \c MemoryBuffer in InMemoryModuleCache.
class ModuleFileKey {
  /// The entity used for deduplication.
  const void *Ptr;

  friend llvm::DenseMapInfo<ModuleFileKey>;

public:
  ModuleFileKey(const void *ModuleFile) : Ptr(ModuleFile) {}

  bool operator==(const ModuleFileKey &Other) const {
    return Ptr == Other.Ptr;
  }

  bool operator!=(const ModuleFileKey &Other) const {
    return !operator==(Other);
  }
};

/// Identifies an AST file to be loaded: its file system path, or its name
/// in the in-memory module cache.
class ModuleFileName {
  enum Kind : unsigned {
    InMemory = 0,
    Explicit = 1,
  };

  std::string Path;
  /// The kind of the module file (\c Kind).
  Kind FileKind;

public:
  /// Creates an empty module file name.
  ModuleFileName() = default;

  /// Creates a file name from the raw kind value.
  static ModuleFileName makeFromRaw(StringRef Name, unsigned RawKind) {
    ModuleFileName File;
    File.Path = Name;
    File.FileKind = static_cast<Kind>(RawKind);
    return File;
  }

  /// Creates a file name for an in-memory module.
  static ModuleFileName makeInMemory(StringRef Name) {
    ModuleFileName File;
    File.Path = Name;
    File.FileKind = InMemory;
    return File;
  }

  /// Creates a file name for an explicit module.
  static ModuleFileName makeExplicit(std::string Name) {
    ModuleFileName File;
    File.Path = std::move(Name);
    File.FileKind = Explicit;
    return File;
  }

  /// Creates a file name for an explicit module.
  static ModuleFileName makeExplicit(StringRef Name) {
    return makeExplicit(Name.str());
  }

  /// Returns \c true iff this is an in-memory module file, \c false otherwise.
  bool isInMemory() const { return FileKind == InMemory; }

  /// Returns the raw value representing the kind of the module file.
  unsigned getRawKind() const { return FileKind; }

  /// Returns the plain module file name.
  StringRef str() const { return Path; }

  /// Converts to StringRef representing the plain module file name.
  operator StringRef() const { return Path; }

  /// Checks whether the module file name is empty.
  bool empty() const { return Path.empty(); }
};

} // namespace clang

template <> struct llvm::DenseMapInfo<clang::ModuleFileKey> {
  static unsigned getHashValue(const clang::ModuleFileKey &Val) {
    return DenseMapInfo<const void *>::getHashValue(Val.Ptr);
  }

  static bool isEqual(const clang::ModuleFileKey &LHS,
                      const clang::ModuleFileKey &RHS) {
    return LHS == RHS;
  }
};

#endif // LLVM_CLANG_BASIC_ASTFILE_H
