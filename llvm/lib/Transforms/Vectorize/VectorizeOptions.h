//===----------------------------------------------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// The vectorizers' tuning limits, named after the options they replace.
//
//===----------------------------------------------------------------------===//

#ifndef LLVM_LIB_TRANSFORMS_VECTORIZE_VECTORIZEOPTIONS_H
#define LLVM_LIB_TRANSFORMS_VECTORIZE_VECTORIZEOPTIONS_H

namespace llvm {
struct VectorizeOptions {
  static constexpr float scalable_epilogue_vf_cost_scale_factor = 2.0f;
  static constexpr unsigned low_trip_count_loop_body_size_limit = 20;
  static constexpr unsigned max_nested_scalar_reduction_interleave = 2;
  static constexpr unsigned pragma_vectorize_scev_check_threshold = 128;
  static constexpr unsigned small_loop_cost = 20;
  static constexpr unsigned vectorize_num_stores_pred = 1;
  static constexpr unsigned vectorize_scev_check_threshold = 16;
  static constexpr unsigned vectorizer_min_trip_count = 16;
  static constexpr unsigned slp_cost_loop_trip_count = 2;
  static constexpr int slp_max_look_ahead_depth = 2;
  static constexpr int slp_max_root_look_ahead_depth = 2;
  static constexpr unsigned slp_max_runtime_alias_checks = 8;
  static constexpr unsigned slp_max_stride = 8;
  static constexpr unsigned slp_min_strided_stores = 2;
  static constexpr unsigned slp_min_tree_size = 3;
  static constexpr unsigned slp_phi_list_budget = 1024;
  static constexpr unsigned slp_phi_vectorization_budget = 1024;
  static constexpr unsigned slp_reassociate_reorder_limit = 32;
  static constexpr unsigned slp_recursion_max_depth = 12;
  static constexpr unsigned slp_reduction_budget = 65536;
  static constexpr unsigned slp_runtime_alias_checks_max_scalar_cost_percent =
      25;
  static constexpr int slp_schedule_budget = 200000;
  static constexpr unsigned slp_vec_loop_rt_checks_cost_percent = 10;
  static constexpr unsigned vector_combine_max_scan_instrs = 30;
};
} // namespace llvm

#endif // LLVM_LIB_TRANSFORMS_VECTORIZE_VECTORIZEOPTIONS_H
