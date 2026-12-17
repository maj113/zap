//===- InlineAdvisor.h - Inlining decision making abstraction -*- C++ ---*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
#ifndef LLVM_ANALYSIS_INLINEADVISOR_H
#define LLVM_ANALYSIS_INLINEADVISOR_H

#include "llvm/Analysis/CGSCCPassManager.h"
#include "llvm/Analysis/InlineCost.h"
#include "llvm/Analysis/LazyCallGraph.h"
#include "llvm/IR/PassManager.h"
#include "llvm/Support/Compiler.h"
#include <memory>

namespace llvm {
class BasicBlock;
class CallBase;
class Function;
class Module;
class OptimizationRemark;
class OptimizationRemarkEmitter;

class InlineAdvisor;

/// The inliner's recommendation for one call site, held by the inliner while
/// it acts on it: a mandatory decision (the always-inline attribute, or the
/// mandatory-only inliner) or a cost-based one.
class InlineAdvice {
public:
  /// A mandatory decision.
  LLVM_ABI InlineAdvice(InlineAdvisor *Advisor, CallBase &CB,
                        OptimizationRemarkEmitter &ORE,
                        bool IsInliningMandatory);
  /// A cost-based decision: inlining is recommended when \p OIC is set.
  LLVM_ABI InlineAdvice(InlineAdvisor *Advisor, CallBase &CB,
                        std::optional<InlineCost> OIC,
                        OptimizationRemarkEmitter &ORE);

  InlineAdvice(InlineAdvice &&) = delete;
  InlineAdvice(const InlineAdvice &) = delete;
  ~InlineAdvice() {
    assert(Recorded && "InlineAdvice should have been informed of the "
                       "inliner's decision in all cases");
  }

  /// Exactly one of the record* APIs must be called.
  ///
  /// Call after inlining succeeded, whether or not the callee became
  /// delete-able.
  LLVM_ABI void recordInlining();

  /// Call after the decision for a call site was to not inline.
  LLVM_ABI void recordUnsuccessfulInlining(const InlineResult &Result);

  /// Call to indicate inlining was not attempted.
  void recordUnattemptedInlining() {
    markRecorded();
    assert((!Mandatory || !IsInliningRecommended) &&
           "Expected to attempt inlining");
  }

  /// Get the inlining recommendation.
  bool isInliningRecommended() const { return IsInliningRecommended; }

private:
  InlineAdvisor *const Advisor;
  /// Caller and Callee are pre-inlining.
  Function *const Caller;
  Function *const Callee;

  // Capture the context of CB before inlining, as a successful inlining may
  // change that context, and we want to report success or failure in the
  // original context.
  const DebugLoc DLoc;
  const BasicBlock *const Block;
  OptimizationRemarkEmitter &ORE;
  const bool IsInliningRecommended;
  const bool Mandatory;
  /// The cost of a recommended cost-based decision.
  const std::optional<InlineCost> OIC;

  void markRecorded() {
#ifndef NDEBUG
    assert(!Recorded && "Recording should happen exactly once");
    Recorded = true;
#endif
  }

#ifndef NDEBUG
  bool Recorded = false;
#endif
};

/// Gives the inliner its advice: the mandatory decision, or the cost-based one
/// from the inline parameters.
class InlineAdvisor {
public:
  InlineAdvisor(FunctionAnalysisManager &FAM, InlineParams Params)
      : FAM(FAM), Params(Params) {}
  InlineAdvisor(InlineAdvisor &&) = delete;

  /// Get an InlineAdvice containing a recommendation on whether to
  /// inline or not. \p CB is assumed to be a direct call. \p FAM is assumed to
  /// be up-to-date wrt previous inlining decisions. \p MandatoryOnly indicates
  /// only mandatory (always-inline) call sites should be recommended - this
  /// allows the InlineAdvisor track such inlininings.
  LLVM_ABI InlineAdvice getAdvice(CallBase &CB, bool MandatoryOnly = false);

  const char *getAnnotatedInlinePassName() const { return "inline"; }

private:
  enum class MandatoryInliningKind { NotMandatory, Always, Never };

  static MandatoryInliningKind getMandatoryKind(CallBase &CB,
                                                FunctionAnalysisManager &FAM,
                                                OptimizationRemarkEmitter &ORE);

  OptimizationRemarkEmitter &getCallerORE(CallBase &CB);

  FunctionAnalysisManager &FAM;
  const InlineParams Params;
};

class InlineAdvisorAnalysis : public AnalysisInfoMixin<InlineAdvisorAnalysis> {
public:
  LLVM_ABI static AnalysisKey Key;
  InlineAdvisorAnalysis() = default;
  struct Result {
    Result(Module &M, ModuleAnalysisManager &MAM) : M(M), MAM(MAM) {}
    bool invalidate(Module &, const PreservedAnalyses &PA,
                    ModuleAnalysisManager::Invalidator &) {
      // Check whether the analysis has been explicitly invalidated. Otherwise,
      // it's stateless and remains preserved.
      auto PAC = PA.getChecker<InlineAdvisorAnalysis>();
      return !PAC.preservedWhenStateless();
    }
    LLVM_ABI void tryCreate(InlineParams Params);
    InlineAdvisor *getAdvisor() const { return Advisor.get(); }

  private:
    Module &M;
    ModuleAnalysisManager &MAM;
    std::unique_ptr<InlineAdvisor> Advisor;
  };

  Result run(Module &M, ModuleAnalysisManager &MAM) { return Result(M, MAM); }
};


// Default (manual policy) decision making helper APIs. Shared with the legacy
// pass manager inliner.

/// Return the cost only if the inliner should attempt to inline at the given
/// CallSite. If we return the cost, we will emit an optimisation remark later
/// using that cost, so we won't do so from this function. Return std::nullopt
/// if inlining should not be attempted.
LLVM_ABI std::optional<InlineCost>
shouldInline(CallBase &CB, TargetTransformInfo &CallerTTI,
             function_ref<InlineCost(CallBase &CB)> GetInlineCost,
             OptimizationRemarkEmitter &ORE, bool EnableDeferral = true);

/// Emit ORE message.
LLVM_ABI void
emitInlinedInto(OptimizationRemarkEmitter &ORE, DebugLoc DLoc,
                const BasicBlock *Block, const Function &Callee,
                const Function &Caller, bool IsMandatory,
                function_ref<void(OptimizationRemark &)> ExtraContext = {},
                const char *PassName = nullptr);

/// Emit ORE message based in cost (default heuristic).
LLVM_ABI void emitInlinedIntoBasedOnCost(
    OptimizationRemarkEmitter &ORE, DebugLoc DLoc, const BasicBlock *Block,
    const Function &Callee, const Function &Caller, const InlineCost &IC,
    bool ForProfileContext = false, const char *PassName = nullptr);

/// Add location info to ORE message.
LLVM_ABI void addLocationToRemarks(OptimizationRemark &Remark, DebugLoc DLoc);
} // namespace llvm
#endif // LLVM_ANALYSIS_INLINEADVISOR_H
