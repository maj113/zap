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
defm : ValueField<"preinline-threshold", "int", "75",
  "Control the amount of inlining in pre-instrumentation inliner (default = 75)">;
