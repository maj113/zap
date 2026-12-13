//===----------------------------------------------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

include "llvm/Option/LibraryOptions.td"

def ScalarOptions : OptionsStruct;

// CallSiteSplitting.cpp
// Only allow instructions before a call, if their CodeSize cost is below
// DuplicationThreshold. Those instructions need to be duplicated in all split
// blocks.
defm : ValueField<"callsite-splitting-duplication-threshold", "unsigned", "5",
  "Only allow instructions before a call, if their cost is below DuplicationThreshold">;

// ConstantHoisting.cpp
defm : ValueField<"consthoist-min-num-to-rebase", "unsigned", "0",
  "Do not rebase if number of dependent constants of a Base is less than this number">;

// ConstraintElimination.cpp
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

// DFAJumpThreading.cpp
defm : ValueField<"dfa-cost-threshold", "unsigned", "50",
  "Maximum cost accepted for the transformation">;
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
defm : ValueField<"earlycse-mssa-optimization-cap", "unsigned", "500",
  "Enable imprecision in EarlyCSE in pathological cases, in exchange for faster compile. Caps the MemorySSA clobbering calls">;

// Float2Int.cpp
// The largest integer type worth dealing with.
defm : ValueField<"float2int-max-integer-bw", "unsigned", "64",
  "Max integer bitwidth to consider in float2int">;

// GVN.cpp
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

// JumpTableToSwitch.cpp
// TODO: Consider adding a cost model for profitability analysis of this
// transformation. Currently we replace a jump table with a switch if all the
// functions in the jump table are smaller than the provided threshold.
defm : ValueField<"jump-table-to-switch-function-size-threshold", "unsigned", "50",
  "Only split jump tables containing functions whose sizes are less or equal than this threshold">;
defm : ValueField<"jump-table-to-switch-size-threshold", "unsigned", "10",
  "Only split jump tables with size less or equal than JumpTableSizeThreshold">;

// JumpThreading.cpp
defm : ValueField<"jump-threading-implication-search-threshold", "unsigned", "3",
  "The number of predecessors to search for a stronger condition to use to thread over a weaker condition">;
defm : ValueField<"jump-threading-phi-threshold", "unsigned", "76",
  "Max PHIs in BB to duplicate for jump threading">;

// LICM.cpp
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

// LoopDistribute.cpp
defm : ValueField<"loop-distribute-scev-check-threshold", "unsigned", "8",
  "The maximum number of SCEV checks allowed for Loop Distribution">;
defm : ValueField<"loop-distribute-scev-check-threshold-with-pragma", "unsigned", "128",
  "The maximum number of SCEV checks allowed for Loop Distribution for loop marked with #pragma clang loop distribute(enable)">;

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
defm : ValueField<"loop-interchange-threshold", "int", "0",
  "Interchange if you gain more than this number">;

// LoopLoadElimination.cpp
defm : ValueField<"loop-load-elimination-scev-check-threshold", "unsigned", "8",
  "The maximum number of SCEV checks allowed for Loop Load Elimination">;
defm : ValueField<"runtime-check-per-loop-load-elim", "unsigned", "1",
  "Max number of memchecks allowed per eliminated load on average">;

// LoopRotation.cpp
defm : ValueField<"rotation-max-header-size", "unsigned", "16",
  "The default maximum header size for automatic loop rotation">;

// LoopSink.cpp
defm : ValueField<"max-uses-for-sinking", "unsigned", "30",
  "Do not sink instructions that have too many uses">;
defm : ValueField<"sink-freq-percent-threshold", "unsigned", "90",
  "Do not sink instructions that require cloning unless they execute less than this percent of the time">;

// LoopStrengthReduce.cpp
defm : ValueField<"lsr-complexity-limit", "unsigned", "std::numeric_limits<uint16_t>::max()",
  "LSR search space complexity limit">;
defm : OptionalEnumField<"lsr-preferred-addressing-mode", "TargetTransformInfo::AddressingModeKind",
  "none,preindexed,postindexed,all",
  ["TargetTransformInfo::AMK_None", "TargetTransformInfo::AMK_PreIndexed", "TargetTransformInfo::AMK_PostIndexed", "TargetTransformInfo::AMK_All"],
  "A flag that overrides the target's preferred addressing mode">;
defm : ValueField<"lsr-setupcost-depth-limit", "unsigned", "7",
  "The limit on recursion depth for LSRs setup cost">;
// Stress test IV chain generation.
let Condition = AssertsOnly in

// LoopUnrollPass.cpp
defm : ValueField<"flat-loop-tripcount-threshold", "unsigned", "5",
  "If the runtime tripcount for the loop is lower than the threshold, the loop is considered as flat and will be less aggressively unrolled">;
defm : ValueField<"pragma-unroll-full-max-iterations", "unsigned", "1'000'000",
  "Maximum allowed iterations to unroll under pragma unroll full">;
defm : ValueField<"pragma-unroll-threshold", "unsigned", "16 * 1024",
  "Unrolled size limit for loops with unroll metadata (full, enable, or count)">;
defm : ValueField<"unroll-max-nest-loops", "unsigned", "128",
  "Do not runtime-unroll, partially unroll, or peel a loop whose outermost nest contains more than this many loops (0 = no limit)">;
defm : ValueField<"unroll-optsize-threshold", "unsigned", "0",
  "The cost threshold for loop unrolling when optimizing for size">;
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

// SimpleLoopUnswitch.cpp
defm : ValueField<"simple-loop-unswitch-inject-invariant-condition-hotness-threshold", "unsigned", "16",
  "Only try to inject loop invariant conditions and unswitch on them to eliminate branches that are not-taken 1/<this option> times or less">;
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
