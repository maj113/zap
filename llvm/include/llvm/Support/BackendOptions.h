//===----------------------------------------------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// The backend options a build sets by name (clang -mllvm, lld -mllvm, /mllvm:
// and -plugin-opt=-): one process-wide struct with constant defaults and no
// static registration. Every other former cl::opt is a constant in its
// library.
//
//===----------------------------------------------------------------------===//

#ifndef LLVM_SUPPORT_BACKENDOPTIONS_H
#define LLVM_SUPPORT_BACKENDOPTIONS_H

#include "llvm/ADT/ArrayRef.h"
#include "llvm/ADT/BoolOrDefault.h"
#include "llvm/ADT/StringRef.h"
#include "llvm/Support/Compiler.h"
#include "llvm/Support/Freestanding.h"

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
  /// The value of a numeric option nobody gave.
  static constexpr uint64_t NotGiven = ~uint64_t(0);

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
  // -verify-machineinstrs: run the machine verifier after every machine pass.
  bool VerifyMachineInstrs = false;
  // -verify-regalloc: verify the function at the greedy register allocator's
  // stages (before it, after each split and spill, before post-optimization).
  bool VerifyRegAlloc = false;

  // The options the clang driver passes for its own flags.
  // -limit-float-precision=<n> (-flimited-precision=): low-precision inline
  // sequences of some float libcalls (6, 8 or 12 bits; 0: none).
  unsigned LimitFloatPrecision = 0;
  // -x86-asm-syntax=<att|intel> (-masm=): the X86 assembly dialect, 0 for
  // AT&T and 1 for Intel.
  unsigned X86AsmSyntax = 0;
  // -aarch64-enable-global-merge[=<bool>] (-m[no-]global-merge).
  BoolOrDefault AArch64EnableGlobalMerge = BoolOrDefault::Default;
  // -aarch64-mark-bti-property (-mmark-bti-property): .note.gnu.property
  // with BTI in assembly files.
  bool AArch64MarkBTIProperty = false;
  // -runtime-counter-relocation[=<bool>] (continuous profile sync on ELF and
  // Windows): relocate the profile counters at run time.
  BoolOrDefault RuntimeCounterRelocation = BoolOrDefault::Default;
  // -disable-atexit-based-global-dtor-lowering (Mach-O kernel, kext and
  // freestanding code): keep @llvm.global_dtors instead of lowering it to
  // __cxa_atexit() calls.
  bool DisableAtexitBasedGlobalDtorLowering = false;
  // -x86-branches-within-32B-boundaries (-mbranches-within-32B-boundaries):
  // align fused and unconditional branches and conditional jumps to 32 bytes.
  bool X86BranchesWithin32BBoundaries = false;
  // -x86-align-branch-boundary=<n> (-malign-branch-boundary=), an unsigned;
  // NotGiven unless given.
  uint64_t X86AlignBranchBoundary = NotGiven;
  // -x86-align-branch=<type+type+...> (-malign-branch=): the branches to align;
  // a null data() unless given.
  StringRef X86AlignBranch;
  // -x86-pad-max-prefix-size=<n> (-mpad-max-prefix-size=), an unsigned;
  // NotGiven unless given.
  uint64_t X86PadMaxPrefixSize = NotGiven;
  // -pgo-instrument-cold-function-only and -pgo-function-entry-coverage
  // (-fprofile-generate-cold-function-coverage), and
  // -pgo-temporal-instrumentation (-ftemporal-profile).
  bool PGOInstrumentColdFunctionOnly = false;
  bool PGOFunctionEntryCoverage = false;
  bool PGOTemporalInstrumentation = false;

  // The options the clang driver passes to lld's LTO code generation
  // (-plugin-opt=..., which lld reads as -mllvm).
  // -mcpu=<cpu> (-plugin-opt=mcpu=): the CPU; "native" is the host's.
  StringRef CPU;
  // -function-sections[=<bool>], -data-sections[=<bool>],
  // -emulated-tls[=<bool>] and -enable-tlsdesc[=<bool>].
  BoolOrDefault FunctionSections = BoolOrDefault::Default;
  BoolOrDefault DataSections = BoolOrDefault::Default;
  BoolOrDefault EmulatedTLS = BoolOrDefault::Default;
  BoolOrDefault EnableTLSDESC = BoolOrDefault::Default;
  // -debugger-tune=<gdb|lldb|dbx|sce> (empty: the target's default).
  StringRef DebuggerTune;
  // -stack-size-section and -call-graph-section.
  bool StackSizeSection = false;
  bool CallGraphSection = false;
  // -vector-library=<none|Accelerate|Darwin_libsystem_m|LIBMVEC|MASSV|SVML|
  // sleefgnuabi|ArmPL|AMDLIBM> (empty: none).
  StringRef VectorLibrary;
  // -vectorize-loops[=<bool>] and -vectorize-slp[=<bool>] (-f[no-]vectorize,
  // -f[no-]slp-vectorize).
  bool VectorizeLoops = true;
  bool VectorizeSLP = true;
  // -crel and -implicit-mapsyms (-Wa,--crel, -Wa,-mmapsyms=implicit).
  bool Crel = false;
  bool ImplicitMapSyms = false;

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

/// Parses every option in Args (clang's -mllvm values, lld's -mllvm and
/// -plugin-opt=- values); an argument that names no backend option is an
/// error.
LLVM_ABI Error parseBackendOptions(ArrayRef<const char *> Args);

/// Restores the defaults, before the options of another compilation or link
/// in the same process are parsed.
LLVM_ABI void resetBackendOptions();

} // namespace llvm

#endif // LLVM_SUPPORT_BACKENDOPTIONS_H
