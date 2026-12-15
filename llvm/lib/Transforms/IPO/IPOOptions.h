//===----------------------------------------------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// The IPO passes' tuning limits, named after the options they replace.
//
//===----------------------------------------------------------------------===//

#ifndef LLVM_LIB_TRANSFORMS_IPO_IPOOPTIONS_H
#define LLVM_LIB_TRANSFORMS_IPO_IPOOPTIONS_H

namespace llvm {
struct IPOOptions {
  static constexpr unsigned cvp_max_functions_per_value = 4;
  static constexpr unsigned max_ifunc_versions = 5;
  static constexpr unsigned wholeprogramdevirt_branch_funnel_threshold = 10;
};
} // namespace llvm

#endif // LLVM_LIB_TRANSFORMS_IPO_IPOOPTIONS_H
