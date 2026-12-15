//===----------------------------------------------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// The scalar passes' tuning limits, named after the options they replace.
//
//===----------------------------------------------------------------------===//

#ifndef LLVM_LIB_TRANSFORMS_SCALAR_SCALAROPTIONS_H
#define LLVM_LIB_TRANSFORMS_SCALAR_SCALAROPTIONS_H

#include <cstdint>

namespace llvm {
struct ScalarOptions {
  static constexpr unsigned callsite_splitting_duplication_threshold = 5;
  static constexpr unsigned consthoist_min_num_to_rebase = 0;
  static constexpr unsigned constraint_elimination_max_rows = 500;
  static constexpr unsigned dse_max_dom_cond_depth = 1024;
  static constexpr unsigned dse_memoryssa_defs_per_block_limit = 5000;
  static constexpr unsigned dse_memoryssa_otherbb_cost = 5;
  static constexpr unsigned dse_memoryssa_partial_store_limit = 5;
  static constexpr unsigned dse_memoryssa_path_check_limit = 50;
  static constexpr unsigned dse_memoryssa_samebb_cost = 1;
  static constexpr unsigned dse_memoryssa_scanlimit = 150;
  static constexpr unsigned dse_memoryssa_walklimit = 90;
  static constexpr unsigned dfa_cost_threshold = 50;
  static constexpr double dfa_max_cloned_rate = 7.5;
  static constexpr unsigned dfa_max_num_paths = 200;
  static constexpr unsigned dfa_max_num_visited_paths = 2500;
  static constexpr unsigned dfa_max_out_use_blocks = 40;
  static constexpr unsigned dfa_max_path_length = 20;
  static constexpr unsigned earlycse_mssa_optimization_cap = 500;
  static constexpr unsigned float2int_max_integer_bw = 64;
  static constexpr uint32_t gvn_max_block_speculations = 600;
  static constexpr uint32_t gvn_max_num_deps = 100;
  static constexpr uint32_t gvn_max_num_insns = 100;
  static constexpr uint32_t gvn_max_num_reaching_blocks = 200;
  static constexpr uint32_t gvn_max_num_visited_insts = 100;
  static constexpr unsigned gvn_scan_users_limit = 100;
  static constexpr unsigned jump_table_to_switch_function_size_threshold = 50;
  static constexpr unsigned jump_table_to_switch_size_threshold = 10;
  static constexpr unsigned jump_threading_implication_search_threshold = 3;
  static constexpr unsigned jump_threading_phi_threshold = 76;
  static constexpr unsigned licm_max_num_fp_reassociations = 5U;
  static constexpr unsigned licm_max_num_int_reassociations = 5U;
  static constexpr uint32_t licm_max_num_uses_traversed = 8;
  static constexpr unsigned licm_mssa_max_acc_promotion = 250;
  static constexpr unsigned licm_mssa_optimization_cap = 100;
  static constexpr unsigned loop_distribute_scev_check_threshold = 8;
  static constexpr unsigned loop_distribute_scev_check_threshold_with_pragma =
      128;
  static constexpr unsigned loop_interchange_max_loop_nest_depth = 10;
  static constexpr unsigned loop_interchange_max_mem_instr_ratio = 4;
  static constexpr unsigned loop_interchange_min_loop_nest_depth = 2;
  static constexpr int loop_interchange_threshold = 0;
  static constexpr unsigned loop_load_elimination_scev_check_threshold = 8;
  static constexpr unsigned runtime_check_per_loop_load_elim = 1;
  static constexpr unsigned rotation_max_header_size = 16;
  static constexpr unsigned max_uses_for_sinking = 30;
  static constexpr unsigned sink_freq_percent_threshold = 90;
  static constexpr unsigned lsr_complexity_limit = UINT16_MAX;
  static constexpr unsigned lsr_setupcost_depth_limit = 7;
  static constexpr unsigned flat_loop_tripcount_threshold = 5;
  static constexpr unsigned pragma_unroll_full_max_iterations = 1'000'000;
  static constexpr unsigned pragma_unroll_threshold = 16 * 1024;
  static constexpr unsigned unroll_max_nest_loops = 128;
  static constexpr unsigned unroll_optsize_threshold = 0;
  static constexpr unsigned unroll_threshold_aggressive = 300;
  static constexpr unsigned unroll_threshold_default = 150;
  static constexpr uint32_t likely_branch_weight = 2000;
  static constexpr uint32_t unlikely_branch_weight = 1;
  static constexpr unsigned
      simple_loop_unswitch_inject_invariant_condition_hotness_threshold = 16;
  static constexpr unsigned simple_loop_unswitch_memoryssa_threshold = 100;
  static constexpr int unswitch_num_initial_unscaled_candidates = 8;
  static constexpr int unswitch_parent_blocks_div = 8;
  static constexpr int unswitch_siblings_toplevel_div = 2;
  static constexpr int unswitch_threshold = 50;
};
} // namespace llvm

#endif // LLVM_LIB_TRANSFORMS_SCALAR_SCALAROPTIONS_H
