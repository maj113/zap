//===- ParallelFunctionPipeline.cpp - Function pipelines on threads -------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// PassBuilder::addFunctionPipeline: a module pass that runs a function pass
// pipeline over the module's defined functions on several threads, with the
// result the serial ModuleToFunctionPassAdaptor gives. The serial order is the
// module order, and llvm/IR/ConcurrentIRPhase.h keeps the state the functions
// share as that order leaves it.
//
// Each thread has its own pipeline and analysis managers. Before a thread runs
// a function it takes the function's cached analyses from the module's
// FunctionAnalysisManager, and gives them back after, so the passes see the
// cached state the serial run gives them and the module's manager ends as the
// serial run leaves it. The results a thread computes move to the module's
// manager and outlive the thread's managers: no result may point into an
// object the thread's managers own (an analysis object's own state, as
// TargetLibraryAnalysis's copied impl), except the loop proxy, which is
// dropped before the results move.
//
// The pipeline runs serially when the context keeps value names or emits
// remarks, or with one thread.
//
//===----------------------------------------------------------------------===//

#include "llvm/Analysis/TargetLibraryInfo.h"
#include "llvm/IR/ConcurrentIRPhase.h"
#include "llvm/IR/Function.h"
#include "llvm/IR/LLVMContext.h"
#include "llvm/IR/Module.h"
#include "llvm/IR/PassInstrumentation.h"
#include "llvm/Passes/PassBuilder.h"
#include "llvm/Support/raw_ostream.h"
#include "llvm/Target/TargetMachine.h"
#include <mutex>

using namespace llvm;

namespace {

/// One thread's pipeline and analyses. FAM registers what the module's
/// FunctionAnalysisManager registers, except the CGSCC proxy (no CGSCC pass
/// runs inside), with its module proxy on the module's ModuleAnalysisManager.
/// LAM comes first: FAM's loop proxy refers to it.
struct FunctionWorker {
  LoopAnalysisManager LAM;
  FunctionAnalysisManager FAM;
  FunctionPassManager FPM;
};

struct ParallelFunctionPipeline
    : RequiredPassInfoMixin<ParallelFunctionPipeline> {
  PassBuilder *PB;
  TargetMachine *TM;
  PassBuilder::FunctionPipelineBuilder Build;
  OptimizationLevel Level;
  unsigned Threads;
  bool EagerlyInvalidate;

  PreservedAnalyses run(Module &M, ModuleAnalysisManager &MAM);

  void printPipeline(raw_ostream &OS,
                     function_ref<StringRef(StringRef)> MapClassName2PassName) {
    OS << "parallel-function";
    if (EagerlyInvalidate)
      OS << "<eager-inv>";
  }
};

} // end anonymous namespace

/// Fills what the threads would otherwise fill lazily and concurrently: the
/// target machine's subtarget for each function (TTI asks for it), each
/// function's library function kind (cached in the Function), and the formal
/// arguments (built on first use).
static void fillSharedCaches(Module &M, TargetMachine &TM) {
  for (Function &F : M)
    if (!F.isDeclaration())
      (void)TM.getSubtargetImpl(F);
  TargetLibraryInfoImpl Impl(TM.getTargetTriple());
  for (Function &F : M)
    (void)Impl.getLibFunc(F);
  for (Function &F : M)
    (void)F.arg_begin();
}

PreservedAnalyses ParallelFunctionPipeline::run(Module &M,
                                                ModuleAnalysisManager &MAM) {
  SmallVector<Function *, 0> Order;
  for (Function &F : M)
    if (!F.isDeclaration())
      Order.push_back(&F);
  unsigned N = Order.size();
  FunctionAnalysisManager &FAM =
      MAM.getResult<FunctionAnalysisManagerModuleProxy>(M).getManager();
  PassInstrumentation PI = MAM.getResult<PassInstrumentationAnalysis>(M);
  PreservedAnalyses PA = PreservedAnalyses::all();

  // Remarks come out in the order in which functions are compiled; the
  // passes' value names would change the context's name table, whose readers
  // do not lock. Serially: ModuleToFunctionPassAdaptor::run.
  LLVMContext &Ctx = M.getContext();
  unsigned T = Ctx.getDiagHandlerPtr()->isAnyRemarkEnabled() ||
                       !Ctx.shouldDiscardValueNames()
                   ? 1
                   : std::min(Threads, N);
  if (T <= 1) {
    FunctionPassManager FPM;
    Build(*PB, Level, FPM);
    for (Function &F : M) {
      if (F.isDeclaration() || !PI.runBeforePass<Function>(FPM, F))
        continue;
      PreservedAnalyses PassPA = FPM.run(F, FAM);
      FAM.invalidate(F, EagerlyInvalidate ? PreservedAnalyses::none() : PassPA);
      PA.intersect(std::move(PassPA));
    }
    PA.preserveSet<AllAnalysesOn<Function>>();
    PA.preserve<FunctionAnalysisManagerModuleProxy>();
    return PA;
  }

  fillSharedCaches(M, *TM);
  // Built in place: the managers' proxies refer to each other.
  SmallVector<FunctionWorker, 0> Workers(T);
  for (FunctionWorker &W : Workers) {
    PB->registerFunctionAnalyses(W.FAM);
    PB->registerLoopAnalyses(W.LAM);
    W.FAM.registerPass(
        [&MAM] { return ModuleAnalysisManagerFunctionProxy(MAM); });
    W.FAM.registerPass(
        [&LAM = W.LAM] { return LoopAnalysisManagerFunctionProxy(LAM); });
    W.LAM.registerPass(
        [&FAM = W.FAM] { return FunctionAnalysisManagerLoopProxy(FAM); });
    Build(*PB, Level, W.FPM);
  }
  // The loop proxy of the module's FunctionAnalysisManager refers to the
  // module's LoopAnalysisManager.
  PreservedAnalyses KeepWhenMoving = PreservedAnalyses::all();
  KeepWhenMoving.abandon<LoopAnalysisManagerFunctionProxy>();
  SmallVector<PreservedAnalyses, 0> PassPAs(N, PreservedAnalyses::all());
  // Guards the module's FunctionAnalysisManager.
  std::mutex FAMLock;

  runConcurrentIRPhase(M, Order, T, [&](unsigned W, unsigned I) {
    FunctionWorker &Wk = Workers[W];
    Function &F = *Order[I];
    if (!PI.runBeforePass<Function>(Wk.FPM, F))
      return;
    {
      std::lock_guard<std::mutex> Lock(FAMLock);
      FAM.invalidate(F, KeepWhenMoving);
      FAM.moveCachedResults(F, Wk.FAM);
    }
    PreservedAnalyses PassPA = Wk.FPM.run(F, Wk.FAM);
    Wk.FAM.invalidate(F,
                      EagerlyInvalidate ? PreservedAnalyses::none() : PassPA);
    {
      std::lock_guard<std::mutex> Lock(FAMLock);
      Wk.FAM.moveCachedResults(F, FAM);
    }
    PassPAs[I] = std::move(PassPA);
  });

  for (PreservedAnalyses &PassPA : PassPAs)
    PA.intersect(std::move(PassPA));
  PA.preserveSet<AllAnalysesOn<Function>>();
  PA.preserve<FunctionAnalysisManagerModuleProxy>();
  return PA;
}

void PassBuilder::addFunctionPipeline(ModulePassManager &MPM,
                                      FunctionPipelineBuilder Build,
                                      OptimizationLevel Level,
                                      bool EagerlyInvalidate) {
  unsigned Threads = TM ? TM->Options.MachineCodeGenThreads : 0;
  if (Threads <= 1) {
    FunctionPassManager FPM;
    Build(*this, Level, FPM);
    MPM.addPass(
        createModuleToFunctionPassAdaptor(std::move(FPM), EagerlyInvalidate));
    return;
  }
  MPM.addPass(ParallelFunctionPipeline{
      {}, this, TM, Build, Level, Threads, EagerlyInvalidate});
}
