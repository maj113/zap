//===- PassManagerImpl.h - Pass management infrastructure -------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
/// \file
/// Provides implementations for PassManager and AnalysisManager template
/// methods. These classes should be explicitly instantiated for any IR unit,
/// and files doing the explicit instantiation should include this header.
///
//===----------------------------------------------------------------------===//

#ifndef LLVM_IR_PASSMANAGERIMPL_H
#define LLVM_IR_PASSMANAGERIMPL_H

#include "llvm/IR/Function.h"
#include "llvm/IR/PassInstrumentation.h"
#include "llvm/IR/PassManager.h"
#include "llvm/Support/CommandLine.h"
#include "llvm/Support/Compiler.h"
#include "llvm/Support/PrettyStackTrace.h"

namespace llvm {

template <typename IRUnitT, typename AnalysisManagerT, typename... ExtraArgTs>
PreservedAnalyses PassManager<IRUnitT, AnalysisManagerT, ExtraArgTs...>::run(
    IRUnitT &IR, AnalysisManagerT &AM, ExtraArgTs... ExtraArgs) {
  class StackTraceEntry : public PrettyStackTraceEntry {
    IRUnitT &IR;
    PassConceptT *Pass = nullptr;

  public:
    explicit StackTraceEntry(IRUnitT &IR) : IR(IR) {}

    void setPass(PassConceptT *P) { Pass = P; }

    void print(raw_ostream &OS) const override {
      OS << "Running pass \"";
      if (Pass)
        Pass->printPipeline(OS, [](StringRef ClassName) { return ClassName; });
      else
        OS << "unknown";
      OS << "\" on ";
      printIRUnitNameForStackTrace(OS, IR);
      OS << "\n";
    }
  };

  PreservedAnalyses PA = PreservedAnalyses::all();

  // Request PassInstrumentation from analysis manager, will use it to run
  // instrumenting callbacks for the passes later.
  // Here we use std::tuple wrapper over getResult which helps to extract
  // AnalysisManager's arguments out of the whole ExtraArgs set.
  PassInstrumentation PI =
      detail::getAnalysisResult<PassInstrumentationAnalysis>(
          AM, IR, std::tuple<ExtraArgTs...>(ExtraArgs...));

  StackTraceEntry Entry(IR);
  for (auto &Pass : Passes) {
    Entry.setPass(&*Pass);

    // Check the PassInstrumentation's BeforePass callbacks before running the
    // pass, skip its execution completely if asked to (callback returns
    // false).
    if (!PI.runBeforePass<IRUnitT>(*Pass, IR))
      continue;

    PreservedAnalyses PassPA = Pass->run(IR, AM, ExtraArgs...);

    // Update the analysis manager as each pass runs and potentially
    // invalidates analyses.
    AM.invalidate(IR, PassPA);

    // Finally, intersect the preserved analyses to compute the aggregate
    // preserved set for this pass manager.
    PA.intersect(std::move(PassPA));
  }

  // Invalidation was handled after each pass in the above loop for the
  // current unit of IR. Therefore, the remaining analysis results in the
  // AnalysisManager are preserved. We mark this with a set so that we don't
  // need to inspect each one individually.
  PA.preserveSet<AllAnalysesOn<IRUnitT>>();

  return PA;
}

template <typename IRUnitT, typename... ExtraArgTs>
inline AnalysisManager<IRUnitT, ExtraArgTs...>::AnalysisManager() = default;

template <typename IRUnitT, typename... ExtraArgTs>
inline AnalysisManager<IRUnitT, ExtraArgTs...>::AnalysisManager(
    AnalysisManager &&Other)
    : AnalysisPasses(std::move(Other.AnalysisPasses)),
      AnalysisResultLists(std::move(Other.AnalysisResultLists)) {
  Other.forgetLastUnit();
}

template <typename IRUnitT, typename... ExtraArgTs>
inline AnalysisManager<IRUnitT, ExtraArgTs...> &
AnalysisManager<IRUnitT, ExtraArgTs...>::operator=(AnalysisManager &&Other) {
  AnalysisPasses = std::move(Other.AnalysisPasses);
  AnalysisResultLists = std::move(Other.AnalysisResultLists);
  forgetLastUnit();
  Other.forgetLastUnit();
  return *this;
}

template <typename IRUnitT, typename... ExtraArgTs>
inline void
AnalysisManager<IRUnitT, ExtraArgTs...>::clear(IRUnitT &IR) {
  auto ResultsListI = AnalysisResultLists.find(&IR);
  if (ResultsListI == AnalysisResultLists.end())
    return;

  // Destroy and erase the results associated with this IR.
  forgetLastUnit();
  AnalysisResultLists.erase(ResultsListI);
}

template <typename IRUnitT, typename... ExtraArgTs>
inline void AnalysisManager<IRUnitT, ExtraArgTs...>::moveCachedResults(
    IRUnitT &IR, AnalysisManager &To) {
  auto ResultsListI = AnalysisResultLists.find(&IR);
  if (ResultsListI == AnalysisResultLists.end())
    return;
  [[maybe_unused]] bool Inserted =
      To.AnalysisResultLists.try_emplace(&IR, std::move(ResultsListI->second))
          .second;
  assert(Inserted && "the destination already caches results for this unit");
  AnalysisResultLists.erase(ResultsListI);
  forgetLastUnit();
  To.forgetLastUnit();
}

template <typename IRUnitT, typename... ExtraArgTs>
inline typename AnalysisManager<IRUnitT, ExtraArgTs...>::ResultConceptT &
AnalysisManager<IRUnitT, ExtraArgTs...>::getResultImpl(
    AnalysisKey *ID, IRUnitT &IR, ExtraArgTs... ExtraArgs) {
  if (ResultConceptT *Cached = getCachedResultImpl(ID, IR))
    return *Cached;

  // We don't have a cached result for this unit: look up the pass and run it
  // to produce a result, which we then add to the cache.
  auto &P = this->lookUpPass(ID);

  // The instrumentation result is cached before the analysis it used to
  // instrument, which keeps the order of the cached results.
  if (ID != PassInstrumentationAnalysis::ID())
    (void)getResult<PassInstrumentationAnalysis>(IR, ExtraArgs...);

  // Run the analysis first: running it can recursively cache other results
  // and move the result lists.
  auto Result = P.run(IR, *this, std::forward<ExtraArgTs>(ExtraArgs)...);
  ResultConceptT *ResultPtr = Result.get();
  auto [ListI, NewUnit] = AnalysisResultLists.try_emplace(&IR);
  if (NewUnit)
    forgetLastUnit();
  ListI->second.emplace_back(ID, std::move(Result));

  return *ResultPtr;
}

template <typename IRUnitT, typename... ExtraArgTs>
inline void AnalysisManager<IRUnitT, ExtraArgTs...>::invalidate(
    IRUnitT &IR, const PreservedAnalyses &PA) {
  // We're done if all analyses on this IR unit are preserved.
  if (PA.allAnalysesInSetPreserved<AllAnalysesOn<IRUnitT>>())
    return;

  auto ResultsListI = AnalysisResultLists.find(&IR);
  if (ResultsListI == AnalysisResultLists.end())
    return;
  AnalysisResultListT &ResultsList = ResultsListI->second;

  // Track whether each result is invalidated, indexed like ResultsList. The
  // buffer is taken from the manager to reuse its allocation; a nested call
  // would find it empty and use its own.
  SmallVector<uint8_t, 0> State = std::move(InvalidationState);
  State.assign(ResultsList.size(), Invalidator::Unvisited);
  Invalidator Inv(&ResultsList, State, IR);
  bool AnyInvalidated = false;
  for (size_t Idx = 0, E = ResultsList.size(); Idx != E; ++Idx) {
    // A result already handled via the Invalidator keeps its state. Otherwise
    // let the result invalidate itself, giving it the Invalidator so it can
    // recursively query for any dependencies it has and record the result.
    if (State[Idx] == Invalidator::Unvisited) {
      bool IsInvalid = ResultsList[Idx].second->invalidate(IR, PA, Inv);
      assert(State[Idx] == Invalidator::Unvisited &&
             "Should never have already visited this ID, likely indicates a "
             "cycle!");
      State[Idx] = IsInvalid ? Invalidator::Invalid : Invalidator::Valid;
    }
    AnyInvalidated |= State[Idx] == Invalidator::Invalid;
  }

  // Now erase the results that were marked above as invalidated.
  if (AnyInvalidated) {
    size_t WriteIdx = 0;
    for (size_t ReadIdx = 0, E = ResultsList.size(); ReadIdx < E; ++ReadIdx) {
      if (State[ReadIdx] != Invalidator::Invalid) {
        if (WriteIdx != ReadIdx)
          ResultsList[WriteIdx] = std::move(ResultsList[ReadIdx]);
        ++WriteIdx;
      }
    }
    ResultsList.resize(WriteIdx);
  }
  InvalidationState = std::move(State);

  if (ResultsList.empty()) {
    forgetLastUnit();
    AnalysisResultLists.erase(&IR);
  }
}
} // end namespace llvm

#endif // LLVM_IR_PASSMANAGERIMPL_H
