//===----------------------------------------------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// The pass pipelines' tuning limits, named after the options they replace.
//
//===----------------------------------------------------------------------===//

#ifndef LLVM_LIB_PASSES_PASSESOPTIONS_H
#define LLVM_LIB_PASSES_PASSESOPTIONS_H

namespace llvm {
struct PassesOptions {
  static constexpr int preinline_threshold = 75;
};
} // namespace llvm

#endif // LLVM_LIB_PASSES_PASSESOPTIONS_H
