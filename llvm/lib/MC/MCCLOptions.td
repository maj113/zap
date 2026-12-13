//===----------------------------------------------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

include "llvm/Option/LibraryOptions.td"

def MCCLOptions : OptionsStruct;

defm : ValueField<"asm-macro-max-nesting-depth", "unsigned", "100",
  "The maximum nesting depth allowed for assembly macros">;
defm : DefaultOnOffField<"dwarf-extended-loc",
  "Disable emission of the extended flags in .loc directives">;
defm : OptionalBoolField<"use-leb128-directives",
  "Disable the usage of LEB128 directives, and generate .byte instead">;
