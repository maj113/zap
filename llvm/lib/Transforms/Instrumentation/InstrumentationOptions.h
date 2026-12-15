//===----------------------------------------------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// The instrumentation passes' tuning limits, named after the options they
// replace.
//
//===----------------------------------------------------------------------===//

#ifndef LLVM_LIB_TRANSFORMS_INSTRUMENTATION_INSTRUMENTATIONOPTIONS_H
#define LLVM_LIB_TRANSFORMS_INSTRUMENTATION_INSTRUMENTATIONOPTIONS_H

#include <cstdint>

namespace llvm {
struct InstrumentationOptions {
  static constexpr double chr_bias_threshold = 0.99;
  static constexpr unsigned chr_dup_threshold = 3;
  static constexpr unsigned chr_merge_threshold = 2;
  static constexpr unsigned max_counter_promotions_per_loop = 20;
  static constexpr unsigned sampled_instr_burst_duration = 200;
  static constexpr unsigned sampled_instr_period = 65536;
  static constexpr unsigned speculative_counter_promotion_max_exiting = 3;
  static constexpr double vp_counters_per_site = 1.0;
  static constexpr unsigned icp_max_annotations = 3;
  static constexpr unsigned memop_max_annotations = 4;
  static constexpr uint64_t pgo_cold_instrument_entry_threshold = 0;
  static constexpr unsigned pgo_critical_edge_threshold = 20000;
  static constexpr unsigned pgo_function_size_threshold = 0;
  static constexpr unsigned pgo_verify_bfi_cutoff = 5;
  static constexpr unsigned pgo_verify_bfi_ratio = 2;
  static constexpr unsigned memop_value_prof_max_opt_size = 128;
  static constexpr unsigned pgo_memop_count_threshold = 1000;
  static constexpr unsigned pgo_memop_max_version = 3;
  static constexpr unsigned pgo_memop_percent_threshold = 40;
};
} // namespace llvm

#endif // LLVM_LIB_TRANSFORMS_INSTRUMENTATION_INSTRUMENTATIONOPTIONS_H
