//===- Construction of the default pass pipelines ---------------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
/// \file
///
/// Interfaces for registering analysis passes and producing the default pass
/// manager configurations: the O0-O3 per-module pipelines (with optsize and
/// minsize as function attributes) and the full LTO pre-link and post-link
/// pipelines.
///
//===----------------------------------------------------------------------===//

#ifndef LLVM_PASSES_PASSBUILDER_H
#define LLVM_PASSES_PASSBUILDER_H

#include "llvm/Analysis/CGSCCPassManager.h"
#include "llvm/IR/PassManager.h"
#include "llvm/Passes/OptimizationLevel.h"
#include "llvm/Support/Compiler.h"
#include "llvm/Support/PGOOptions.h"
#include "llvm/Transforms/IPO/Inliner.h"
#include "llvm/Transforms/Scalar/LoopPassManager.h"
#include <optional>

namespace llvm {
class AAManager;
class LLVMContext;
class TargetLibraryInfoImpl;
class TargetMachine;
struct PassesOptions;
namespace cl {
class LibraryOptionsContext;
} // namespace cl

/// Tunable parameters for passes in the default pipelines. An unset optional
/// member takes the value of its library option in the PassBuilder's
/// LLVMContext.
class PipelineTuningOptions {
public:
  /// Return a copy whose unset members are set from \p LibraryOptions.
  [[nodiscard]] LLVM_ABI PipelineTuningOptions
  resolve(const cl::LibraryOptionsContext &LibraryOptions) const;

  /// Tuning option to set loop interleaving on/off, set based on opt level.
  bool LoopInterleaving = true;

  /// Tuning option to enable/disable loop vectorization, set based on opt
  /// level.
  bool LoopVectorization = true;

  /// Tuning option to enable/disable slp loop vectorization, set based on opt
  /// level.
  bool SLPVectorization = false;

  /// Tuning option to enable/disable loop unrolling.
  bool LoopUnrolling = true;

  /// Tuning option to enable/disable loop interchange.
  std::optional<bool> LoopInterchange;

  /// Tuning option to forget all SCEV loops in LoopUnroll.
  std::optional<bool> ForgetAllSCEVInLoopUnroll;

  /// Tuning option to cap the number of calls to retrive clobbering accesses in
  /// MemorySSA, in LICM.
  std::optional<unsigned> LicmMssaOptCap;

  /// Tuning option to disable promotion to scalars in LICM with MemorySSA, if
  /// the number of access is too large.
  std::optional<unsigned> LicmMssaNoAccForPromotionCap;

  /// Tuning option to enable/disable call graph profile.
  bool CallGraphProfile = true;

  /// Tuning option to override the default inliner threshold.
  int InlinerThreshold = -1;

  /// Tuning option to cap how many times the inliner pipeline reruns on an SCC
  /// after devirtualizing a call.
  std::optional<unsigned> MaxDevirtIterations;

  // Experimental option to eagerly invalidate more analyses. This has the
  // potential to decrease max memory usage in exchange for more compile time.
  // This may affect codegen due to either passes using analyses only when
  // cached, or invalidating and recalculating an analysis that was
  // stale/imprecise but still valid. Currently this invalidates all function
  // analyses after various module->function or cgscc->function adaptors in the
  // default pipelines.
  std::optional<bool> EagerlyInvalidateAnalyses;
};

/// This class provides access to building LLVM's passes.
///
/// Its members provide the baseline state available to passes during their
/// construction. The \c PassRegistry.def file lists the analyses the default
/// pipelines use.
class PassBuilder {
  LLVMContext &Context;
  const PassesOptions &Opts;
  TargetMachine *TM;
  PipelineTuningOptions PTO;
  std::optional<PGOOptions> PGOOpt;
  PassInstrumentationCallbacks *PIC;
  TargetLibraryInfoImpl *TLII = nullptr;

public:
  /// The pipelines read the library options of \p Context, which must outlive
  /// the PassBuilder. Unset members of \p PTO, or all of them if \p PTO is not
  /// given, are set from \p Context.
  LLVM_ABI explicit PassBuilder(
      LLVMContext &Context, TargetMachine *TM = nullptr,
      std::optional<PipelineTuningOptions> PTO = std::nullopt,
      std::optional<PGOOptions> PGOOpt = std::nullopt,
      PassInstrumentationCallbacks *PIC = nullptr);

  /// Cross register the analysis managers through their proxies.
  LLVM_ABI void crossRegisterProxies(LoopAnalysisManager &LAM,
                                     FunctionAnalysisManager &FAM,
                                     CGSCCAnalysisManager &CGAM,
                                     ModuleAnalysisManager &MAM);

  /// Makes registerFunctionAnalyses register TargetLibraryAnalysis on \p Impl,
  /// which must outlive the analysis managers and the pipelines built.
  void setTargetLibraryInfoImpl(TargetLibraryInfoImpl &Impl) { TLII = &Impl; }

  /// Register the analyses the default pipelines use. Callers can
  /// pre-register analyses and this will not override those.
  LLVM_ABI void registerModuleAnalyses(ModuleAnalysisManager &MAM);
  LLVM_ABI void registerCGSCCAnalyses(CGSCCAnalysisManager &CGAM);
  LLVM_ABI void registerFunctionAnalyses(FunctionAnalysisManager &FAM);
  LLVM_ABI void registerLoopAnalyses(LoopAnalysisManager &LAM);

  /// Construct the core LLVM function canonicalization and simplification
  /// pipeline. \p Level cannot be `O0`.
  LLVM_ABI FunctionPassManager buildFunctionSimplificationPipeline(
      OptimizationLevel Level, ThinOrFullLTOPhase Phase);

  /// Construct the core LLVM module canonicalization and simplification
  /// pipeline, including inlining. \p Level cannot be `O0`.
  LLVM_ABI ModulePassManager buildModuleSimplificationPipeline(
      OptimizationLevel Level, ThinOrFullLTOPhase Phase);

  /// Construct the module pipeline that performs inlining as well as
  /// the inlining-driven cleanups.
  LLVM_ABI ModuleInlinerWrapperPass
  buildInlinerPipeline(OptimizationLevel Level, ThinOrFullLTOPhase Phase);

  /// Construct the core LLVM module optimization pipeline: vectorization,
  /// unrolling and the late cleanups. \p Level cannot be `O0`.
  LLVM_ABI ModulePassManager buildModuleOptimizationPipeline(
      OptimizationLevel Level, ThinOrFullLTOPhase LTOPhase);

  /// Build a per-module default optimization pipeline (-O1/-O2/-O3, and
  /// -Os/-Oz through the optsize/minsize function attributes).
  LLVM_ABI ModulePassManager buildPerModuleDefaultPipeline(
      OptimizationLevel Level,
      ThinOrFullLTOPhase Phase = ThinOrFullLTOPhase::None);

  /// Build the full LTO pre-link pipeline.
  LLVM_ABI ModulePassManager
  buildLTOPreLinkDefaultPipeline(OptimizationLevel Level);

  /// Build the full LTO post-link pipeline. It is tuned to follow
  /// \c buildLTOPreLinkDefaultPipeline.
  LLVM_ABI ModulePassManager buildLTODefaultPipeline(OptimizationLevel Level);

  /// Build an O0 pipeline with the minimal semantically required passes.
  ///
  /// This should only be used for non-LTO and LTO pre-link pipelines.
  LLVM_ABI ModulePassManager
  buildO0DefaultPipeline(OptimizationLevel Level,
                         ThinOrFullLTOPhase Phase = ThinOrFullLTOPhase::None);

  /// Build the default `AAManager` with the default alias analysis pipeline
  /// registered.
  ///
  /// This also adds target-specific alias analyses registered via
  /// TargetMachine::registerDefaultAliasAnalyses().
  LLVM_ABI AAManager buildDefaultAAPipeline();

  /// Register a callback for a default optimizer pipeline extension
  /// point
  ///
  /// This extension point allows adding late loop canonicalization and
  /// simplification passes. This is the last point in the loop optimization
  /// pipeline before loop deletion. Each pass added
  /// here must be an instance of LoopPass.
  /// This is the place to add passes that can remove loops, such as target-
  /// specific loop idiom recognition.
  void registerLateLoopOptimizationsEPCallback(
      const std::function<void(LoopPassManager &, OptimizationLevel)> &C) {
    LateLoopOptimizationsEPCallbacks.push_back(C);
  }

  /// Register a callback for a default optimizer pipeline extension point.
  ///
  /// This extension point allows adding optimization once at the start of the
  /// pipeline. This does not apply to the LTO post-link pipeline.
  void registerPipelineStartEPCallback(
      const std::function<void(ModulePassManager &, OptimizationLevel)> &C) {
    PipelineStartEPCallbacks.push_back(C);
  }

  /// Register a callback for a default optimizer pipeline extension point.
  ///
  /// This extension point allows adding optimization right after passes that do
  /// basic simplification of the input IR.
  void registerPipelineEarlySimplificationEPCallback(
      const std::function<void(ModulePassManager &, OptimizationLevel,
                               ThinOrFullLTOPhase)> &C) {
    PipelineEarlySimplificationEPCallbacks.push_back(C);
  }

  /// Register a callback for a default optimizer pipeline extension point
  ///
  /// This extension point allows adding optimizations at the start of the full
  /// LTO pipeline.
  void registerFullLinkTimeOptimizationEarlyEPCallback(
      const std::function<void(ModulePassManager &, OptimizationLevel)> &C) {
    FullLinkTimeOptimizationEarlyEPCallbacks.push_back(C);
  }

  /// Add PGOInstrumenation passes for O0 only.
  LLVM_ABI void addPGOInstrPassesForO0(ModulePassManager &MPM,
                                       bool RunProfileGen, bool IsCS,
                                       bool AtomicCounterUpdate,
                                       std::string ProfileFile,
                                       std::string ProfileRemappingFile);

  LLVMContext &getContext() const { return Context; }

  // Invoke the callbacks registered for the various extension points.
  LLVM_ABI void invokeLateLoopOptimizationsEPCallbacks(LoopPassManager &LPM,
                                                       OptimizationLevel Level);
  LLVM_ABI void
  invokeFullLinkTimeOptimizationEarlyEPCallbacks(ModulePassManager &MPM,
                                                 OptimizationLevel Level);
  LLVM_ABI void invokePipelineStartEPCallbacks(ModulePassManager &MPM,
                                               OptimizationLevel Level);
  LLVM_ABI void
  invokePipelineEarlySimplificationEPCallbacks(ModulePassManager &MPM,
                                               OptimizationLevel Level,
                                               ThinOrFullLTOPhase Phase);

  /// Adds the passes of one function pipeline at \p Level to \p FPM.
  using FunctionPipelineBuilder = void (*)(PassBuilder &PB,
                                           OptimizationLevel Level,
                                           FunctionPassManager &FPM);

private:
  /// Adds the function pipeline \p Build makes, run over the module's
  /// functions: on TargetOptions::MachineCodeGenThreads threads when that is
  /// above 1 (llvm/lib/Passes/ParallelFunctionPipeline.cpp), else by the
  /// serial ModuleToFunctionPassAdaptor. Each thread builds its own pipeline,
  /// so \p Build may run several times.
  void addFunctionPipeline(ModulePassManager &MPM,
                           FunctionPipelineBuilder Build,
                           OptimizationLevel Level,
                           bool EagerlyInvalidate = false);

  // O1 pass pipeline
  FunctionPassManager
  buildO1FunctionSimplificationPipeline(OptimizationLevel Level,
                                        ThinOrFullLTOPhase Phase);

  void addRequiredLTOPreLinkPasses(ModulePassManager &MPM);

  void addVectorPasses(OptimizationLevel Level, FunctionPassManager &FPM,
                       ThinOrFullLTOPhase LTOPhase);

  // Adds passes to do pre-inlining and related cleanup passes before
  // profile instrumentation/matching (to enable better context sensitivity).
  void addPreInlinerPasses(ModulePassManager &MPM, OptimizationLevel Level,
                           ThinOrFullLTOPhase LTOPhase);

  void addPGOInstrPasses(ModulePassManager &MPM, OptimizationLevel Level,
                         bool RunProfileGen, bool IsCS,
                         bool AtomicCounterUpdate, std::string ProfileFile,
                         std::string ProfileRemappingFile);
  void addPostPGOLoopRotation(ModulePassManager &MPM, OptimizationLevel Level);

  bool isInstrumentedPGOUse() const;

  // Extension Point callbacks
  SmallVector<std::function<void(LoopPassManager &, OptimizationLevel)>, 2>
      LateLoopOptimizationsEPCallbacks;
  // Module callbacks
  SmallVector<std::function<void(ModulePassManager &, OptimizationLevel)>, 2>
      FullLinkTimeOptimizationEarlyEPCallbacks;
  SmallVector<std::function<void(ModulePassManager &, OptimizationLevel)>, 2>
      PipelineStartEPCallbacks;
  SmallVector<std::function<void(ModulePassManager &, OptimizationLevel,
                                 ThinOrFullLTOPhase)>,
              2>
      PipelineEarlySimplificationEPCallbacks;
};
} // namespace llvm

#endif
