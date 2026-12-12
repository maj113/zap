//===----------------------------------------------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

include "llvm/Option/LibraryOptions.td"

def AArch64Options : OptionsStruct<prefix = "aarch64-">;

// AArch64FrameLowering.cpp
defm : BoolField<"homogeneous-prolog-epilog", "false",
  "Emit homogeneous prologue and epilogue for the size optimization (default = off)">;

// AArch64TargetMachine.cpp
// FIXME: Unify control over GlobalMerge.
defm : OptionalBoolField<"aarch64-enable-global-merge",
  "Enable the global merge pass">;
