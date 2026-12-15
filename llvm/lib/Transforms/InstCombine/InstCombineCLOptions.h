//===----------------------------------------------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// InstCombine's tuning limits, named after the options they replace.
//
//===----------------------------------------------------------------------===//

#ifndef LLVM_LIB_TRANSFORMS_INSTCOMBINE_INSTCOMBINECLOPTIONS_H
#define LLVM_LIB_TRANSFORMS_INSTCOMBINE_INSTCOMBINECLOPTIONS_H

namespace llvm {
struct InstCombineCLOptions {
  static constexpr unsigned max_allocsite_removable_users = 2048;
  static constexpr unsigned max_copied_from_constant_users = 300;
  static constexpr unsigned max_num_phis = 512;
  static constexpr unsigned max_sink_users = 32;
  static constexpr unsigned max_type_eval_depth = 128;
  static constexpr unsigned maxarray_size = 1024;
  static constexpr unsigned negator_max_depth = ~0U;
  static constexpr unsigned simplify_vector_elts_depth = 10;
};
} // namespace llvm

#endif // LLVM_LIB_TRANSFORMS_INSTCOMBINE_INSTCOMBINECLOPTIONS_H
