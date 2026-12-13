//===- PassBuilder.cpp - Analysis registration for the pass builder ------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
/// \file
///
/// This file implements the PassBuilder constructor and the registration of
/// the analyses listed in PassRegistry.def. The pipelines themselves are in
/// PassBuilderPipelines.cpp.
///
//===----------------------------------------------------------------------===//

#include "llvm/Passes/PassBuilder.h"
#include "PassesOptions.h"
#include "llvm/Analysis/AliasAnalysis.h"
#include "llvm/Analysis/AssumptionCache.h"
#include "llvm/Analysis/BasicAliasAnalysis.h"
#include "llvm/Analysis/BlockFrequencyInfo.h"
#include "llvm/Analysis/BranchProbabilityInfo.h"
#include "llvm/Analysis/CGSCCPassManager.h"
#include "llvm/Analysis/CallGraph.h"
#include "llvm/Analysis/CycleAnalysis.h"
#include "llvm/Analysis/DemandedBits.h"
#include "llvm/Analysis/DependenceAnalysis.h"
#include "llvm/Analysis/DominanceFrontier.h"
#include "llvm/Analysis/EphemeralValuesCache.h"
#include "llvm/Analysis/GlobalsModRef.h"
#include "llvm/Analysis/IVUsers.h"
#include "llvm/Analysis/InlineAdvisor.h"
#include "llvm/Analysis/LastRunTrackingAnalysis.h"
#include "llvm/Analysis/LazyCallGraph.h"
#include "llvm/Analysis/LazyValueInfo.h"
#include "llvm/Analysis/LoopAccessAnalysis.h"
#include "llvm/Analysis/LoopInfo.h"
#include "llvm/Analysis/MemoryDependenceAnalysis.h"
#include "llvm/Analysis/MemorySSA.h"
#include "llvm/Analysis/OptimizationRemarkEmitter.h"
#include "llvm/Analysis/PostDominators.h"
#include "llvm/Analysis/ProfileSummaryInfo.h"
#include "llvm/Analysis/RegionInfo.h"
#include "llvm/Analysis/ScalarEvolution.h"
#include "llvm/Analysis/ScopedNoAliasAA.h"
#include "llvm/Analysis/TargetLibraryInfo.h"
#include "llvm/Analysis/TargetTransformInfo.h"
#include "llvm/Analysis/TypeBasedAliasAnalysis.h"
#include "llvm/IR/Dominators.h"
#include "llvm/IR/ParallelFunctionPassAdaptor.h"
#include "llvm/IR/PassInstrumentation.h"
#include "llvm/IR/Verifier.h"
#include "llvm/Target/TargetMachine.h"
#include "llvm/Transforms/Scalar/SimpleLoopUnswitch.h"
#include "llvm/Transforms/Vectorize/LoopVectorize.h"

using namespace llvm;

PassBuilder::PassBuilder(LLVMContext &Context, TargetMachine *TM,
                         std::optional<PipelineTuningOptions> PTO,
                         std::optional<PGOOptions> PGOOpt,
                         PassInstrumentationCallbacks *PIC,
                         IntrusiveRefCntPtr<vfs::FileSystem> FS)
    : Context(Context), Opts(getPassesOptions(Context)), TM(TM),
      PTO(PTO.value_or(PipelineTuningOptions())
              .resolve(Context.getLibraryOptions())),
      PGOOpt(PGOOpt), PIC(PIC), FS(std::move(FS)) {
  if (TM)
    TM->registerPassBuilderCallbacks(*this);
}

void PassBuilder::registerModuleAnalyses(ModuleAnalysisManager &MAM) {
#define MODULE_ANALYSIS(NAME, CREATE_PASS)                                     \
  MAM.registerPass([&] { return CREATE_PASS; });
#include "PassRegistry.def"
}

void PassBuilder::registerCGSCCAnalyses(CGSCCAnalysisManager &CGAM) {
#define CGSCC_ANALYSIS(NAME, CREATE_PASS)                                      \
  CGAM.registerPass([&] { return CREATE_PASS; });
#include "PassRegistry.def"
}

void PassBuilder::registerFunctionAnalyses(FunctionAnalysisManager &FAM) {
  if (TLII)
    FAM.registerPass([&] { return TargetLibraryAnalysis(*TLII); });
  // We almost always want the default alias analysis pipeline.
  // If a user wants a different one, they can register their own before calling
  // registerFunctionAnalyses().
  FAM.registerPass([&] { return buildDefaultAAPipeline(); });

#define FUNCTION_ANALYSIS(NAME, CREATE_PASS)                                   \
  FAM.registerPass([&] { return CREATE_PASS; });
#include "PassRegistry.def"
}

void PassBuilder::registerLoopAnalyses(LoopAnalysisManager &LAM) {
#define LOOP_ANALYSIS(NAME, CREATE_PASS)                                       \
  LAM.registerPass([&] { return CREATE_PASS; });
#include "PassRegistry.def"
}

void PassBuilder::addFunctionPipeline(
    ModulePassManager &MPM, std::function<FunctionPassManager()> Build,
    bool EagerlyInvalidate) {
  unsigned Threads = TM ? TM->Options.MachineCodeGenThreads : 0;
  if (Threads <= 1) {
    MPM.addPass(createModuleToFunctionPassAdaptor(Build(), EagerlyInvalidate));
    return;
  }
  // A thread's analysis managers register what the module's do, except the
  // CGSCC proxy (no CGSCC pass runs inside) and anything on the shared
  // ModuleAnalysisManager.
  auto MakeWorker = [this, Build](ModuleAnalysisManager &MAM) {
    ParallelModuleToFunctionPassAdaptor::Worker W;
    auto LAM = std::make_shared<LoopAnalysisManager>();
    W.FAM = std::make_unique<FunctionAnalysisManager>();
    FunctionAnalysisManager &FAM = *W.FAM;
    registerFunctionAnalyses(FAM);
    registerLoopAnalyses(*LAM);
    FAM.registerPass([&MAM] { return ModuleAnalysisManagerFunctionProxy(MAM); });
    FAM.registerPass(
        [L = LAM.get()] { return LoopAnalysisManagerFunctionProxy(*L); });
    LAM->registerPass([&FAM] { return FunctionAnalysisManagerLoopProxy(FAM); });
    W.Owned = std::move(LAM);
    W.FPM = Build();
    return W;
  };
  // Fills what the threads would otherwise fill lazily and concurrently: the
  // target machine's subtarget for each function (TTI asks for it), and each
  // function's library function kind (cached in the Function).
  auto Prepare = [TM = TM](Module &M) {
    for (Function &F : M)
      if (!F.isDeclaration())
        (void)TM->getSubtargetImpl(F);
    TargetLibraryInfoImpl Impl(TM->getTargetTriple());
    for (Function &F : M)
      (void)Impl.getLibFunc(F);
  };
  // The loop proxy of the module's FunctionAnalysisManager refers to the
  // module's LoopAnalysisManager.
  PreservedAnalyses KeepWhenMoving = PreservedAnalyses::all();
  KeepWhenMoving.abandon<LoopAnalysisManagerFunctionProxy>();
  MPM.addPass(ParallelModuleToFunctionPassAdaptor(
      std::move(MakeWorker), std::move(Prepare), std::move(KeepWhenMoving),
      Threads, EagerlyInvalidate));
}

void PassBuilder::crossRegisterProxies(LoopAnalysisManager &LAM,
                                       FunctionAnalysisManager &FAM,
                                       CGSCCAnalysisManager &CGAM,
                                       ModuleAnalysisManager &MAM) {
  MAM.registerPass([&] { return FunctionAnalysisManagerModuleProxy(FAM); });
  MAM.registerPass([&] { return CGSCCAnalysisManagerModuleProxy(CGAM); });
  CGAM.registerPass([&] { return ModuleAnalysisManagerCGSCCProxy(MAM); });
  FAM.registerPass([&] { return CGSCCAnalysisManagerFunctionProxy(CGAM); });
  FAM.registerPass([&] { return ModuleAnalysisManagerFunctionProxy(MAM); });
  FAM.registerPass([&] { return LoopAnalysisManagerFunctionProxy(LAM); });
  LAM.registerPass([&] { return FunctionAnalysisManagerLoopProxy(FAM); });
}
