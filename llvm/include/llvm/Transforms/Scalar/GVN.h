//===- GVN.h - Eliminate redundant values and loads -------------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
/// \file
/// This file provides the interface for LLVM's Global Value Numbering pass
/// which eliminates fully redundant instructions. It also does somewhat Ad-Hoc
/// PRE and dead load elimination.
///
//===----------------------------------------------------------------------===//

#ifndef LLVM_TRANSFORMS_SCALAR_GVN_H
#define LLVM_TRANSFORMS_SCALAR_GVN_H

#include "llvm/IR/PassManager.h"
#include <memory>

namespace llvm {

class FunctionPass;
class GVNPassImpl;

class GVNPass : public OptionalPassInfoMixin<GVNPass> {
  std::unique_ptr<GVNPassImpl> Impl;

public:
  LLVM_ABI GVNPass();
  LLVM_ABI ~GVNPass();

  LLVM_ABI GVNPass(GVNPass &&) noexcept;
  LLVM_ABI GVNPass &operator=(GVNPass &&) noexcept;

  GVNPass(const GVNPass &) = delete;
  GVNPass &operator=(const GVNPass &) = delete;

  /// Run the pass over the function.
  LLVM_ABI PreservedAnalyses run(Function &F, FunctionAnalysisManager &AM);

  LLVM_ABI void
  printPipeline(raw_ostream &OS,
                function_ref<StringRef(StringRef)> MapClassName2PassName);
};


} // end namespace llvm

#endif // LLVM_TRANSFORMS_SCALAR_GVN_H
