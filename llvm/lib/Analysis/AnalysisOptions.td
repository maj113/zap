//===----------------------------------------------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

include "llvm/Option/LibraryOptions.td"

def AnalysisOptions : OptionsStruct;

// AliasAnalysis.cpp
// Print a trace of alias analysis queries and their results.
let Condition = AssertsOnly in

// AssumptionCache.cpp
defm : ValueField<"max-assumes-per-value", "unsigned", "1024",
  "Maximum number of assumptions to cache for a single value">;

// BlockFrequencyInfo.cpp
defm : ValueField<"print-bfi-func-name", "StringRef", "",
  "The option to specify the name of the function whose block frequency info is printed">;

// BlockFrequencyInfoImpl.cpp
defm : ValueField<"iterative-bfi-max-iterations-per-block", "unsigned", "1000",
  "Iterative inference: maximum number of update iterations per block">;
defm : ValueField<"iterative-bfi-precision", "double", "1e-12",
  "Iterative inference: delta convergence precision; smaller values typically lead to better results at the cost of worsen runtime">;

// CallGraphSCCPass.cpp
defm : ValueField<"max-devirt-iterations", "unsigned", "4", "">;

// Delinearization.cpp
defm : BoolField<"delinearize-use-fixed-size-array-heuristic", "true",
  "When printing analysis, use the heuristic for fixed-size arrays if the default delinearization fails">;

// DependenceAnalysis.cpp
defm : EnumField<"da-enable-dependence-test", "DependenceTestType", "DependenceTestType::Default", "default,all,strong-siv,weak-crossing-siv,exact-siv,weak-zero-siv,exact-rdiv,gcd-miv,banerjee-miv", ["DependenceTestType::Default", "DependenceTestType::All", "DependenceTestType::StrongSIV", "DependenceTestType::WeakCrossingSIV", "DependenceTestType::ExactSIV", "DependenceTestType::WeakZeroSIV", "DependenceTestType::ExactRDIV", "DependenceTestType::GCDMIV", "DependenceTestType::BanerjeeMIV"],
  "Run only specified dependence test routine and disable others. The purpose is mainly to exclude the influence of other dependence test routines in regression tests. If set to All, all dependence test routines are enabled">;
defm : ValueField<"da-miv-max-level-threshold", "unsigned", "7",
  "Maximum depth allowed for the recursive algorithm used to explore MIV direction vectors">;

// IndirectCallPromotionAnalysis.cpp
// Set the maximum number of targets to promote for a single indirect-call
// callsite.
defm : ValueField<"icp-max-num-vtables", "unsigned", "6",
  "Max number of vtables annotated for a vtable load instruction">;
defm : ValueField<"icp-max-prom", "unsigned", "3",
  "Max number of promotions for a single indirect call callsite">;
// Set the minimum absolute count threshold for indirect call promotion.
// Candidates with counts below this threshold will not be promoted.
defm : ValueField<"icp-minimum-count-threshold", "unsigned", "0",
  "Minimum absolute count for promotion candidate">;
// The percent threshold for the direct-call target (this call site vs the
// remaining call count) for it to be considered as the promotion target.
defm : ValueField<"icp-remaining-percent-threshold", "unsigned", "30",
  "The percentage threshold against remaining unpromoted indirect call count for the promotion">;
// The percent threshold for the direct-call target (this call site vs the total
// call count) for it to be considered as the promotion target.
defm : ValueField<"icp-total-percent-threshold", "uint64_t", "5",
  "The percentage threshold against total count for the promotion">;

// InlineAdvisor.cpp
// An integer used to limit the cost of inline deferral. The default negative
// number tells shouldBeDeferred to only take the secondary cost into account.
defm : ValueField<"inline-deferral-scale", "int", "2",
  "Scale to limit the cost of inline deferral">;

// InlineCost.cpp
defm : ValueField<"cold-callsite-rel-freq", "int", "2",
  "Maximum block frequency, expressed as a percentage of caller's entry frequency, for a callsite to be cold in the absence of profile information">;
defm : ValueField<"hot-callsite-rel-freq", "uint64_t", "60",
  "Minimum block frequency, expressed as a multiple of caller's entry frequency, for a callsite to be hot in the absence of profile information">;
defm : ValueField<"hot-callsite-threshold", "int", "3000",
  "Threshold for hot callsites">;
defm : ValueField<"inline-asm-instr-cost", "int", "0",
  "Cost of a single inline asm instruction when inlining">;
defm : ValueField<"inline-call-penalty", "int", "25",
  "Call penalty that is applied per callsite when inlining">;
defm : ValueField<"inline-cold-callsite-threshold", "int", "45",
  "Threshold for inlining cold callsites">;
defm : OptionalBoolField<"inline-enable-cost-benefit-analysis",
  "Enable the cost-benefit analysis for the inliner">;
defm : ValueField<"inline-instr-cost", "int", "5",
  "Cost of a single instruction when inlining">;
defm : OptionalValueField<"inline-max-stacksize", "size_t",
  "Do not inline functions with a stack size that exceeds the specified limit">;
defm : ValueField<"inline-memaccess-cost", "int", "0",
  "Cost of load/store instruction when inlining">;
// -inline-savings-multiplier overrides per TTI multipliers iff it is specified
// explicitly in command line options. This option is exposed for tuning and
// testing.
defm : OptionalValueField<"inline-savings-multiplier", "int",
  "Multiplier to multiply cycle savings by during inlining">;
// -inline-savings-profitable-multiplier overrides per TTI multipliers iff it is
// specified explicitly in command line options. This option is exposed for
// tuning and testing.
defm : OptionalValueField<"inline-savings-profitable-multiplier", "int",
  "A multiplier on top of cycle savings to decide whether the savings won't justify the cost">;
defm : ValueField<"inline-size-allowance", "int", "100",
  "The maximum size of a callee that get's inlined without sufficient cycle savings">;
defm : OptionalValueField<"inline-threshold", "int",
  "Control the amount of inlining to perform">;
// We introduce this threshold to help performance of instrumentation based
// PGO before we actually hook up inliner with analysis passes such as BPI and
// BFI.
defm : OptionalValueField<"inlinecold-threshold", "int",
  "Threshold for inlining functions with cold attribute">;
defm : ValueField<"inlinedefault-threshold", "int", "225",
  "Default amount of inlining to perform">;
defm : ValueField<"inlinehint-threshold", "int", "325",
  "Threshold for inlining functions with inline hint">;
defm : OptionalValueField<"locally-hot-callsite-threshold", "int",
  "Threshold for locally hot callsites">;
defm : ValueField<"recursive-inline-max-stacksize", "size_t", "1024",
  "Do not inline recursive functions with a stack size that exceeds the specified limit">;

// InstructionPrecedenceTracking.cpp
let Condition = AssertsOnly in

// LazyValueInfo.cpp
defm : BoolField<"lvi-per-pred-ranges", "false",
  "Enable tracking of ranges for a value in a block for each block predecessor">;

// LoopAccessAnalysis.cpp
// We collect dependences up to this threshold.
defm : ValueField<"max-dependences", "unsigned", "100",
  "Maximum number of dependences collected by loop-access analysis">;
defm : ValueField<"max-forked-scev-depth", "unsigned", "5",
  "Maximum recursion depth when finding forked SCEVs">;
// The maximum iterations used to merge memory checks.
defm : ValueField<"memory-check-merge-threshold", "unsigned", "100",
  "Maximum number of comparisons done when trying to merge runtime memory checks">;
defm : ValueField<"stencil-merge-max-groups", "unsigned", "4096",
  "Skip stencil group merging when the number of runtime checking groups exceeds this limit, to bound compile time">;
defm : EnumField<"stencil-runtime-check-merge", "StencilMergePolicy", "StencilMergePolicy::Off", "off,auto,force", ["StencilMergePolicy::Off", "StencilMergePolicy::Auto", "StencilMergePolicy::Force"],
  "Control stencil-pattern merging of runtime memory checks">;

// LoopCacheAnalysis.cpp
defm : ValueField<"default-trip-count", "unsigned", "100",
  "Use this to specify the default trip count of a loop">;
// In this analysis two array references are considered to exhibit temporal
// reuse if they access either the same memory location, or a memory location
// with distance smaller than a configurable threshold.
defm : ValueField<"temporal-reuse-threshold", "unsigned", "2",
  "Use this to specify the max. distance between array elements accessed in a loop so that the elements are classified to have temporal reuse">;

// MemoryDependenceAnalysis.cpp
defm : ValueField<"memdep-block-number-limit", "unsigned", "200",
  "The number of blocks to scan during memory dependency analysis">;
// Limit for the number of instructions to scan in a block.
defm : ValueField<"memdep-block-scan-limit", "unsigned", "100",
  "The number of instructions to scan in a block in memory dependency analysis">;
defm : ValueField<"memdep-cache-global-limit", "unsigned", "10000",
  "The max number of entries allowed in a cache">;

// MemorySSA.cpp
defm : ValueField<"memssa-check-limit", "unsigned", "100",
  "The maximum number of stores/phis MemorySSA will consider trying to walk past">;

// ProfileSummaryInfo.cpp
defm : ValueField<"partial-sample-profile-working-set-size-scale-factor", "double", "0.008",
  "The scale factor used to scale the working set size of the partial sample profile along with the partial profile ratio. This includes the factor of the profile counter per block and the factor to scale the working set size to use the same shared thresholds as PGO">;

// ScalarEvolution.cpp
defm : ValueField<"scalar-evolution-huge-expr-threshold", "unsigned", "4096",
  "Size of the expression which is considered huge">;
defm : ValueField<"scalar-evolution-max-add-rec-size", "unsigned", "8",
  "Max coefficients in AddRec during evolving">;
defm : ValueField<"scalar-evolution-max-arith-depth", "unsigned", "32",
  "Maximum depth of recursive arithmetics">;
defm : ValueField<"scalar-evolution-max-cast-depth", "unsigned", "8",
  "Maximum depth of recursive SExt/ZExt/Trunc">;
defm : ValueField<"scalar-evolution-max-constant-evolving-depth", "unsigned", "32",
  "Maximum depth of recursive constant evolving">;
defm : ValueField<"scalar-evolution-max-guard-dom-tree-steps", "unsigned", "8",
  "Maximum number of immediate dominator steps taken when collecting loop guards">;
defm : ValueField<"scalar-evolution-max-iterations", "unsigned", "100",
  "Maximum number of iterations SCEV will symbolically execute a constant derived loop">;
defm : ValueField<"scalar-evolution-max-loop-guard-collection-depth", "unsigned", "1",
  "Maximum depth for recursive loop guard collection">;
defm : ValueField<"scalar-evolution-max-scev-operations-implication-depth", "unsigned", "2",
  "Maximum depth of recursive SCEV operations implication analysis">;
defm : ValueField<"scalar-evolution-max-value-compare-depth", "unsigned", "2",
  "Maximum depth of recursive value complexity comparisons">;
defm : ValueField<"scev-addops-inline-threshold", "unsigned", "500",
  "Threshold for inlining addition operands into a SCEV">;
defm : ValueField<"scev-mulops-inline-threshold", "unsigned", "32",
  "Threshold for inlining multiplication operands into a SCEV">;
defm : ValueField<"scev-range-iter-threshold", "unsigned", "32",
  "Threshold for switching to iteratively computing SCEV ranges">;

// VectorUtils.cpp
// Maximum factor for an interleaved memory access.
defm : ValueField<"max-interleave-group-factor", "unsigned", "8",
  "Maximum factor for an interleaved access group">;


