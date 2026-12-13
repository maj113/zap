//===----------------------------------------------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

include "llvm/Option/LibraryOptions.td"

def VectorizeOptions : OptionsStruct;

// LoopVectorizationPlanner.cpp
defm : ValueField<"scalable-epilogue-vf-cost-scale-factor", "float", "2.0f",
  "Scale the cost of scalable epilogue VFs by this factor">;

// LoopVectorize.cpp
defm : ValueField<"low-trip-count-loop-body-size-limit", "unsigned", "20",
  "Minimum number of instructions to vectorize loops with trip counts below tail folding threshold">;
defm : ValueField<"max-nested-scalar-reduction-interleave", "unsigned", "2",
  "The maximum interleave count to use when interleaving a scalar reduction in a nested loop">;
defm : ValueField<"pragma-vectorize-scev-check-threshold", "unsigned", "128",
  "The maximum number of SCEV checks allowed with a vectorize(enable) pragma">;
defm : ValueField<"small-loop-cost", "unsigned", "20",
  "The cost of a loop that is considered 'small' by the interleaver">;
// The number of stores in a loop that are allowed to need predication.
defm : ValueField<"vectorize-num-stores-pred", "unsigned", "1",
  "Max number of stores to be predicated behind an if">;
// TODO: Move size-based thresholds out of legality checking, make cost based
// decisions instead of hard thresholds.
defm : ValueField<"vectorize-scev-check-threshold", "unsigned", "16",
  "The maximum number of SCEV checks allowed">;
// Loops with a known constant trip count below this number are vectorized only
// if no scalar epilogue is required.
defm : ValueField<"vectorizer-min-trip-count", "unsigned", "16",
  "Loops with a constant trip count that is smaller than this value are vectorized only if no scalar epilogue is required">;
let Condition = AssertsOnly in {
}
defm : BoolField<"vplan-verify-each", "VPlanVerifyEachDefault",
  "Verify VPlans after VPlan transforms">;

// SLPVectorizer.cpp
defm : ValueField<"slp-cost-loop-trip-count", "unsigned", "2",
  "Loop trip count, considered by the cost model during modeling (0=loops are ignored and considered flat code)">;
// The maximum depth that the look-ahead score heuristic will explore. The
// higher this value, the higher the compilation time overhead.
defm : ValueField<"slp-max-look-ahead-depth", "int", "2",
  "The maximum look-ahead depth for operand reordering scores">;
// The maximum depth that the look-ahead score heuristic will explore when it
// probing among candidates for vectorization tree roots. The higher this value,
// the higher the compilation time overhead but unlike similar limit for
// operands ordering this is less frequently used, hence impact of higher value
// is less noticeable.
defm : ValueField<"slp-max-root-look-ahead-depth", "int", "2",
  "The maximum look-ahead depth for searching best rooting option">;
// Maximum number of runtime alias checks (one per pair of base objects) that
// may guard a single versioned region.
defm : ValueField<"slp-max-runtime-alias-checks", "unsigned", "8",
  "The maximum number of runtime alias checks generated to guard a single SLP-vectorized region">;
defm : ValueField<"slp-max-stride", "unsigned", "8",
  "The maximum stride, considered to be profitable">;
defm : ValueField<"slp-min-strided-loads", "unsigned", "2",
  "The minimum number of loads, which should be considered strided, if the stride is > 1 or is runtime value">;
defm : ValueField<"slp-min-strided-stores", "unsigned", "2",
  "The minimum number of stores, which should be considered strided, if the stride is > 1 or is runtime value">;
defm : ValueField<"slp-min-tree-size", "unsigned", "3",
  "Only vectorize small trees if they are fully vectorizable">;
defm : ValueField<"slp-phi-list-budget", "unsigned", "1024",
  "Maximum size of the phi list to be vectorized">;
defm : ValueField<"slp-phi-vectorization-budget", "unsigned", "1024",
  "Do not vectorize a bundle of PHI nodes if the product of the bundle size and the number of incoming values exceeds this value, to limit the compile time spent on wide PHIs">;
// The family-realigned seed already groups the vectorizable columns; the
// VLOperands polish on top is quadratic in the column count, so past this many
// columns keep the seed instead.
defm : ValueField<"slp-reassociate-reorder-limit", "unsigned", "32",
  "Max flattened operand columns for which associative-chain reordering runs the full operand reorder">;
defm : ValueField<"slp-recursion-max-depth", "unsigned", "12",
  "Limit the recursion depth when building a vectorizable tree">;
defm : ValueField<"slp-reduction-budget", "unsigned", "65536",
  "Limit the number of scalars in the rejected trees of the same reduction">;
defm : BoolField<"slp-revec", "false",
  "Enable vectorization for wider vector utilization">;
// The runtime checks and the guard branch execute on both the vector and the
// scalar fallback path, so they add overhead to the scalar code.
defm : ValueField<"slp-runtime-alias-checks-max-scalar-cost-percent", "unsigned", "25",
  "Maximum SLP runtime alias check cost, as a percentage of the guarded scalar region cost, before versioning is rejected to avoid pessimizing the scalar fallback path">;
// Limits the size of scheduling regions in a block. It avoid long compile times
// for _very_ large blocks where vector instructions are spread over a wide
// range. This limit is way higher than needed by real-world functions.
defm : ValueField<"slp-schedule-budget", "int", "200000",
  "Limit the size of the SLP scheduling region per block">;
// The scalar loop left by the loop vectorizer runs only a few iterations or the
// ranges its runtime checks found overlapping, where the checks executed on
// each iteration are unlikely to pay off, so they get a tighter bound.
defm : ValueField<"slp-vec-loop-rt-checks-cost-percent", "unsigned", "10",
  "Maximum SLP runtime alias check cost, as a percentage of the guarded scalar region cost, for blocks of loops already vectorized by the loop vectorizer">;
defm : BoolField<"slp-vectorize-non-power-of-2", "false",
  "Try to vectorize with non-power-of-2 number of elements">;

// VectorCombine.cpp
defm : ValueField<"vector-combine-max-scan-instrs", "unsigned", "30",
  "Max number of instructions to scan for vector combining">;
