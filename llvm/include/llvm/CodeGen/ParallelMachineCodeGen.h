//===- ParallelMachineCodeGen.h - Machine passes on several threads -*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
/// \file
/// Runs the machine passes of one module, from the IR passes that the
/// call graph order covers through the last pass before the machine outliner,
/// on several threads at function granularity. The output is the serial
/// pipeline's: functions start in the order in which the serial pipeline
/// compiles them, every MachineFunction gets its serial number, and a function
/// sees the code generation results of another function (its IPRA register
/// mask, attributes that code generation adds) exactly when the serial
/// pipeline compiles that function first, after waiting for it. Everything
/// from the outliner on stays serial. Without the outliner the serial pipeline
/// emits each function right after its machine passes: the main thread then
/// emits the functions in that order, each once it is compiled, while the
/// worker threads compile the functions after it (at most a window ahead of
/// the emission).
//===----------------------------------------------------------------------===//

#ifndef LLVM_CODEGEN_PARALLELMACHINECODEGEN_H
#define LLVM_CODEGEN_PARALLELMACHINECODEGEN_H

#include "llvm/ADT/STLFunctionalExtras.h"
#include "llvm/ADT/SmallVector.h"
#include "llvm/ADT/StringRef.h"
#include "llvm/Support/Compiler.h"
#include <functional>
#include <memory>

namespace llvm {

class AssumptionCacheTracker;
class Function;
class MachineModuleInfo;
class Module;
class PhysicalRegisterUsageInfo;
class TargetLibraryInfo;
class TargetMachine;
class TargetOptions;

namespace legacy {
class FunctionPassManager;
} // end namespace legacy

namespace pcg {

/// The main pipeline's analyses that the worker pipelines share (those that
/// keep state across functions: MachineModuleInfo, IPRA register masks,
/// assumption caches) and its library info, looked up once on the main thread:
/// with emission in order the main pipeline runs other passes while worker
/// threads build pipelines, and its pass manager's lookups are not safe then.
/// The machine code range only: MMI and PRUI.
struct MainAnalyses {
  MachineModuleInfo *MMI = nullptr;
  PhysicalRegisterUsageInfo *PRUI = nullptr;
  AssumptionCacheTracker *ACT = nullptr;
  const TargetLibraryInfo *TLI = nullptr;
};

/// Builds one thread's copy of the parallel range \p Range of the pipeline
/// (TargetPassConfig: 0 is the machine code range, 1 and up the ranges of IR
/// passes): its own pass instances, sharing the main pipeline's analyses.
using WorkerFactory = std::function<std::unique_ptr<legacy::FunctionPassManager>(
    Module &, const MainAnalyses &, unsigned Range)>;

/// The parallel part of one code generation pipeline.
struct Pipeline {
  unsigned Threads = 1;
  const TargetMachine *TM = nullptr;
  WorkerFactory Factory;
  /// The functions in the order in which the serial pipeline compiles them
  /// (bottom-up call graph order with IPRA), filled by the record pass, or
  /// with emission in order by the order pass before the first function.
  SmallVector<Function *, 0> Order;
  /// No outliner: emission in order (TargetPassConfig::beginIRRegion).
  bool EmitInOrder = false;
};

/// The thread count asked for: BackendOpts.MachineCodeGenThreads
/// (-machine-codegen-threads) if set, else
/// TargetOptions::MachineCodeGenThreads (lld's --lto-cg-threads). Below 2:
/// the serial pipeline.
LLVM_ABI unsigned requestedThreads(const TargetOptions &Options);

/// Whether machine passes run on several threads now.
LLVM_ABI bool isConcurrent();

/// Whether the code generation results of \p Callee are visible to the
/// function that this thread compiles: true when the serial pipeline compiles
/// \p Callee first (after waiting until it is compiled), false when it
/// compiles \p Callee later or \p Callee is the function itself. Outside the
/// parallel part: true.
LLVM_ABI bool isCompiledBefore(const Function &Callee);

/// Adds the string attribute \p Kind to \p F, the function being compiled.
/// In the parallel part the attribute is kept aside and added when all
/// functions are compiled; hasCodeGenFnAttr sees it at once.
LLVM_ABI void addCodeGenFnAttr(Function &F, StringRef Kind);

/// Whether \p F has the attribute \p Kind that code generation adds, as the
/// function that this thread compiles would see it in the serial pipeline.
LLVM_ABI bool hasCodeGenFnAttr(const Function &F, StringRef Kind);

/// The function named \p Name that code generation creates on its first use
/// (AArch64's homogeneous prolog/epilog helpers): \p Create makes its IR
/// function under a given name in a given module (or none), \p Define its
/// machine function. Outside the parallel part: the module's function of that
/// name, else created and defined at once. In the parallel part the module
/// does not change: the function is created without a name and outside the
/// module, and when all functions are compiled it gets its name, joins the end
/// of the module and is defined, in the order in which the serial pipeline
/// creates such functions (their first uses).
LLVM_ABI Function *
getOrCreateOnFirstUse(Module &M, StringRef Name,
                      function_ref<Function *(Module *, StringRef)> Create,
                      std::function<void(Function &)> Define);

} // end namespace pcg
} // end namespace llvm

#endif // LLVM_CODEGEN_PARALLELMACHINECODEGEN_H
