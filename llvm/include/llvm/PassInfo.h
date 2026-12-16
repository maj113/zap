//===- llvm/PassInfo.h - Pass Info class ------------------------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// This file defines the PassInfo class.
//
//===----------------------------------------------------------------------===//

#ifndef LLVM_PASSINFO_H
#define LLVM_PASSINFO_H

#include "llvm/ADT/StringRef.h"
#include <cassert>

namespace llvm {

class Pass;

//===---------------------------------------------------------------------------
/// PassInfo class - The identity of a pass: each pass class has one constant
/// PassInfo, its static ID member, defined with the PASS_INFO macro. Its
/// address is the pass's AnalysisID.
///
class PassInfo {
public:
  using NormalCtor_t = Pass *(*)();

private:
  StringRef PassName;      // Nice name for Pass
  NormalCtor_t NormalCtor; // Creates the pass; null if it never is.
  bool IsCFGOnlyPass;      // Pass only looks at the CFG.
  bool IsAnalysis;         // True if an analysis pass.

public:
  constexpr PassInfo(StringRef name, NormalCtor_t normal, bool isCFGOnly,
                     bool is_analysis)
      : PassName(name), NormalCtor(normal), IsCFGOnlyPass(isCFGOnly),
        IsAnalysis(is_analysis) {}

  PassInfo(const PassInfo &) = delete;
  PassInfo &operator=(const PassInfo &) = delete;

  /// getPassName - Return the friendly name for the pass, never returns null
  StringRef getPassName() const { return PassName; }

  bool isAnalysis() const { return IsAnalysis; }

  /// isCFGOnlyPass - return true if this pass only looks at the CFG for the
  /// function.
  bool isCFGOnlyPass() const { return IsCFGOnlyPass; }

  /// createPass() - Use this method to create an instance of this pass.
  Pass *createPass() const {
    assert(NormalCtor && "Cannot call createPass on PassInfo without ctor!");
    return NormalCtor();
  }
};

} // end namespace llvm

#endif // LLVM_PASSINFO_H
