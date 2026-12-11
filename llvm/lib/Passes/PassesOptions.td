//===----------------------------------------------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

include "llvm/Option/LibraryOptions.td"

def PassesOptions : OptionsStruct;

// PassBuilderPipelines.cpp
defm : BoolField<"disable-preinline", "false",
  "Disable pre-instrumentation inliner">;
defm : BoolField<"eagerly-invalidate-analyses", "true",
  "Eagerly invalidate more analyses in default pipelines">;
defm : BoolField<"enable-chr", "true",
  "Enable control height reduction optimization (CHR)">;
defm : BoolField<"enable-constraint-elimination", "true",
  "Enable pass to eliminate conditions based on linear constraints">;
defm : BoolField<"enable-dfa-jump-thread", "true",
  "Enable DFA jump threading">;
defm : BoolField<"enable-global-analyses", "true",
  "Enable inter-procedural analyses">;
defm : BoolField<"enable-jump-table-to-switch", "true",
  "Enable JumpTableToSwitch pass (default = true)">;
defm : BoolField<"enable-loopinterchange", "true",
  "Enable the LoopInterchange Pass">;
defm : BoolField<"enable-mergeicmps", "true",
  "Enable MergeICmps pass in the optimization pipeline">;
defm : BoolField<"enable-npm-pgo-inline-deferral", "true",
  "Enable inline deferral during PGO">;
defm : BoolField<"enable-post-pgo-loop-rotation", "true",
  "Run the loop rotation transformation after PGO instrumentation">;
defm : BoolField<"mandatory-inlining-first", "false",
  "Perform mandatory inlinings module-wide, before performing inlining">;
defm : ValueField<"preinline-threshold", "int", "75",
  "Control the amount of inlining in pre-instrumentation inliner (default = 75)">;
