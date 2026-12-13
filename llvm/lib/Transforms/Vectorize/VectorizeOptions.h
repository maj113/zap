//===----------------------------------------------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef LLVM_LIB_TRANSFORMS_VECTORIZE_VECTORIZEOPTIONS_H
#define LLVM_LIB_TRANSFORMS_VECTORIZE_VECTORIZEOPTIONS_H

#include "llvm/IR/Function.h"
#include "llvm/IR/LLVMContext.h"
#include "llvm/Transforms/Vectorize/LoopVectorizationLegality.h"
#include <optional>

namespace llvm {
enum class LoopIdiomVectorizeStyle;
enum class TailFoldingStyle;
} // namespace llvm

#define OPTIONS_STRUCT_DECL
#include "VectorizeOptions.inc"

namespace llvm {

class Loop;

inline const VectorizeOptions &getVectorizeOptions(const LLVMContext &C) {
  return C.getLibraryOptions().get<VectorizeOptions>();
}

inline const VectorizeOptions &getVectorizeOptions(const Function &F) {
  return getVectorizeOptions(F.getContext());
}

const VectorizeOptions &getVectorizeOptions(const Loop &L);

} // namespace llvm

#endif // LLVM_LIB_TRANSFORMS_VECTORIZE_VECTORIZEOPTIONS_H
