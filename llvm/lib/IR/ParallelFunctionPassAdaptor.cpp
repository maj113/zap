//===- ParallelFunctionPassAdaptor.cpp - Function passes on threads -------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "llvm/IR/ParallelFunctionPassAdaptor.h"
#include "llvm/ADT/DenseMap.h"
#include "llvm/ADT/STLExtras.h"
#include "llvm/ADT/SmallVector.h"
#include "llvm/IR/ConcurrentIRPhase.h"
#include "llvm/IR/DiagnosticInfo.h"
#include "llvm/IR/DiagnosticPrinter.h"
#include "llvm/IR/Function.h"
#include "llvm/IR/InstrTypes.h"
#include "llvm/IR/LLVMContext.h"
#include "llvm/IR/Module.h"
#include "llvm/IR/PassInstrumentation.h"
#include "llvm/Support/raw_ostream.h"
#include "llvm/Support/thread.h"
#include <atomic>
#include <condition_variable>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

using namespace llvm;

/// The function (index in the order) whose passes the calling thread runs.
static thread_local unsigned CurIdx = ~0u;

ParallelModuleToFunctionPassAdaptor::ParallelModuleToFunctionPassAdaptor(
    WorkerFactory MakeWorker, Preparer Prepare, PreservedAnalyses KeepWhenMoving,
    unsigned Threads, bool EagerlyInvalidate)
    : MakeWorker(std::move(MakeWorker)), Prepare(std::move(Prepare)),
      KeepWhenMoving(std::move(KeepWhenMoving)), Threads(Threads),
      EagerlyInvalidate(EagerlyInvalidate) {}

void ParallelModuleToFunctionPassAdaptor::printPipeline(
    raw_ostream &OS, function_ref<StringRef(StringRef)> MapClassName2PassName) {
  OS << "parallel-function";
  if (EagerlyInvalidate)
    OS << "<eager-inv>";
}

/// ModuleToFunctionPassAdaptor::run.
PreservedAnalyses ParallelModuleToFunctionPassAdaptor::runSerial(
    Module &M, ModuleAnalysisManager &MAM, FunctionPassManager &FPM) {
  FunctionAnalysisManager &FAM =
      MAM.getResult<FunctionAnalysisManagerModuleProxy>(M).getManager();
  PassInstrumentation PI = MAM.getResult<PassInstrumentationAnalysis>(M);
  PreservedAnalyses PA = PreservedAnalyses::all();
  for (Function &F : M) {
    if (F.isDeclaration())
      continue;
    if (!PI.runBeforePass<Function>(FPM, F))
      continue;
    PreservedAnalyses PassPA = FPM.run(F, FAM);
    FAM.invalidate(F, EagerlyInvalidate ? PreservedAnalyses::none() : PassPA);
    PI.runAfterPass(FPM, F, PassPA);
    PA.intersect(std::move(PassPA));
  }
  PA.preserveSet<AllAnalysesOn<Function>>();
  PA.preserve<FunctionAnalysisManagerModuleProxy>();
  return PA;
}

PreservedAnalyses
ParallelModuleToFunctionPassAdaptor::run(Module &M,
                                         ModuleAnalysisManager &MAM) {
  std::vector<Function *> Order;
  for (Function &F : M)
    if (!F.isDeclaration())
      Order.push_back(&F);
  unsigned N = Order.size();
  // Remarks come out in the order in which functions are compiled; the
  // passes' value names would change the context's name table, whose readers
  // do not lock.
  LLVMContext &Ctx = M.getContext();
  unsigned T = Ctx.getDiagHandlerPtr()->isAnyRemarkEnabled() ||
                       !Ctx.shouldDiscardValueNames()
                   ? 1
                   : std::min(Threads, N);
  if (T <= 1) {
    Worker W = MakeWorker(MAM);
    return runSerial(M, MAM, W.FPM);
  }

  FunctionAnalysisManager &FAM =
      MAM.getResult<FunctionAnalysisManagerModuleProxy>(M).getManager();
  PassInstrumentation PI = MAM.getResult<PassInstrumentationAnalysis>(M);
  if (Prepare)
    Prepare(M);
  // Formal arguments are built on first use.
  for (Function &F : M)
    (void)F.arg_begin();
  std::vector<Worker> Workers;
  Workers.reserve(T);
  for (unsigned W = 0; W != T; ++W)
    Workers.push_back(MakeWorker(MAM));

  // A function starts once its direct callers and callees before it in the
  // order are done: it reads a callee's body and attributes as the serial run
  // does, after the callee's passes for a callee before it and before them for
  // a callee after it.
  std::vector<SmallVector<unsigned, 2>> After(N);
  {
    DenseMap<const Function *, unsigned> Index;
    Index.reserve(N);
    for (unsigned I = 0; I != N; ++I)
      Index[Order[I]] = I;
    for (unsigned I = 0; I != N; ++I)
      for (const BasicBlock &BB : *Order[I])
        for (const Instruction &Inst : BB)
          if (const auto *CB = dyn_cast<CallBase>(&Inst)) {
            auto It = Index.find(dyn_cast<Function>(
                CB->getCalledOperand()->stripPointerCasts()));
            if (It == Index.end() || It->second == I)
              continue;
            if (It->second < I)
              After[I].push_back(It->second);
            else
              After[It->second].push_back(I);
          }
  }

  // Which functions are done, and how many at the start of the order are.
  std::mutex DoneMutex;
  std::condition_variable DoneCV;
  std::vector<bool> Done(N);
  unsigned DonePrefix = 0;
  std::atomic<unsigned> Next{0};
  std::vector<PreservedAnalyses> PassPAs(N, PreservedAnalyses::all());
  std::vector<SmallVector<std::pair<DiagnosticSeverity, std::string>, 0>>
      Diags(N);
  // Guards the module's FunctionAnalysisManager.
  std::mutex FAMLock;

  ConcurrentIRPhase Phase(M, [&](unsigned I) {
    std::unique_lock<std::mutex> Lock(DoneMutex);
    DoneCV.wait(Lock, [&] { return DonePrefix >= I; });
  });
  auto Work = [&](unsigned W) {
    Worker &Wk = Workers[W];
    for (unsigned I; (I = Next.fetch_add(1)) < N;) {
      // Every function before this one has started, so the functions it
      // waits for get done.
      if (!After[I].empty()) {
        std::unique_lock<std::mutex> Lock(DoneMutex);
        DoneCV.wait(Lock, [&] {
          return all_of(After[I], [&](unsigned J) { return Done[J]; });
        });
      }
      Function &F = *Order[I];
      CurIdx = I;
      Phase.setFunction(I, &F);
      if (PI.runBeforePass<Function>(Wk.FPM, F)) {
        {
          std::lock_guard<std::mutex> Lock(FAMLock);
          FAM.invalidate(F, KeepWhenMoving);
          FAM.moveCachedResults(F, *Wk.FAM);
        }
        PreservedAnalyses PassPA = Wk.FPM.run(F, *Wk.FAM);
        Wk.FAM->invalidate(F, EagerlyInvalidate ? PreservedAnalyses::none()
                                                : PassPA);
        {
          std::lock_guard<std::mutex> Lock(FAMLock);
          Wk.FAM->moveCachedResults(F, FAM);
        }
        PI.runAfterPass(Wk.FPM, F, PassPA);
        PassPAs[I] = std::move(PassPA);
      }
      Phase.setFunction(~0u, nullptr);
      CurIdx = ~0u;
      {
        std::lock_guard<std::mutex> Lock(DoneMutex);
        Done[I] = true;
        while (DonePrefix < N && Done[DonePrefix])
          ++DonePrefix;
      }
      DoneCV.notify_all();
    }
  };

  Ctx.setConcurrent(true, [&Diags](const DiagnosticInfo &DI) {
    std::string Text;
    raw_string_ostream OS(Text);
    DiagnosticPrinterRawOStream DP(OS);
    DI.print(DP);
    assert(CurIdx != ~0u && "diagnostic outside a function's passes");
    Diags[CurIdx].emplace_back(DI.getSeverity(), std::move(Text));
  });
  std::vector<llvm::thread> Pool;
  for (unsigned W = 1; W != T; ++W)
    Pool.emplace_back(std::optional<unsigned>(16u << 20), Work, W);
  Work(0);
  for (llvm::thread &Th : Pool)
    Th.join();
  Phase.end();
  Ctx.setConcurrent(false);

  for (unsigned I = 0; I != N; ++I)
    for (auto &[Severity, Text] : Diags[I])
      Ctx.diagnose(DiagnosticInfoGeneric(Text, Severity));

  PreservedAnalyses PA = PreservedAnalyses::all();
  for (PreservedAnalyses &PassPA : PassPAs)
    PA.intersect(std::move(PassPA));
  PA.preserveSet<AllAnalysesOn<Function>>();
  PA.preserve<FunctionAnalysisManagerModuleProxy>();
  return PA;
}
