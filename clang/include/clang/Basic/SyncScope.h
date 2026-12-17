//===--- SyncScope.h - Atomic synchronization scopes ------------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
///
/// \file
/// Provides definitions for the atomic synchronization scopes.
///
//===----------------------------------------------------------------------===//

#ifndef LLVM_CLANG_BASIC_SYNCSCOPE_H
#define LLVM_CLANG_BASIC_SYNCSCOPE_H

#include "clang/Basic/LangOptions.h"
#include "llvm/ADT/ArrayRef.h"
#include "llvm/ADT/StringRef.h"
#include "llvm/TargetParser/AtomicScope.h"

namespace clang {

/// Defines sync scope values used internally by clang.
///
/// The enum values start from 0 and are contiguous. They are mainly used for
/// enumerating all supported sync scope values and mapping them to LLVM
/// sync scopes. Their numerical values may be different from the corresponding
/// sync scope enums used in source languages.
///
/// In atomic builtin and expressions, language-specific sync scope enums are
/// used. The language-specific sync scope values are represented by class
/// AtomicScopeGenericModel.
///
/// To add a new enum value:
///   Add the enum value to enum class SyncScope.
///   Update enum value Last if necessary.
///   Update getAsString.
///
enum class SyncScope {
  SystemScope,
  DeviceScope,
  WorkgroupScope,
  ClusterScope,
  WavefrontScope,
  SingleScope,
  Last = SingleScope
};

inline llvm::StringRef getAsString(SyncScope S) {
  switch (S) {
  case SyncScope::SystemScope:
    return "system_scope";
  case SyncScope::DeviceScope:
    return "device_scope";
  case SyncScope::WorkgroupScope:
    return "workgroup_scope";
  case SyncScope::ClusterScope:
    return "cluster_scope";
  case SyncScope::WavefrontScope:
    return "wavefront_scope";
  case SyncScope::SingleScope:
    return "single_scope";
  }
  llvm_unreachable("Invalid sync scope");
}

/// The sync scope values of the __scoped_atomic builtins.
class AtomicScopeGenericModel {
public:
  /// The enum values match predefined built-in macros __MEMORY_SCOPE_*.
  /// These are ABI-sensitive (they may be present in pch files or bitcode) so
  /// existing values must be preserved.
  enum ID {
    System = static_cast<unsigned>(llvm::AtomicScope::System),
    Device = static_cast<unsigned>(llvm::AtomicScope::Device),
    Workgroup = static_cast<unsigned>(llvm::AtomicScope::Workgroup),
    Wavefront = static_cast<unsigned>(llvm::AtomicScope::Wavefront),
    Single = static_cast<unsigned>(llvm::AtomicScope::Single),
    Cluster = static_cast<unsigned>(llvm::AtomicScope::Cluster),
    Count,
    Last = Count - 1
  };

  /// Maps language specific sync scope values to internal
  /// SyncScope enum.
  static SyncScope map(unsigned S) {
    switch (static_cast<ID>(S)) {
    case Device:
      return SyncScope::DeviceScope;
    case System:
      return SyncScope::SystemScope;
    case Workgroup:
      return SyncScope::WorkgroupScope;
    case Cluster:
      return SyncScope::ClusterScope;
    case Wavefront:
      return SyncScope::WavefrontScope;
    case Single:
      return SyncScope::SingleScope;
    case Count:
      break;
    }
    llvm_unreachable("Invalid language sync scope value");
  }

  /// Check if the compile-time constant sync scope value
  /// is valid.
  static bool isValid(unsigned S) {
    return S <= static_cast<unsigned>(Last);
  }

  /// Get all possible sync scope values that might be
  /// encountered at runtime.
  static ArrayRef<unsigned> getRuntimeValues() {
    static const unsigned Scopes[] = {
        static_cast<unsigned>(System),    static_cast<unsigned>(Device),
        static_cast<unsigned>(Workgroup), static_cast<unsigned>(Cluster),
        static_cast<unsigned>(Wavefront), static_cast<unsigned>(Single)};
    static_assert(sizeof(Scopes) / sizeof(Scopes[0]) == Count,
                  "Does not include all sync scopes");
    return llvm::ArrayRef(Scopes);
  }

  /// If atomic builtin function is called with invalid
  /// sync scope value at runtime, it will fall back to a valid
  /// sync scope value returned by this function.
  static unsigned getFallBackValue() { return static_cast<unsigned>(System); }
};
} // namespace clang

#endif
