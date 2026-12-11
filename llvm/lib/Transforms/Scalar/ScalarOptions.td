//===----------------------------------------------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

include "llvm/Option/LibraryOptions.td"

def ScalarOptions : OptionsStruct;

// ADCE.cpp
// This is a temporary option until we change the interface to this pass based
// on optimization level.
defm : BoolField<"adce-remove-control-flow", "true", "">;
// This option enables removing of may-be-infinite loops which have no other
// effect.
defm : BoolField<"adce-remove-loops", "false", "">;

// CallSiteSplitting.cpp
// Only allow instructions before a call, if their CodeSize cost is below
// DuplicationThreshold. Those instructions need to be duplicated in all split
// blocks.
defm : ValueField<"callsite-splitting-duplication-threshold", "unsigned", "5",
  "Only allow instructions before a call, if their cost is below DuplicationThreshold">;

// ConstantHoisting.cpp
defm : BoolField<"consthoist-gep", "false",
  "Try hoisting constant gep expressions">;
defm : ValueField<"consthoist-min-num-to-rebase", "unsigned", "0",
  "Do not rebase if number of dependent constants of a Base is less than this number">;
defm : BoolField<"consthoist-with-block-frequency", "true",
  "Enable the use of the block frequency analysis to reduce the chance to execute const materialization more frequently than without hoisting">;

// ConstraintElimination.cpp
defm : BoolField<"constraint-elimination-dump-reproducers", "false",
  "Dump IR to reproduce successful transformations">;
defm : ValueField<"constraint-elimination-max-rows", "unsigned", "500",
  "Maximum number of rows to keep in constraint system">;

// DeadStoreElimination.cpp
defm : ValueField<"dse-max-dom-cond-depth", "unsigned", "1024",
  "Max dominator tree recursion depth for eliminating redundant stores via dominating conditions">;
defm : ValueField<"dse-memoryssa-defs-per-block-limit", "unsigned", "5000",
  "The number of MemoryDefs we consider as candidates to eliminated other stores per basic block">;
defm : ValueField<"dse-memoryssa-otherbb-cost", "unsigned", "5",
  "The cost of a step in a different basic block than the killing MemoryDef">;
defm : ValueField<"dse-memoryssa-partial-store-limit", "unsigned", "5",
  "The maximum number candidates that only partially overwrite the killing MemoryDef to consider">;
defm : ValueField<"dse-memoryssa-path-check-limit", "unsigned", "50",
  "The maximum number of blocks to check when trying to prove that all paths to an exit go through a killing block">;
defm : ValueField<"dse-memoryssa-samebb-cost", "unsigned", "1",
  "The cost of a step in the same basic block as the killing MemoryDef">;
defm : ValueField<"dse-memoryssa-scanlimit", "unsigned", "150",
  "The number of memory instructions to scan for dead store elimination">;
defm : ValueField<"dse-memoryssa-walklimit", "unsigned", "90",
  "The maximum number of steps while walking upwards to find MemoryDefs that may be killed">;
// This flags allows or disallows DSE to optimize MemorySSA during its
// traversal. Note that DSE optimizing MemorySSA may impact other passes
// downstream of the DSE invocation and can lead to issues not being
// reproducible in isolation (i.e. when MemorySSA is built from scratch). In
// those cases, the flag can be used to check if DSE's MemorySSA optimizations
// impact follow-up passes.
defm : BoolField<"dse-optimize-memoryssa", "true",
  "Allow DSE to optimize memory accesses">;
// TODO: remove this flag.
defm : BoolField<"enable-dse-initializes-attr-improvement", "true",
  "Enable the initializes attr improvement in DSE">;
defm : BoolField<"enable-dse-partial-overwrite-tracking", "true",
  "Enable partial-overwrite tracking in DSE">;
defm : BoolField<"enable-dse-partial-store-merging", "true",
  "Enable partial store merging in DSE">;

// DFAJumpThreading.cpp
defm : ValueField<"dfa-cost-threshold", "unsigned", "50",
  "Maximum cost accepted for the transformation">;
defm : BoolField<"dfa-early-exit-heuristic", "true",
  "Exit early if an unpredictable value come from the same loop">;
defm : BoolField<"dfa-jump-view-cfg-before", "false",
  "View the CFG before DFA Jump Threading">;
defm : ValueField<"dfa-max-cloned-rate", "double", "7.5",
  "Maximum cloned instructions rate accepted for the transformation">;
defm : ValueField<"dfa-max-num-paths", "unsigned", "200",
  "Max number of paths enumerated around a switch">;
defm : ValueField<"dfa-max-num-visited-paths", "unsigned", "2500",
  "Max number of blocks visited while enumerating paths around a switch">;
defm : ValueField<"dfa-max-out-use-blocks", "unsigned", "40",
  "Maximum unduplicated blocks with outer uses accepted for the transformation">;
defm : ValueField<"dfa-max-path-length", "unsigned", "20",
  "Max number of blocks searched to find a threading path">;

// EarlyCSE.cpp
defm : BoolField<"earlycse-debug-hash", "false",
  "Perform extra assertion checking to verify that SimpleValue's hash function is well-behaved w.r.t. its isEqual predicate">;
defm : ValueField<"earlycse-mssa-optimization-cap", "unsigned", "500",
  "Enable imprecision in EarlyCSE in pathological cases, in exchange for faster compile. Caps the MemorySSA clobbering calls">;

// ExpandMemCmp.cpp
defm : OptionalValueField<"max-loads-per-memcmp", "unsigned",
  "Set maximum number of loads used in expanded memcmp">;
defm : OptionalValueField<"max-loads-per-memcmp-opt-size", "unsigned",
  "Set maximum number of loads used in expanded memcmp for -Os/Oz">;
defm : OptionalValueField<"memcmp-num-loads-per-block", "unsigned",
  "The number of loads per basic block for inline expansion of memcmp">;

// Float2Int.cpp
// The largest integer type worth dealing with.
defm : ValueField<"float2int-max-integer-bw", "unsigned", "64",
  "Max integer bitwidth to consider in float2int">;

// GVN.cpp
defm : OptionalBoolField<"enable-gvn-memdep", "">;
defm : BoolField<"enable-gvn-memoryssa", "false", "">;
defm : BoolField<"enable-load-in-loop-pre", "true", "">;
defm : BoolField<"enable-load-pre", "true", "">;
defm : BoolField<"enable-scalar-pre", "true", "">;
defm : BoolField<"enable-split-backedge-in-load-pre", "false", "">;
// This is based on IsValueFullyAvailableInBlockNumSpeculationsMax stat.
defm : ValueField<"gvn-max-block-speculations", "uint32_t", "600",
  "Max number of blocks we're willing to speculate on (and recurse into) when deducing if a value is fully available or not in GVN">;
defm : ValueField<"gvn-max-num-deps", "uint32_t", "100",
  "Max number of dependences to attempt Load PRE">;
defm : ValueField<"gvn-max-num-insns", "uint32_t", "100",
  "Max number of instructions to scan in each basic block in GVN">;
defm : ValueField<"gvn-max-num-reaching-blocks", "uint32_t", "200",
  "Max number of blocks scanned per load in the MemorySSA reaching-value analysis">;
defm : ValueField<"gvn-max-num-visited-insts", "uint32_t", "100",
  "Max number of visited instructions when trying to find dominating value of select dependency">;
defm : ValueField<"gvn-scan-users-limit", "unsigned", "100",
  "The number of memory accesses to scan in a block in reaching memory values analysis">;

// IndVarSimplify.cpp
defm : BoolField<"disable-lftr", "false",
  "Disable Linear Function Test Replace optimization">;
defm : BoolField<"indvars-post-increment-ranges", "true",
  "Use post increment control-dependent ranges in IndVarSimplify">;
defm : BoolField<"indvars-predicate-loop-traps", "true",
  "Predicate conditions that trap in loops with only local writes">;
defm : BoolField<"indvars-predicate-loops", "true",
  "Predicate conditions in read only loops">;
defm : BoolField<"indvars-widen-indvars", "true",
  "Allow widening of indvars to eliminate s/zext">;
defm : EnumField<"replexitval", "ReplaceExitVal", "OnlyCheapRepl",
  "never,cheap,unusedindvarinloop,noharduse,always",
  ["NeverRepl", "OnlyCheapRepl", "UnusedIndVarInLoop", "NoHardUse", "AlwaysRepl"],
  "Choose the strategy to replace exit value in IndVarSimplify">;

// JumpTableToSwitch.cpp
// TODO: Consider adding a cost model for profitability analysis of this
// transformation. Currently we replace a jump table with a switch if all the
// functions in the jump table are smaller than the provided threshold.
defm : ValueField<"jump-table-to-switch-function-size-threshold", "unsigned", "50",
  "Only split jump tables containing functions whose sizes are less or equal than this threshold">;
defm : ValueField<"jump-table-to-switch-size-threshold", "unsigned", "10",
  "Only split jump tables with size less or equal than JumpTableSizeThreshold">;

// JumpThreading.cpp
defm : BoolField<"jump-threading-across-loop-headers", "false",
  "Allow JumpThreading to thread across loop headers, for testing">;
defm : ValueField<"jump-threading-implication-search-threshold", "unsigned", "3",
  "The number of predecessors to search for a stronger condition to use to thread over a weaker condition">;
defm : ValueField<"jump-threading-phi-threshold", "unsigned", "76",
  "Max PHIs in BB to duplicate for jump threading">;
defm : OptionalValueField<"jump-threading-threshold", "unsigned",
  "Max block size to duplicate for jump threading">;

// LICM.cpp
// Memory promotion is enabled by default.
defm : BoolField<"disable-licm-promotion", "false",
  "Disable memory promotion in LICM pass">;
defm : ValueField<"licm-max-num-fp-reassociations", "unsigned", "5U",
  "Set upper limit for the number of transformations performed during a single round of hoisting the reassociated expressions">;
defm : ValueField<"licm-max-num-int-reassociations", "unsigned", "5U",
  "Set upper limit for the number of transformations performed during a single round of hoisting the reassociated expressions">;
defm : ValueField<"licm-max-num-uses-traversed", "uint32_t", "8",
  "Max num uses visited for identifying load invariance in loop using invariant start">;
// Experimentally, memory promotion carries less importance than sinking and
// hoisting. Limit when we do promotion when using MemorySSA, in order to save
// compile time.
defm : ValueField<"licm-mssa-max-acc-promotion", "unsigned", "250",
  "[LICM & MemorySSA] When MSSA in LICM is disabled, this has no effect. When MSSA in LICM is enabled, then this is the maximum number of accesses allowed to be present in a loop in order to enable memory promotion">;
// Experimental option to allow imprecision in LICM in pathological cases, in
// exchange for faster compile. This is to be removed if MemorySSA starts to
// address the same issue. LICM calls MemorySSAWalker's
// getClobberingMemoryAccess, up to the value of the Cap, getting perfect
// accuracy. Afterwards, LICM will call into MemorySSA's getDefiningAccess,
// which may not be precise, since optimizeUses is capped. The result is
// correct, but we may not get as "far up" as possible to get which access is
// clobbering the one queried.
defm : ValueField<"licm-mssa-optimization-cap", "unsigned", "100",
  "Enable imprecision in LICM in pathological cases, in exchange for faster compile. Caps the MemorySSA clobbering calls">;

// LoopDataPrefetch.cpp
// By default, we limit this to creating 16 PHIs (which is a little over half of
// the allocatable register set).
defm : OptionalBoolField<"loop-prefetch-writes",
  "Prefetch write addresses">;
defm : OptionalValueField<"max-prefetch-iters-ahead", "unsigned",
  "Max number of iterations to prefetch ahead">;
defm : OptionalValueField<"min-prefetch-stride", "unsigned",
  "Min stride to add prefetches">;
defm : OptionalValueField<"prefetch-distance", "unsigned",
  "Number of instructions to prefetch ahead">;

// LoopDeletion.cpp
defm : BoolField<"loop-deletion-enable-symbolic-execution", "true",
  "Break backedge through symbolic execution of 1st iteration attempting to prove that the backedge is never taken">;

// LoopDistribute.cpp
defm : BoolField<"enable-loop-distribute", "false",
  "Enable the new, experimental LoopDistribution Pass">;
defm : BoolField<"loop-distribute-non-if-convertible", "false",
  "Whether to distribute into a loop that may not be if-convertible by the loop vectorizer">;
defm : ValueField<"loop-distribute-scev-check-threshold", "unsigned", "8",
  "The maximum number of SCEV checks allowed for Loop Distribution">;
defm : ValueField<"loop-distribute-scev-check-threshold-with-pragma", "unsigned", "128",
  "The maximum number of SCEV checks allowed for Loop Distribution for loop marked with #pragma clang loop distribute(enable)">;
defm : BoolField<"loop-distribute-verify", "false",
  "Turn on DominatorTree and LoopInfo verification after Loop Distribution">;

// LoopIdiomRecognize.cpp
defm : EnumField<"loop-idiom-crc-strategy", "CRCStrategyKind", "CRCStrategyKind::Auto",
  "disable,auto,table,clmul",
  ["CRCStrategyKind::Disable", "CRCStrategyKind::Auto", "CRCStrategyKind::Table", "CRCStrategyKind::Clmul"],
  "Preferred strategy for optimizing CRC loops">;
defm : BoolField<"loop-idiom-force-memset-pattern-intrinsic", "false",
  "Use memset.pattern intrinsic whenever possible">;
defm : BoolField<"use-lir-code-size-heurs", "true",
  "Use loop idiom recognition code size heuristics when compiling with -Os/-Oz">;

// LoopInterchange.cpp
// Maximum loop depth supported.
defm : ValueField<"loop-interchange-max-loop-nest-depth", "unsigned", "10",
  "Maximum depth of loop nest considered for the transform">;
defm : ValueField<"loop-interchange-max-mem-instr-ratio", "unsigned", "4",
  "Maximum number of load/store instructions squared in relation to the total number of instructions. Higher value may lead to more interchanges at the cost of compile-time">;
// Minimum loop depth supported.
defm : ValueField<"loop-interchange-min-loop-nest-depth", "unsigned", "2",
  "Minimum depth of loop nest considered for the transform">;
defm : EnumListField<"loop-interchange-profitabilities", "LoopInterchangeRule",
  "cache,instorder,vectorize,ignore",
  ["LoopInterchangeRule::PerLoopCacheAnalysis", "LoopInterchangeRule::PerInstrOrderCost", "LoopInterchangeRule::ForVectorization", "LoopInterchangeRule::Ignore"],
  "List of profitability heuristics to be used. They are applied in the given order">;
// Support for the inner-loop reduction pattern.
defm : BoolField<"loop-interchange-reduction-to-mem", "false",
  "Support for the inner-loop reduction pattern">;
defm : ValueField<"loop-interchange-threshold", "int", "0",
  "Interchange if you gain more than this number">;

// LoopLoadElimination.cpp
defm : ValueField<"loop-load-elimination-scev-check-threshold", "unsigned", "8",
  "The maximum number of SCEV checks allowed for Loop Load Elimination">;
defm : ValueField<"runtime-check-per-loop-load-elim", "unsigned", "1",
  "Max number of memchecks allowed per eliminated load on average">;

// LoopRotation.cpp
// Experimentally allow loop header duplication. This should allow for better
// optimization at Oz, since loop-idiom recognition can then recognize things
// like memcpy. If this ends up being useful for many targets, we should drop
// this flag and make a code generation option that can be controlled
// independent of the opt level and exposed through the frontend.
defm : BoolField<"enable-loop-header-duplication-at-minsize", "false",
  "Enable loop header duplication even for minsize">;
defm : ValueField<"rotation-max-header-size", "unsigned", "16",
  "The default maximum header size for automatic loop rotation">;
defm : BoolField<"rotation-prepare-for-lto", "false",
  "Run loop-rotation in the prepare-for-lto stage. This option should be used for testing only">;

// LoopSimplifyCFG.cpp
defm : BoolField<"enable-loop-simplifycfg-term-folding", "true", "">;

// LoopSink.cpp
defm : ValueField<"max-uses-for-sinking", "unsigned", "30",
  "Do not sink instructions that have too many uses">;
defm : ValueField<"sink-freq-percent-threshold", "unsigned", "90",
  "Do not sink instructions that require cloning unless they execute less than this percent of the time">;

// LoopStrengthReduce.cpp
// Cleanup congruent phis after LSR phi expansion.
defm : BoolField<"enable-lsr-phielim", "true",
  "Enable LSR phi elimination">;
defm : ValueField<"lsr-complexity-limit", "unsigned", "std::numeric_limits<uint16_t>::max()",
  "LSR search space complexity limit">;
defm : BoolField<"lsr-drop-scaled-reg-for-vscale", "true",
  "Avoid using scaled registers with vscale-relative addressing">;
defm : OptionalBoolField<"lsr-drop-solution",
  "Attempt to drop solution if it is less profitable">;
defm : BoolField<"lsr-enable-vscale-immediates", "true",
  "Enable analysis of vscale-relative immediates in LSR">;
// Flag to choose how to narrow complex lsr solution.
defm : BoolField<"lsr-exp-narrow", "false",
  "Narrow LSR complex solution using expectation of registers number">;
// Flag to narrow search space by filtering non-optimal formulae with the same
// ScaledReg and Scale.
defm : BoolField<"lsr-filter-same-scaled-reg", "true",
  "Narrow LSR search space by filtering non-optimal formulae with the same ScaledReg and Scale">;
// The flag adds instruction count to solutions cost comparison.
defm : OptionalBoolField<"lsr-insns-cost",
  "Add instruction count to a LSR cost model">;
defm : OptionalEnumField<"lsr-preferred-addressing-mode", "TargetTransformInfo::AddressingModeKind",
  "none,preindexed,postindexed,all",
  ["TargetTransformInfo::AMK_None", "TargetTransformInfo::AMK_PreIndexed", "TargetTransformInfo::AMK_PostIndexed", "TargetTransformInfo::AMK_All"],
  "A flag that overrides the target's preferred addressing mode">;
defm : ValueField<"lsr-setupcost-depth-limit", "unsigned", "7",
  "The limit on recursion depth for LSRs setup cost">;
// Stress test IV chain generation.
let Condition = AssertsOnly in
defm : BoolField<"stress-ivchain", "false",
  "Stress test LSR IV chains">;

// LoopUnrollPass.cpp
defm : ValueField<"flat-loop-tripcount-threshold", "unsigned", "5",
  "If the runtime tripcount for the loop is lower than the threshold, the loop is considered as flat and will be less aggressively unrolled">;
defm : BoolField<"forget-scev-loop-unroll", "false",
  "Forget everything in SCEV when doing LoopUnroll, instead of just the current top-most loop. This is sometimes preferred to reduce compile time">;
defm : ValueField<"pragma-unroll-full-max-iterations", "unsigned", "1'000'000",
  "Maximum allowed iterations to unroll under pragma unroll full">;
defm : ValueField<"pragma-unroll-threshold", "unsigned", "16 * 1024",
  "Unrolled size limit for loops with unroll metadata (full, enable, or count)">;
defm : OptionalBoolField<"unroll-allow-partial",
  "Allows loops to be partially unrolled until -unroll-threshold loop size is reached">;
defm : OptionalBoolField<"unroll-allow-remainder",
  "Allow generation of a loop remainder (extra iterations) when unrolling a loop">;
defm : OptionalValueField<"unroll-count", "unsigned",
  "Use this unroll count for all loops including those with unroll_count pragma values, for testing purposes">;
defm : OptionalValueField<"unroll-full-max-count", "unsigned",
  "Set the max unroll count for full unrolling, for testing purposes">;
defm : OptionalValueField<"unroll-max-count", "unsigned",
  "Set the max unroll count for partial and runtime unrolling, fortesting purposes">;
defm : OptionalValueField<"unroll-max-iteration-count-to-analyze", "unsigned",
  "Don't allow loop unrolling to simulate more than this number of iterations when checking full unroll profitability">;
defm : ValueField<"unroll-max-nest-loops", "unsigned", "128",
  "Do not runtime-unroll, partially unroll, or peel a loop whose outermost nest contains more than this many loops (0 = no limit)">;
defm : OptionalValueField<"unroll-max-percent-threshold-boost", "unsigned",
  "The maximum 'boost' (represented as a percentage >= 100) applied to the threshold when aggressively unrolling a loop due to the dynamic cost savings. If completely unrolling a loop will reduce the total runtime from X to Y, we boost the loop unroll threshold to DefaultThreshold*std::min(MaxPercentThresholdBoost, X/Y). This limit avoids excessive code bloat">;
defm : OptionalValueField<"unroll-max-upperbound", "unsigned",
  "The max of trip count upper bound that is considered in unrolling">;
defm : ValueField<"unroll-optsize-threshold", "unsigned", "0",
  "The cost threshold for loop unrolling when optimizing for size">;
defm : OptionalValueField<"unroll-partial-threshold", "unsigned",
  "The cost threshold for partial loop unrolling">;
defm : OptionalBoolField<"unroll-remainder",
  "Allow the loop remainder to be unrolled">;
// This option isn't ever intended to be enabled, it serves to allow experiments
// to check the assumptions about when this kind of revisit is necessary.
defm : BoolField<"unroll-revisit-child-loops", "false",
  "Enqueue and re-visit child loops in the loop PM after unrolling. This shouldn't typically be needed as child loops (or their clones) were already visited">;
defm : OptionalBoolField<"unroll-runtime",
  "Unroll loops with run-time trip counts">;
defm : OptionalValueField<"unroll-threshold", "unsigned",
  "The cost threshold for loop unrolling">;
defm : ValueField<"unroll-threshold-aggressive", "unsigned", "300",
  "Threshold (max size of unrolled loop) to use in aggressive (O3) optimizations">;
defm : ValueField<"unroll-threshold-default", "unsigned", "150",
  "Default threshold (max size of unrolled loop), used in all but O3 optimizations">;

// LowerExpectIntrinsic.cpp
// WARNING: these values are internal implementation detail of the pass. They
// should not be exposed to the outside of the pass, front-end codegen should
// emit @llvm.expect intrinsics instead of using these weights directly.
// Transforms should use TargetTransformInfo's getPredictableBranchThreshold().
defm : ValueField<"likely-branch-weight", "uint32_t", "2000",
  "Weight of the branch likely to be taken">;
defm : ValueField<"unlikely-branch-weight", "uint32_t", "1",
  "Weight of the branch unlikely to be taken">;

// Reassociate.cpp
defm : BoolField<"reassociate-use-cse-local", "true",
  "Only reorder expressions within a basic block when exposing CSE opportunities">;

// SeparateConstOffsetFromGEP.cpp
defm : BoolField<"disable-separate-const-offset-from-gep", "false",
  "Do not separate the constant offset from a GEP instruction">;
// Setting this flag may emit false positives when the input module already
// contains dead instructions. Therefore, we set it only in unit tests that are
// free of dead code.
defm : BoolField<"reassociate-geps-verify-no-dead-code", "false",
  "Verify this pass produces no dead code">;

// SimpleLoopUnswitch.cpp
defm : BoolField<"enable-nontrivial-unswitch", "false",
  "Forcibly enables non-trivial loop unswitching rather than following the configuration passed into the pass">;
defm : BoolField<"enable-unswitch-cost-multiplier", "true",
  "Enable unswitch cost multiplier that prohibits exponential explosion in nontrivial unswitch">;
defm : BoolField<"freeze-loop-unswitch-cond", "true",
  "If enabled, the freeze instruction will be added to condition of loop unswitch to prevent miscompilation">;
defm : BoolField<"simple-loop-unswitch-drop-non-trivial-implicit-null-checks", "false",
  "If enabled, drop make.implicit metadata in unswitched implicit null checks to save time analyzing if we can keep it">;
defm : BoolField<"simple-loop-unswitch-estimate-profile", "true", "">;
defm : BoolField<"simple-loop-unswitch-guards", "true",
  "If enabled, simple loop unswitching will also consider llvm.experimental.guard intrinsics as unswitch candidates">;
defm : ValueField<"simple-loop-unswitch-inject-invariant-condition-hotness-threshold", "unsigned", "16",
  "Only try to inject loop invariant conditions and unswitch on them to eliminate branches that are not-taken 1/<this option> times or less">;
defm : BoolField<"simple-loop-unswitch-inject-invariant-conditions", "true",
  "Whether we should inject new invariants and unswitch them to eliminate some existing (non-invariant) conditions">;
defm : ValueField<"simple-loop-unswitch-memoryssa-threshold", "unsigned", "100",
  "Max number of memory uses to explore during partial unswitching analysis">;
defm : ValueField<"unswitch-num-initial-unscaled-candidates", "int", "8",
  "Number of unswitch candidates that are ignored when calculating cost multiplier">;
defm : ValueField<"unswitch-parent-blocks-div", "int", "8",
  "Outer loop size divisor for cost multiplier">;
defm : ValueField<"unswitch-siblings-toplevel-div", "int", "2",
  "Toplevel siblings divisor for cost multiplier">;
defm : ValueField<"unswitch-threshold", "int", "50",
  "The cost threshold for unswitching a loop">;

// SimplifyCFGPass.cpp
defm : OptionalValueField<"bonus-inst-threshold", "unsigned",
  "Control the number of bonus instructions">;
defm : OptionalBoolField<"forward-switch-cond",
  "Forward switch condition to phi ops">;
defm : OptionalBoolField<"hoist-common-insts",
  "hoist common instructions">;
defm : OptionalBoolField<"hoist-loads-stores-with-cond-faulting",
  "Hoist loads/stores if the target supports conditional faulting">;
defm : OptionalBoolField<"keep-loops",
  "Preserve canonical loop structure">;
defm : OptionalBoolField<"sink-common-insts",
  "Sink common instructions">;
defm : OptionalBoolField<"speculate-unpredictables",
  "Speculate unpredictable branches">;
defm : OptionalBoolField<"switch-range-to-icmp",
  "Convert switches into an integer range comparison">;
defm : OptionalBoolField<"switch-to-lookup",
  "Convert switches to lookup tables">;

// SROA.cpp
// Disable running mem2reg during SROA in order to test or debug SROA.
defm : BoolField<"sroa-skip-mem2reg", "false", "">;

// TailRecursionElimination.cpp
defm : BoolField<"disable-tail-call-elim-for-cold-calls", "false",
  "Disable tail call elimination and optimization for cold calls or in cold functions">;
defm : BoolField<"tre-disable-entrycount-recompute", "false",
  "Force disabling recomputing of function entry count, on successful tail recursion elimination">;
