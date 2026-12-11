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
defm : ValueField<"chr-function-list", "StringRef", "",
  "Specify file to retrieve the list of functions to apply CHR to">;
defm : ValueField<"chr-merge-threshold", "unsigned", "2",
  "CHR merges a group of N branches/selects where N >= this value">;
defm : ValueField<"chr-module-list", "StringRef", "",
  "Specify file to retrieve the list of modules to apply CHR to">;
defm : BoolField<"disable-chr", "false",
  "Disable CHR for all functions">;
defm : BoolField<"force-chr", "false",
  "Apply CHR for all functions">;

// IndirectCallPromotion.cpp
// Command line option to disable indirect-call promotion with the default as
// false. This is for debug purpose.
defm : BoolField<"disable-icp", "false",
  "Disable indirect call promotion">;
defm : ValueField<"hot-func-cutoff-for-icp", "int", "-1",
  "A count is hot for indirect call promotion if it exceeds the minimum count to reach this percentile of total counts.Note that this percentile is specified as percentile * 10000 = HotFuncCutoffForICP.Default value -1 means that if the flag is unspecified then the value of ProfileSummaryCutoffHot will be used instead">;
// If one target cannot be ICP'd, proceed with the remaining targets instead of
// exiting the callsite.
defm : BoolField<"icp-allow-candidate-skip", "false",
  "Continue with the remaining targets instead of exiting when failing in a candidate">;
// ICP the candidate function even when only a declaration is present.
defm : BoolField<"icp-allow-decls", "false",
  "Promote the target candidate even when the definition  is not available">;
// ICP hot candidate functions only. When setting to false, non-cold functions
// (warm functions) can also be promoted.
defm : BoolField<"icp-allow-hot-only", "true",
  "Promote the target candidate only if it is a hot function. Otherwise, warm functions can also be promoted">;
// If the option is set to true, only call instructions will be considered for
// transformation -- invoke instructions will be ignored.
defm : BoolField<"icp-call-only", "false",
  "Run indirect-call promotion for call instructions only">;
// If -icp-csskip is non zero, the first -icp-csskip callsites will be skipped.
// For debug use only.
defm : ValueField<"icp-csskip", "unsigned", "0",
  "Skip Callsite up to this number for this compilation">;
// Set the cutoff value for the promotion. If the value is other than 0, we stop
// the transformation once the total number of promotions equals the cutoff
// value. For debug use only.
defm : ValueField<"icp-cutoff", "unsigned", "0",
  "Max number of promotions for this compilation">;
// Dump the function level IR if the transformation happened in this function.
// For debug use only.
defm : BoolField<"icp-dumpafter", "false",
  "Dump IR after transformation happens">;
defm : ListField<"icp-ignored-base-types", "StringRef",
  "A list of mangled vtable type info names. Classes specified by the type info names and their derived ones will not be vtable-ICP'ed. Useful when the profiled types and actual types in the optimized binary could be different due to profiling limitations. Type info names are those string literals used in LLVM type metadata">;
// If the option is set to true, only invoke instructions will be considered for
// transformation -- call instructions will be ignored.
defm : BoolField<"icp-invoke-only", "false",
  "Run indirect-call promotion for invoke instruction only">;
// Set if the pass is called in LTO optimization. The difference for LTO mode is
// the pass won't prefix the source module name to the internal linkage symbols.
defm : BoolField<"icp-lto", "false",
  "Run indirect-call promotion in LTO mode">;
// Although comparing vtables can save a vtable load, we may need to compare
// vtable pointer with multiple vtable address points due to class inheritance.
// Comparing with multiple vtables inserts additional instructions on hot code
// path, and doing so for an earlier candidate delays the comparisons for later
// candidates. For the last candidate, only the fallback path is affected. We
// allow multiple vtable comparison for the last function candidate and use the
// option below to cap the number of vtables.
defm : ValueField<"icp-max-num-vtable-last-candidate", "int", "1",
  "The maximum number of vtable for the last candidate">;
// Set if the pass is called in SamplePGO mode. The difference for SamplePGO
// mode is it will add prof metadatato the created direct call.
defm : BoolField<"icp-samplepgo", "false",
  "Run indirect-call promotion in SamplePGO mode">;
// Indirect call promotion pass will fall back to function-based comparison if
// vtable-count / function-count is smaller than this threshold.
defm : ValueField<"icp-vtable-percentage-threshold", "float", "0.995f",
  "The percentage threshold of vtable-count / function-count for cost-benefit analysis">;

// InstrProfiling.cpp
defm : BoolField<"atomic-counter-update-promoted", "false",
  "Do counter update using atomic fetch add  for promoted counters only">;
defm : BoolField<"atomic-first-counter", "false",
  "Use atomic fetch add for first counter in a function (usually the entry counter)">;
defm : BoolField<"conditional-counter-update", "false",
  "Do conditional counter updates in single byte counters mode)">;
// If the option is not specified, the default behavior about whether counter
// promotion is done depends on how instrumentation lowering pipeline is setup,
// i.e., the default value of true of this option does not mean the promotion
// will be done by default. Explicitly setting this option can override the
// default behavior.
defm : OptionalBoolField<"do-counter-promotion",
  "Do counter register promotion">;
defm : BoolField<"hash-based-counter-split", "true",
  "Rename counter variable of a comdat function based on cfg hash">;
defm : BoolField<"instrprof-atomic-counter-update-all", "false",
  "Make all profile counter updates atomic (for testing only)">;
defm : BoolField<"iterative-counter-promotion", "true",
  "Allow counter promotion across the whole loop nest">;
// A debug option.
defm : ValueField<"max-counter-promotions", "int", "-1",
  "Max number of allowed counter promotions">;
defm : ValueField<"max-counter-promotions-per-loop", "unsigned", "20",
  "Max number counter promotions per loop to avoid increasing register pressure too much">;
defm : ValueField<"offload-pgo-sampling", "unsigned", "3",
  "Log2 of the sampling period for offload PGO instrumentation. Only 1 in every 2^N blocks is instrumented. 0 = all blocks, 1 = 50%, 2 = 25%, 3 = 12.5%. Higher values reduce overhead at the cost of sparser profiles">;
defm : OptionalBoolField<"runtime-counter-relocation",
  "Enable relocating counters at runtime">;
defm : ValueField<"sampled-instr-burst-duration", "unsigned", "200",
  "Set the profile instrumentation burst duration, which can range from 1 to the value of 'sampled-instr-period' (0 is invalid). This number of samples will be recorded for each 'sampled-instr-period' count update. Setting to 1 enables simple sampling, in which case it is recommended to set 'sampled-instr-period' to a prime number">;
defm : ValueField<"sampled-instr-period", "unsigned", "65536",
  "Set the profile instrumentation sample period. A sample period of 0 is invalid. For each sample period, a fixed number of consecutive samples will be recorded. The number is controlled by 'sampled-instr-burst-duration' flag. The default sample period of 65536 is optimized for generating efficient code that leverages unsigned short integer wrapping in overflow, but this is disabled under simple sampling (burst duration = 1)">;
defm : OptionalBoolField<"sampled-instrumentation",
  "Do PGO instrumentation sampling">;
defm : BoolField<"skip-ret-exit-block", "true",
  "Suppress counter promotion if exit blocks contain ret">;
defm : ValueField<"speculative-counter-promotion-max-exiting", "unsigned", "3",
  "The max number of exiting blocks of a loop to allow  speculative counter promotion">;
defm : BoolField<"speculative-counter-promotion-to-loop", "false",
  "When the option is false, if the target block is in a loop, the promotion will be disallowed unless the promoted counter  update can be further/iteratively promoted into an acyclic  region">;
defm : BoolField<"verify-atomic-counter-promoted", "false",
  "Check that all profile counter updates were made atomic; no-op if atomic updates are not requested (-fprofile-update=atomic)">;
defm : ValueField<"vp-counters-per-site", "double", "1.0",
  "The average number of profile counters allocated per value profiling site">;
defm : BoolField<"vp-static-alloc", "true",
  "Do static counter allocation for value profiler">;

// PGOInstrumentation.cpp
// Command line option to disable value profiling. The default is false: i.e.
// value profiling is enabled by default. This is for debug purpose.
defm : BoolField<"disable-vp", "false",
  "Disable Value Profiling">;
// Command line option to control appending FunctionHash to the name of a COMDAT
// function. This is to avoid the hash mismatch caused by the preinliner.
defm : BoolField<"do-comdat-renaming", "false",
  "Append function hash to the name of COMDAT function to avoid function hash mismatch due to the preinliner">;
// Command line option to set the maximum number of VP annotations to write to
// the metadata for a single indirect call callsite.
defm : ValueField<"icp-max-annotations", "unsigned", "3",
  "Max number of annotations for a single indirect call callsite">;
// Command line option to set the maximum number of value annotations to write
// to the metadata for a single memop intrinsic.
defm : ValueField<"memop-max-annotations", "unsigned", "4",
  "Max number of precise value annotations for a single memopintrinsic">;
// Command line option to enable/disable the warning about a hash mismatch in
// the profile data for Comdat functions, which often turns out to be false
// positive due to the pre-instrumentation inline.
defm : BoolField<"no-pgo-warn-mismatch-comdat-weak", "true",
  "The option is used to turn on/off warnings about hash mismatch for comdat or weak functions">;
defm : BoolField<"pgo-block-coverage", "false",
  "Use this option to enable basic block coverage instrumentation">;
defm : ValueField<"pgo-cold-instrument-entry-threshold", "uint64_t", "0",
  "For cold function instrumentation, skip instrumenting functions whose entry count is above the given value">;
defm : ValueField<"pgo-critical-edge-threshold", "unsigned", "20000",
  "Do not instrument functions with the number of critical edges  greater than this threshold">;
// Emit branch probability as optimization remarks.
defm : BoolField<"pgo-emit-branch-prob", "false",
  "When this option is on, the annotated branch probability will be emitted as optimization remarks: -{Rpass|pass-remarks}=pgo-instrumentation">;
defm : BoolField<"pgo-fix-entry-count", "true",
  "Fix function entry count in profile use">;
defm : BoolField<"pgo-function-entry-coverage", "false",
  "Use this option to enable function entry coverage instrumentation">;
defm : ValueField<"pgo-function-size-threshold", "unsigned", "0",
  "Do not instrument functions smaller than this threshold">;
// Command line option to enable/disable memop intrinsic call.size profiling.
defm : BoolField<"pgo-instr-memop", "true",
  "Use this option to turn on/off memory intrinsic size profiling">;
// Command line option to enable/disable select instruction instrumentation.
defm : BoolField<"pgo-instr-select", "true",
  "Use this option to turn on/off SELECT instruction instrumentation">;
defm : BoolField<"pgo-instrument-cold-function-only", "false",
  "Enable cold function only instrumentation">;
defm : OptionalBoolField<"pgo-instrument-entry",
  "Force to instrument function entry basicblock">;
defm : OptionalBoolField<"pgo-instrument-loop-entries",
  "Force to instrument loop entries">;
defm : BoolField<"pgo-temporal-instrumentation", "false",
  "Use this option to enable temporal instrumentation">;
// Command line option to specify the file to read profile from. This is mainly
// used for testing.
defm : ValueField<"pgo-test-profile-file", "StringRef", "",
  "Specify the path of profile data file. This is mainly for test purpose">;
defm : ValueField<"pgo-test-profile-remapping-file", "StringRef", "",
  "Specify the path of profile remapping file. This is mainly for test purpose">;
defm : ValueField<"pgo-trace-func-hash", "StringRef", "\"-\"",
  "Trace the hash of the function with this name">;
defm : BoolField<"pgo-treat-unknown-as-cold", "false",
  "For cold function instrumentation, treat count unknown(e.g. unprofiled) functions as cold">;
defm : BoolField<"pgo-verify-bfi", "false",
  "Print out mismatched BFI counts after setting profile metadata The print is enabled under -Rpass-analysis=pgo, or internal option -pass-remarks-analysis=pgo">;
defm : ValueField<"pgo-verify-bfi-cutoff", "unsigned", "5",
  "Set the threshold for pgo-verify-bfi: skip the counts whose profile count value is below">;
defm : ValueField<"pgo-verify-bfi-ratio", "unsigned", "2",
  "Set the threshold for pgo-verify-bfi:  only print out mismatched BFI if the difference percentage is greater than this value (in percentage)">;
defm : BoolField<"pgo-verify-hot-bfi", "false",
  "Print out the non-match BFI count if a hot raw profile count becomes non-hot, or a cold raw profile count becomes hot. The print is enabled under -Rpass-analysis=pgo, or internal option -pass-remarks-analysis=pgo">;
defm : BoolField<"pgo-view-block-coverage-graph", "false",
  "Create a dot file of CFGs with block coverage inference information">;
// Command line option to turn on CFG dot or text dump of raw profile counts.
defm : EnumField<"pgo-view-raw-counts", "PGOViewCountsType", "PGOViewCountsType::None",
  "none,graph,text",
  ["PGOViewCountsType::None", "PGOViewCountsType::Graph", "PGOViewCountsType::Text"],
  "A boolean option to show CFG dag or text with raw profile counts from profile data. See also option -pgo-view-counts. To limit graph display to only one function, use filtering option -view-bfi-func-name">;
// Command line option to enable/disable the warning about missing profile
// information.
defm : BoolField<"pgo-warn-missing-function", "false",
  "Use this option to turn on/off warnings about missing profile data for functions">;

// PGOMemOPSizeOpt.cpp
// Command line option to disable memory intrinsic optimization. The default is
// false. This is for debug purpose.
defm : BoolField<"disable-memop-opt", "false",
  "Disable optimize">;
defm : ValueField<"memop-value-prof-max-opt-size", "unsigned", "128",
  "Optimize the memop size <= this value">;
// The minimum call count to optimize memory intrinsic calls.
defm : ValueField<"pgo-memop-count-threshold", "unsigned", "1000",
  "The minimum count to optimize memory intrinsic calls">;
// Maximum number of versions for optimizing memory intrinsic call.
defm : ValueField<"pgo-memop-max-version", "unsigned", "3",
  "The max version for the optimized memory  intrinsic calls">;
defm : BoolField<"pgo-memop-optimize-memcmp-bcmp", "true",
  "Size-specialize memcmp and bcmp calls">;
// The percent threshold to optimize memory intrinsic calls.
defm : ValueField<"pgo-memop-percent-threshold", "unsigned", "40",
  "The percentage threshold for the memory intrinsic calls optimization">;
// Scale the counts from the annotation using the BB count value.
defm : BoolField<"pgo-memop-scale-count", "true",
  "Scale the memop size counts using the basic  block count value">;
