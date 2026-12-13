//===----------------------------------------------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

include "llvm/Option/LibraryOptions.td"

def InstrumentationOptions : OptionsStruct;

// ControlHeightReduction.cpp
defm : ValueField<"chr-bias-threshold", "double", "0.99",
  "CHR considers a branch bias greater than this ratio as biased">;
defm : ValueField<"chr-dup-threshold", "unsigned", "3",
  "Max number of duplications by CHR for a region">;
defm : ValueField<"chr-merge-threshold", "unsigned", "2",
  "CHR merges a group of N branches/selects where N >= this value">;

// IndirectCallPromotion.cpp
defm : ListField<"icp-ignored-base-types", "StringRef",
  "A list of mangled vtable type info names. Classes specified by the type info names and their derived ones will not be vtable-ICP'ed. Useful when the profiled types and actual types in the optimized binary could be different due to profiling limitations. Type info names are those string literals used in LLVM type metadata">;
// Although comparing vtables can save a vtable load, we may need to compare
// vtable pointer with multiple vtable address points due to class inheritance.
// Comparing with multiple vtables inserts additional instructions on hot code
// path, and doing so for an earlier candidate delays the comparisons for later
// candidates. For the last candidate, only the fallback path is affected. We
// allow multiple vtable comparison for the last function candidate and use the
// option below to cap the number of vtables.
defm : ValueField<"icp-max-num-vtable-last-candidate", "int", "1",
  "The maximum number of vtable for the last candidate">;
// Indirect call promotion pass will fall back to function-based comparison if
// vtable-count / function-count is smaller than this threshold.
defm : ValueField<"icp-vtable-percentage-threshold", "float", "0.995f",
  "The percentage threshold of vtable-count / function-count for cost-benefit analysis">;

// InstrProfiling.cpp
defm : ValueField<"max-counter-promotions-per-loop", "unsigned", "20",
  "Max number counter promotions per loop to avoid increasing register pressure too much">;
defm : ValueField<"sampled-instr-burst-duration", "unsigned", "200",
  "Set the profile instrumentation burst duration, which can range from 1 to the value of 'sampled-instr-period' (0 is invalid). This number of samples will be recorded for each 'sampled-instr-period' count update. Setting to 1 enables simple sampling, in which case it is recommended to set 'sampled-instr-period' to a prime number">;
defm : ValueField<"sampled-instr-period", "unsigned", "65536",
  "Set the profile instrumentation sample period. A sample period of 0 is invalid. For each sample period, a fixed number of consecutive samples will be recorded. The number is controlled by 'sampled-instr-burst-duration' flag. The default sample period of 65536 is optimized for generating efficient code that leverages unsigned short integer wrapping in overflow, but this is disabled under simple sampling (burst duration = 1)">;
defm : ValueField<"speculative-counter-promotion-max-exiting", "unsigned", "3",
  "The max number of exiting blocks of a loop to allow  speculative counter promotion">;
defm : ValueField<"vp-counters-per-site", "double", "1.0",
  "The average number of profile counters allocated per value profiling site">;

// PGOInstrumentation.cpp
// Command line option to set the maximum number of VP annotations to write to
// the metadata for a single indirect call callsite.
defm : ValueField<"icp-max-annotations", "unsigned", "3",
  "Max number of annotations for a single indirect call callsite">;
// Command line option to set the maximum number of value annotations to write
// to the metadata for a single memop intrinsic.
defm : ValueField<"memop-max-annotations", "unsigned", "4",
  "Max number of precise value annotations for a single memopintrinsic">;
defm : ValueField<"pgo-cold-instrument-entry-threshold", "uint64_t", "0",
  "For cold function instrumentation, skip instrumenting functions whose entry count is above the given value">;
defm : ValueField<"pgo-critical-edge-threshold", "unsigned", "20000",
  "Do not instrument functions with the number of critical edges  greater than this threshold">;
defm : ValueField<"pgo-function-size-threshold", "unsigned", "0",
  "Do not instrument functions smaller than this threshold">;
defm : ValueField<"pgo-verify-bfi-cutoff", "unsigned", "5",
  "Set the threshold for pgo-verify-bfi: skip the counts whose profile count value is below">;
defm : ValueField<"pgo-verify-bfi-ratio", "unsigned", "2",
  "Set the threshold for pgo-verify-bfi:  only print out mismatched BFI if the difference percentage is greater than this value (in percentage)">;

// PGOMemOPSizeOpt.cpp
defm : ValueField<"memop-value-prof-max-opt-size", "unsigned", "128",
  "Optimize the memop size <= this value">;
// The minimum call count to optimize memory intrinsic calls.
defm : ValueField<"pgo-memop-count-threshold", "unsigned", "1000",
  "The minimum count to optimize memory intrinsic calls">;
// Maximum number of versions for optimizing memory intrinsic call.
defm : ValueField<"pgo-memop-max-version", "unsigned", "3",
  "The max version for the optimized memory  intrinsic calls">;
// The percent threshold to optimize memory intrinsic calls.
defm : ValueField<"pgo-memop-percent-threshold", "unsigned", "40",
  "The percentage threshold for the memory intrinsic calls optimization">;
