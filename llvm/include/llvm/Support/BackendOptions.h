//===----------------------------------------------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// The backend options a build sets by name (clang -mllvm, lld -mllvm and
// /mllvm:): one process-wide struct with constant defaults and no static
// registration. Every other former cl::opt is a constant in its library.
//
//===----------------------------------------------------------------------===//

#ifndef LLVM_SUPPORT_BACKENDOPTIONS_H
#define LLVM_SUPPORT_BACKENDOPTIONS_H

#include "llvm/ADT/ArrayRef.h"
#include "llvm/ADT/BoolOrDefault.h"
#include "llvm/ADT/StringRef.h"
#include "llvm/Support/Compiler.h"

namespace llvm {

class Error;

enum class RunOutliner {
  TargetDefault,
  AlwaysOutline,
  OptimisticPGO,
  ConservativePGO,
  NeverOutline
};

struct BackendOptions {
  // -enable-machine-outliner[=always|optimistic-pgo|conservative-pgo|never]
  RunOutliner EnableMachineOutliner = RunOutliner::TargetDefault;
  // -machine-outliner-reruns=<n>: runs of the outliner after the first.
  unsigned MachineOutlinerReruns = 0;
  // -enable-shrink-wrap[=<bool>]
  BoolOrDefault EnableShrinkWrap = BoolOrDefault::Default;
  // -align-loops=<n>: the loop alignment of lld's LTO code generation.
  unsigned AlignLoops = 0;
  // -enable-ipra[=<bool>]: interprocedural register allocation.
  BoolOrDefault EnableIPRA = BoolOrDefault::Default;
  // -machine-codegen-threads=<n>: run the machine passes up to the machine
  // outliner on n threads with the serial output (0: TargetOptions'
  // MachineCodeGenThreads, which lld sets from --lto-cg-threads).
  unsigned MachineCodeGenThreads = 0;
  // -x86-internal-cc: the internal call contract for functions only called
  // directly from their module, on x86-64 Windows.
  bool X86InternalCC = false;
  // -x86-ipra-nocsr=<bool>: under IPRA, local functions may skip callee-saved
  // registers; false keeps IPRA to register masks.
  bool X86IPRANoCSR = true;
  // -x86-function-alignment=<n>: preferred alignment in bytes of functions
  // not optimised for size.
  unsigned X86FunctionAlignment = 16;
  // -x86-minsize-jump-table-entries=<n>: minimum cases of a jump table in a
  // minsize function (0: the generic minimum).
  unsigned X86MinSizeJumpTableEntries = 0;
  // -x86-vex-only-callees[=<bool>]: no vzeroupper before a direct call to a
  // function that only runs VEX-encoded code (Default: -x86-internal-cc).
  BoolOrDefault X86VexOnlyCallees = BoolOrDefault::Default;
  // -x86-vex-only-symbols=<a,b,...>: external routines that only run
  // VEX-encoded code and leave the upper YMM state unchanged; repeated
  // occurrences append. Comma-separated.
  StringRef X86VexOnlySymbols;
  // -homogeneous-prolog-epilog: AArch64 frame helpers in minsize functions.
  bool HomogeneousPrologEpilog = false;
  // -aarch64-outliner-ipra-regsave=<bool>: with IPRA, the machine outliner
  // saves LR only in a register the function already writes.
  bool AArch64OutlinerIPRARegSave = true;
  // -aarch64-ipra-nocsr=<bool>: as -x86-ipra-nocsr.
  bool AArch64IPRANoCSR = true;
  // -debug-buffer-size=<n>: with assertions, buffer the last n characters of
  // the -debug output until the program ends (0: print it at once).
  unsigned DebugBufferSize = 0;
};

LLVM_ABI extern BackendOptions BackendOpts;

// Parses the option Args[0] spells into BackendOpts. An option that takes a
// value and is given without '=' takes Args[1]. Sets Consumed to the number
// of arguments used, or 0 if Args[0] names no backend option.
LLVM_ABI Error parseBackendOption(ArrayRef<const char *> Args,
                                  unsigned &Consumed);

} // namespace llvm

#endif // LLVM_SUPPORT_BACKENDOPTIONS_H
