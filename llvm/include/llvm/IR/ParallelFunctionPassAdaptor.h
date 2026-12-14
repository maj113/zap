//===- ParallelFunctionPassAdaptor.h - Function passes on threads -*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
/// \file
/// A module pass that runs a function pass pipeline over the module's defined
/// functions on several threads, with the result the serial
/// ModuleToFunctionPassAdaptor gives: the serial order is the module order,
/// and llvm/IR/ConcurrentIRPhase.h keeps the state the functions share as that
/// order leaves it.
///
/// Each thread has its own pipeline and FunctionAnalysisManager. Before a
/// thread runs a function it takes the function's cached analyses from the
/// module's FunctionAnalysisManager, and gives them back after, so the passes
/// see the cached state the serial run gives them and the module's manager
/// ends as the serial run leaves it. A function starts once its direct callers
/// and callees before it in the order are done: passes read the bodies and
/// attributes of the functions they call.
///
/// The pipeline runs serially when the context keeps value names or emits
/// remarks, or with one thread.
//===----------------------------------------------------------------------===//

#ifndef LLVM_IR_PARALLELFUNCTIONPASSADAPTOR_H
#define LLVM_IR_PARALLELFUNCTIONPASSADAPTOR_H

#include "llvm/IR/PassManager.h"
#include "llvm/Support/Compiler.h"
#include <functional>
#include <memory>

namespace llvm {

class ParallelModuleToFunctionPassAdaptor
    : public RequiredPassInfoMixin<ParallelModuleToFunctionPassAdaptor> {
public:
  /// One thread's pipeline and analyses. FAM registers the analyses the
  /// module's FunctionAnalysisManager registers, its module proxy on the
  /// module's ModuleAnalysisManager, and the same PassInstrumentationCallbacks.
  /// Owned keeps alive what FAM's proxies refer to (a LoopAnalysisManager);
  /// it is destroyed last. The results a thread computes move to the module's
  /// manager and outlive the worker: no result may point into an object the
  /// worker owns (an analysis object's own state, as TargetLibraryAnalysis's
  /// copied impl), except the proxies KeepWhenMoving drops.
  struct Worker {
    std::shared_ptr<void> Owned;
    std::unique_ptr<FunctionAnalysisManager> FAM;
    FunctionPassManager FPM;
  };
  using WorkerFactory = std::function<Worker(ModuleAnalysisManager &)>;
  /// Fills the lazily computed caches of objects every thread reads (library
  /// function kinds, subtarget queries) before the threads start.
  using Preparer = std::function<void(Module &)>;

  /// \p KeepWhenMoving: the analyses a function's cached results may keep when
  /// they move to a thread; the others (proxies to the module's inner analysis
  /// managers) are dropped first.
  LLVM_ABI ParallelModuleToFunctionPassAdaptor(WorkerFactory MakeWorker,
                                               Preparer Prepare,
                                               PreservedAnalyses KeepWhenMoving,
                                               unsigned Threads,
                                               bool EagerlyInvalidate = false);

  LLVM_ABI PreservedAnalyses run(Module &M, ModuleAnalysisManager &MAM);
  LLVM_ABI void
  printPipeline(raw_ostream &OS,
                function_ref<StringRef(StringRef)> MapClassName2PassName);

private:
  PreservedAnalyses runSerial(Module &M, ModuleAnalysisManager &MAM,
                              FunctionPassManager &FPM);

  WorkerFactory MakeWorker;
  Preparer Prepare;
  PreservedAnalyses KeepWhenMoving;
  unsigned Threads;
  bool EagerlyInvalidate;
};

} // namespace llvm

#endif // LLVM_IR_PARALLELFUNCTIONPASSADAPTOR_H
