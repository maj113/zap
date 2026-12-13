//===-- llvm/Target/TargetOptions.h - Target Options ------------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// This file defines command line option flags that are shared across various
// targets.
//
//===----------------------------------------------------------------------===//

#ifndef LLVM_TARGET_TARGETOPTIONS_H
#define LLVM_TARGET_TARGETOPTIONS_H

#include "llvm/ADT/FloatingPointMode.h"
#include "llvm/IR/SystemLibraries.h"
#include "llvm/MC/MCTargetOptions.h"
#include "llvm/Support/CodeGen.h"
#include "llvm/Support/Compiler.h"

#include <memory>

namespace llvm {
struct fltSemantics;
class MachineFunction;
class MemoryBuffer;

namespace JumpTable {
enum JumpTableType {
  Single,     // Use a single table for all indirect jumptable calls.
  Arity,      // Use one table per number of function parameters.
  Simplified, // Use one table per function type, with types projected
              // into 4 types: pointer to non-function, struct,
              // primitive, and function pointer.
  Full        // Use one table per unique function type
};
}

/// Indicates when and how the Swift async frame pointer bit should be set.
enum class SwiftAsyncFramePointerMode {
  /// Determine whether to set the bit statically or dynamically based
  /// on the deployment target.
  DeploymentBased,
  /// Always set the bit.
  Always,
  /// Never set the bit.
  Never,
};

/// \brief Enumeration value for AMDGPU code object version, which is the
/// code object version times 100.
enum CodeObjectVersionKind {
  COV_None,
  COV_2 = 200, // Unsupported.
  COV_3 = 300, // Unsupported.
  COV_4 = 400,
  COV_5 = 500,
  COV_6 = 600,
};

class TargetOptions {
public:
  TargetOptions()
      : NoZerosInBSS(false), GuaranteedTailCallOpt(false),
        StackSymbolOrdering(true), EnableFastISel(false), UseInitArray(false),
        FunctionSections(false),
        DataSections(false), IgnoreXCOFFVisibility(false),
        XCOFFTracebackTable(true), UniqueSectionNames(true),
        SeparateNamedSections(false),
        TrapUnreachable(false), NoTrapAfterNoreturn(false), TLSSize(0),
        EmulatedTLS(false), EnableTLSDESC(false), EnableIPRA(false),
        EmitStackSizeSection(false), EnableMachineOutliner(false),
        EnableStaticDataPartitioning(false), EnableDefaultMachineVerifier(true),
        EmitAddrsig(false), EmitCallGraphSection(false),
        EmitCallSiteInfo(false), EnableDebugEntryValues(false),
        ValueTrackingVariableLocations(false), ForceDwarfFrameSection(false),
        DebugStrictDwarf(false), EnableCFIFixup(false), MisExpect(false),
        XCOFFReadOnlyPointers(false),
        VerifyArgABICompliance(false) {}

  /// NoZerosInBSS - By default some codegens place zero-initialized data to
  /// .bss section. This flag disables such behaviour (necessary, e.g. for
  /// crt*.o compiling).
  unsigned NoZerosInBSS : 1;

  /// GuaranteedTailCallOpt - This flag is enabled when -tailcallopt is
  /// specified on the commandline. When the flag is on, participating targets
  /// will perform tail call optimization on all calls which use the fastcc
  /// calling convention and which satisfy certain target-independent
  /// criteria (being at the end of a function, having the same return type
  /// as their parent function, etc.), using an alternate ABI if necessary.
  unsigned GuaranteedTailCallOpt : 1;

  /// StackSymbolOrdering - When true, this will allow CodeGen to order
  /// the local stack symbols (for code size, code locality, or any other
  /// heuristics). When false, the local symbols are left in whatever order
  /// they were generated. Default is true.
  unsigned StackSymbolOrdering : 1;

  /// EnableFastISel - This flag enables fast-path instruction selection
  /// which trades away generated code quality in favor of reducing
  /// compile time.
  unsigned EnableFastISel : 1;

  /// Control when and how the Swift async frame pointer bit should
  /// be set.
  SwiftAsyncFramePointerMode SwiftAsyncFramePointer =
      SwiftAsyncFramePointerMode::Always;

  /// UseInitArray - Use .init_array instead of .ctors for static
  /// constructors.
  unsigned UseInitArray : 1;

  /// Emit functions into separate sections.
  unsigned FunctionSections : 1;

  /// Emit data into separate sections.
  unsigned DataSections : 1;

  /// Do not emit visibility attribute for xcoff.
  unsigned IgnoreXCOFFVisibility : 1;

  /// Emit XCOFF traceback table.
  unsigned XCOFFTracebackTable : 1;

  unsigned UniqueSectionNames : 1;

  /// Emit named sections with the same name into different sections.
  unsigned SeparateNamedSections : 1;

  /// Emit target-specific trap instruction for 'unreachable' IR instructions.
  unsigned TrapUnreachable : 1;

  /// Do not emit a trap instruction for 'unreachable' IR instructions behind
  /// noreturn calls, even if TrapUnreachable is true.
  unsigned NoTrapAfterNoreturn : 1;

  /// Bit size of immediate TLS offsets (0 == use the default).
  unsigned TLSSize : 8;

  /// EmulatedTLS - This flag enables emulated TLS model, using emutls
  /// function in the runtime library..
  unsigned EmulatedTLS : 1;

  /// EnableTLSDESC - This flag enables TLS Descriptors.
  unsigned EnableTLSDESC : 1;

  /// This flag enables InterProcedural Register Allocation (IPRA).
  unsigned EnableIPRA : 1;

  /// Emit section containing metadata on function stack sizes.
  unsigned EmitStackSizeSection : 1;

  /// Enables the MachineOutliner pass.
  unsigned EnableMachineOutliner : 1;

  /// Enables the StaticDataSplitter pass.
  unsigned EnableStaticDataPartitioning : 1;

  /// Enable Machine verifier at the end of default codegen pipelines. (Only
  /// used with NPM)
  unsigned EnableDefaultMachineVerifier : 1;

  /// Emit address-significance table.
  unsigned EmitAddrsig : 1;

  /// Emit section containing call graph metadata.
  unsigned EmitCallGraphSection : 1;

  /// The flag enables call site info production. It is used only for debug
  /// info, and it is restricted only to optimized code. This can be used for
  /// something else, so that should be controlled in the frontend.
  unsigned EmitCallSiteInfo : 1;
  /// When set to true, the EnableDebugEntryValues option forces production
  /// of debug entry values even if the target does not officially support
  /// it. Useful for testing purposes only. This flag should never be checked
  /// directly, always use \ref TargetMachine::shouldEmitDebugEntryValues
  /// instead.
  unsigned EnableDebugEntryValues : 1;

  // When set to true, use experimental new debug variable location tracking,
  // which seeks to follow the values of variables rather than their location,
  // post isel.
  unsigned ValueTrackingVariableLocations : 1;

  /// Emit DWARF debug frame section.
  unsigned ForceDwarfFrameSection : 1;

  /// When set to true, don't use DWARF extensions in later DWARF versions.
  /// By default, it is set to false.
  unsigned DebugStrictDwarf : 1;

  /// Enable the CFIFixup pass.
  unsigned EnableCFIFixup : 1;

  /// When set to true, enable MisExpect Diagnostics
  /// By default, it is set to false
  unsigned MisExpect : 1;

  /// When set to true, const objects with relocatable address values are put
  /// into the RO data section.
  unsigned XCOFFReadOnlyPointers : 1;

  /// When set to true, call/return argument extensions of narrow integers
  /// are verified in the target backend if it cares about them. This is off
  /// by default and enabled explicitly by each front-end separately.
  unsigned VerifyArgABICompliance : 1;

  /// Name of the stack usage file (i.e., .su file) if user passes
  /// -fstack-usage. If empty, it can be implied that -fstack-usage is not
  /// passed on the command line.
  std::string StackUsageFile;

  /// If greater than 0, override TargetLoweringBase::PrefLoopAlignment.
  unsigned LoopAlignment = 0;

  /// Run the machine passes up to the machine outliner on this many threads,
  /// with the serial pipeline's output (below 2: serial). lld sets it from
  /// --lto-cg-threads; -machine-codegen-threads overrides it.
  unsigned MachineCodeGenThreads = 0;

  /// Which debugger to tune for.
  DebuggerKind DebuggerTuning = DebuggerKind::Default;

  /// Vector math library to use.
  VectorLibrary VecLib = VectorLibrary::NoLibrary;

public:
  /// Machine level options.
  MCTargetOptions MCOptions;

  /// Stores the filename/path of the final .o/.obj file, to be written in the
  /// debug information. This is used for emitting the CodeView S_OBJNAME
  /// record.
  std::string ObjectFilenameForDebug;
};

} // namespace llvm

#endif
