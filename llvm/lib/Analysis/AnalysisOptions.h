//===----------------------------------------------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// The analyses' tuning limits, named after the options they replace.
//
//===----------------------------------------------------------------------===//

#ifndef LLVM_LIB_ANALYSIS_ANALYSISOPTIONS_H
#define LLVM_LIB_ANALYSIS_ANALYSISOPTIONS_H

#include <cstddef>
#include <cstdint>

namespace llvm {
struct AnalysisOptions {
  static constexpr unsigned max_assumes_per_value = 1024;
  static constexpr unsigned max_devirt_iterations = 4;
  static constexpr unsigned icp_max_num_vtables = 6;
  static constexpr unsigned icp_max_prom = 3;
  static constexpr unsigned icp_minimum_count_threshold = 0;
  static constexpr unsigned icp_remaining_percent_threshold = 30;
  static constexpr uint64_t icp_total_percent_threshold = 5;
  static constexpr int inline_deferral_scale = 2;
  static constexpr int cold_callsite_rel_freq = 2;
  static constexpr uint64_t hot_callsite_rel_freq = 60;
  static constexpr int hot_callsite_threshold = 3000;
  static constexpr int inline_call_penalty = 25;
  static constexpr int inline_cold_callsite_threshold = 45;
  static constexpr int inline_instr_cost = 5;
  static constexpr int inline_memaccess_cost = 0;
  static constexpr int inline_size_allowance = 100;
  static constexpr int inlinedefault_threshold = 225;
  static constexpr int inlinehint_threshold = 325;
  static constexpr size_t recursive_inline_max_stacksize = 1024;
  static constexpr unsigned max_dependences = 100;
  static constexpr unsigned max_forked_scev_depth = 5;
  static constexpr unsigned memory_check_merge_threshold = 100;
  static constexpr unsigned memdep_block_number_limit = 200;
  static constexpr unsigned memdep_block_scan_limit = 100;
  static constexpr unsigned memdep_cache_global_limit = 10000;
  static constexpr unsigned memssa_check_limit = 100;
  static constexpr double partial_sample_profile_working_set_size_scale_factor =
      0.008;
  static constexpr unsigned scalar_evolution_huge_expr_threshold = 4096;
  static constexpr unsigned scalar_evolution_max_add_rec_size = 8;
  static constexpr unsigned scalar_evolution_max_arith_depth = 32;
  static constexpr unsigned scalar_evolution_max_cast_depth = 8;
  static constexpr unsigned scalar_evolution_max_constant_evolving_depth = 32;
  static constexpr unsigned scalar_evolution_max_guard_dom_tree_steps = 8;
  static constexpr unsigned scalar_evolution_max_iterations = 100;
  static constexpr unsigned scalar_evolution_max_loop_guard_collection_depth =
      1;
  static constexpr unsigned
      scalar_evolution_max_scev_operations_implication_depth = 2;
  static constexpr unsigned scalar_evolution_max_value_compare_depth = 2;
  static constexpr unsigned scev_addops_inline_threshold = 500;
  static constexpr unsigned scev_mulops_inline_threshold = 32;
  static constexpr unsigned scev_range_iter_threshold = 32;
  static constexpr unsigned max_interleave_group_factor = 8;
};
} // namespace llvm

#endif // LLVM_LIB_ANALYSIS_ANALYSISOPTIONS_H
