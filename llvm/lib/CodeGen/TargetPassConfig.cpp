//===- TargetPassConfig.cpp - Target independent code generation passes ---===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// This file defines interfaces to access the target independent code
// generation passes provided by the LLVM backend.
//
//===---------------------------------------------------------------------===//

#include "llvm/CodeGen/TargetPassConfig.h"
#include "llvm/ADT/DenseMap.h"
#include "llvm/ADT/SCCIterator.h"
#include "llvm/ADT/SmallVector.h"
#include "llvm/ADT/StringRef.h"
#include "llvm/Analysis/BasicAliasAnalysis.h"
#include "llvm/Analysis/CallGraph.h"
#include "llvm/Analysis/ScopedNoAliasAA.h"
#include "llvm/Analysis/TargetTransformInfo.h"
#include "llvm/Analysis/TypeBasedAliasAnalysis.h"
#include "llvm/CodeGen/CodeGenTargetMachineImpl.h"
#include "llvm/CodeGen/MachineFunctionPass.h"
#include "llvm/CodeGen/ParallelMachineCodeGen.h"
#include "llvm/CodeGen/Passes.h"
#include "llvm/IR/LegacyPassManager.h"
#include "llvm/IR/LegacyPassManagers.h"
#include "llvm/IR/Module.h"
#include "llvm/IR/Verifier.h"
#include "llvm/MC/MCTargetOptions.h"
#include "llvm/Pass.h"
#include "llvm/Support/BackendOptions.h"
#include "llvm/Support/CodeGen.h"
#include "llvm/Support/CommandLine.h"
#include "llvm/Support/Compiler.h"
#include "llvm/Support/Debug.h"
#include "llvm/Support/ErrorHandling.h"
#include "llvm/Support/Threading.h"
#include "llvm/Target/TargetMachine.h"
#include "llvm/Transforms/Scalar.h"
#include "llvm/Transforms/Utils.h"
#include <cassert>
#include <optional>
#include <string>

using namespace llvm;

//===---------------------------------------------------------------------===//
/// TargetPassConfig
//===---------------------------------------------------------------------===//

PASS_INFO(TargetPassConfig, "Target Pass Configuration", false, false)

namespace llvm {

class PassConfigImpl {
public:
  // List of passes explicitly substituted by this target. Normally this is
  // empty, but it is a convenient way to suppress or replace specific passes
  // that are part of a standard pass pipeline without overridding the entire
  // pipeline. This mechanism allows target options to inherit a standard pass's
  // user interface. For example, a target may disable a standard pass by
  // default by substituting a pass ID of zero, and the user may still enable
  // that standard pass with an explicit command line option.
  DenseMap<AnalysisID,IdentifyingPassPtr> TargetPasses;
};

} // end namespace llvm

// Out of line virtual method.
TargetPassConfig::~TargetPassConfig() {
  delete Impl;
}

static MachineVerifierMode computeMachineVerifierMode(bool VerifyEach) {
  return VerifyEach ? MachineVerifierMode::Each : MachineVerifierMode::None;
}

// Out of line constructor provides default values for pass options.
TargetPassConfig::TargetPassConfig(TargetMachine &TM, PassManagerBase &PM)
    : ImmutablePass(ID), PM(&PM), TM(&TM) {
  Impl = new PassConfigImpl();

  // Written only when it changes: the worker pipelines of parallel machine
  // code generation are built while other threads read it.
  bool EnableIPRA = BackendOpts.EnableIPRA != BoolOrDefault::Default
                        ? BackendOpts.EnableIPRA == BoolOrDefault::True
                        // If not explicitly specified, use target default.
                        : TM.Options.EnableIPRA || TM.useIPRA();
  if (TM.Options.EnableIPRA != EnableIPRA)
    TM.Options.EnableIPRA = EnableIPRA;

  if (TM.Options.EnableIPRA)
    setRequiresCodeGenSCCOrder();

  VerifyMode = computeMachineVerifierMode(BackendOpts.VerifyMachineInstrs);
}

CodeGenOptLevel TargetPassConfig::getOptLevel() const {
  return TM->getOptLevel();
}

/// createPassConfig - Create a pass configuration object to be used by
/// addPassToEmitX methods for generating a pipeline of CodeGen passes.
///
/// Targets may override this to extend TargetPassConfig.
TargetPassConfig *
CodeGenTargetMachineImpl::createPassConfig(PassManagerBase &PM) {
  return new TargetPassConfig(*this, PM);
}

// Helper to verify the analysis is really immutable.
void TargetPassConfig::setOpt(bool &Opt, bool Val) {
  assert(!Initialized && "PassConfig is immutable");
  Opt = Val;
}

void TargetPassConfig::substitutePass(AnalysisID StandardID,
                                      IdentifyingPassPtr TargetID) {
  Impl->TargetPasses[StandardID] = TargetID;
}

IdentifyingPassPtr TargetPassConfig::getPassSubstitution(AnalysisID ID) const {
  DenseMap<AnalysisID, IdentifyingPassPtr>::const_iterator
    I = Impl->TargetPasses.find(ID);
  if (I == Impl->TargetPasses.end())
    return ID;
  return I->second;
}

bool TargetPassConfig::isPassSubstitutedOrOverridden(AnalysisID ID) const {
  IdentifyingPassPtr FinalPtr = getPassSubstitution(ID);
  return !FinalPtr.isValid() || FinalPtr.isInstance() ||
      FinalPtr.getID() != ID;
}

/// Add a pass to the PassManager, followed by the passes inserted after it.
void TargetPassConfig::addPass(Pass *P) {
  assert(!Initialized && "PassConfig is immutable");

  noteIRRegionPass(P);

  // Parallel machine code generation splits the pipeline. Immutable
  // passes stay in both parts: they are the analyses that the passes of the
  // other part may ask for (the alias analyses addIRPasses adds).
  if (leavesOutPasses() && !P->getAsImmutablePass()) {
    delete P;
    return;
  }

  if (AddingMachinePasses && VerifyMode == MachineVerifierMode::Each) {
    // Construct banner message before PM->add() as that may delete the pass.
    std::string Banner = std::string("After ") + std::string(P->getPassName());
    PM->add(P);
    PM->add(createMachineVerifierPass(Banner));
  } else {
    PM->add(P);
  }
}

/// Add a CodeGen pass at this point in the pipeline after checking for target
/// and command line overrides.
///
/// addPass cannot return a pointer to the pass instance because is internal the
/// PassManager and the instance we create here may already be freed.
AnalysisID TargetPassConfig::addPass(AnalysisID PassID) {
  IdentifyingPassPtr FinalPtr = getPassSubstitution(PassID);
  if (!FinalPtr.isValid())
    return nullptr;

  Pass *P = FinalPtr.isInstance() ? FinalPtr.getInstance()
                                  : FinalPtr.getID()->createPass();
  AnalysisID FinalID = P->getPassID();
  addPass(P); // Ends the lifetime of P.

  return FinalID;
}

void TargetPassConfig::printAndVerify(const std::string &Banner) {
  addVerifyPass(Banner);
}

void TargetPassConfig::addVerifyPass(const std::string &Banner) {
  if (VerifyMode == MachineVerifierMode::Each && !leavesOutPasses())
    PM->add(createMachineVerifierPass(Banner));
}

/// Add common target configurable passes that perform LLVM IR to IR transforms
/// following machine independent optimization.
void TargetPassConfig::addIRPasses() {
  // Before running any passes, run the verifier to determine if the input
  // coming from the front-end and/or optimizer is valid.
  if (!DisableVerify)
    addSerialPass(createVerifierPass());

  if (getOptLevel() != CodeGenOptLevel::None) {
    // Basic AliasAnalysis support.
    // Add TypeBasedAliasAnalysis before BasicAliasAnalysis so that
    // BasicAliasAnalysis wins if they disagree. This is intended to help
    // support "obvious" type-punning idioms.
    addPass(createTypeBasedAAWrapperPass());
    addPass(createScopedNoAliasAAWrapperPass());
    addPass(createBasicAAWrapperPass());

    // Run loop strength reduction before anything else.
    addPass(createLoopStrengthReducePass());
  }

  // For MachO, lower @llvm.global_dtors into @llvm.global_ctors with
  // __cxa_atexit() calls to avoid emitting the deprecated __mod_term_func.
  if (TM->getTargetTriple().isOSBinFormatMachO() &&
      !BackendOpts.DisableAtexitBasedGlobalDtorLowering)
    addPass(createLowerGlobalDtorsLegacyPass());

  // Make sure that no unreachable blocks are instruction selected.
  addPass(createUnreachableBlockEliminationPass());

  // Prepare expensive constants for SelectionDAG.
  if (getOptLevel() != CodeGenOptLevel::None) {
    addPass(createConstantHoistingPass());
    addPass(createReplaceWithVeclibLegacyPass());
    addPass(createPartiallyInlineLibCallsPass());
  }

  // Instrument function entry after all inlining.
  addPass(createPostInlineEntryExitInstrumenterPass());

  // Add scalarization of target's unsupported masked memory intrinsics pass.
  // the unsupported intrinsic will be replaced with a chain of basic blocks,
  // that stores/loads element one-by-one if the appropriate mask bit is set.
  addPass(createScalarizeMaskedMemIntrinLegacyPass());

  // Expand reduction intrinsics into shuffle sequences if the target wants to.
  addPass(createExpandReductionsPass());
}

/// Turn exception handling constructs into something the code generators can
/// handle.
void TargetPassConfig::addPassesToHandleExceptions() {
  // The module's exception model is not known when the pipeline is built, so
  // schedule the preparation pass for every model the target supports. Each
  // pass does nothing for other models. Every X86 and AArch64 triple supports
  // DwarfCFI and SjLj (Triple::getDefaultExceptionHandling), so invokes are
  // always lowered by one of these passes.

  // SjLj piggy-backs on dwarf for this bit. The cleanups done apply to both
  // Dwarf EH prepare needs to be run after SjLj prepare. Otherwise,
  // catch info can get misplaced when a selector ends up more than one block
  // removed from the parent invoke(s). This could happen when a landing
  // pad is shared by multiple invokes and is also a target of a normal
  // edge from elsewhere.
  if (TM->supportsExceptionModel(ExceptionHandling::SjLj))
    addPass(createSjLjEHPreparePass());

  // We support using both GCC-style and MSVC-style exceptions on Windows, so
  // WinEHPrepare runs in addition to DwarfEHPrepare below. Each pass will only
  // actually run if it recognizes the personality function.
  if (TM->supportsExceptionModel(ExceptionHandling::WinEH))
    addPass(createWinEHPass());

  if (TM->supportsExceptionModel(ExceptionHandling::DwarfCFI))
    addPass(createDwarfEHPass(getOptLevel()));
}

/// Add pass to prepare the LLVM IR for code generation. This should be done
/// before exception handling preparation passes.
void TargetPassConfig::addCodeGenPrepare() {
  if (getOptLevel() != CodeGenOptLevel::None)
    addPass(createCodeGenPrepareLegacyPass());
}

bool TargetPassConfig::addsMachineOutliner() const {
  const RunOutliner Mode = BackendOpts.EnableMachineOutliner;
  return TM->Options.EnableMachineOutliner &&
         getOptLevel() != CodeGenOptLevel::None &&
         Mode != RunOutliner::NeverOutline &&
         (Mode != RunOutliner::TargetDefault ||
          TM->supportsDefaultOutlining());
}

namespace {

/// Computes the order in which the passes after it compile the functions:
/// bottom-up call graph order, each strongly connected component a group, when
/// the pipeline requires it (IPRA), else module order in one group. In call
/// graph order the function passes after it run in that order
/// (legacy::FunctionOrder), as the call graph pass manager ran them; in module
/// order it only computes the order, which parallel machine code generation
/// reads, and the function passes run in module order.
class CodeGenOrderPass : public ModulePass {
  legacy::FunctionOrder &Order;
  bool SCCOrder;

public:
  static const PassInfo ID;

  CodeGenOrderPass(legacy::FunctionOrder &Order, bool SCCOrder)
      : ModulePass(ID), Order(Order), SCCOrder(SCCOrder) {}

  StringRef getPassName() const override {
    return "Compute the machine code generation order";
  }

  void getAnalysisUsage(AnalysisUsage &AU) const override {
    if (SCCOrder)
      AU.addRequired<CallGraphWrapperPass>();
    AU.setPreservesAll();
  }

  void assignPassManager(PMStack &PMS, PassManagerType T) override {
    ModulePass::assignPassManager(PMS, T);
    if (SCCOrder)
      FPPassManager::openOrdered(PMS, Order);
  }

  bool runOnModule(Module &M) override {
    Order.Functions.clear();
    Order.GroupEnds.clear();
    if (!SCCOrder) {
      for (Function &F : M)
        if (!F.isDeclaration())
          Order.Functions.push_back(&F);
      Order.GroupEnds.push_back(Order.Functions.size());
      return false;
    }
    // A group without a defined function would only free the analyses again.
    CallGraph &CG = getAnalysis<CallGraphWrapperPass>().getCallGraph();
    for (scc_iterator<CallGraph *> I = scc_begin(&CG); !I.isAtEnd(); ++I) {
      for (CallGraphNode *N : *I)
        if (Function *F = N->getFunction(); F && !F->isDeclaration())
          Order.Functions.push_back(F);
      unsigned End = Order.Functions.size();
      if (End != (Order.GroupEnds.empty() ? 0 : Order.GroupEnds.back()))
        Order.GroupEnds.push_back(End);
    }
    return false;
  }
};

} // end anonymous namespace

PASS_INFO(CodeGenOrderPass, "Compute the machine code generation order", false,
          false)

/// The machine code generation order: for parallel machine code generation
/// (the main pipeline), and for IPRA, which reads the register masks of the
/// callees that bottom-up call graph order compiles first.
void TargetPassConfig::addCodeGenOrderPass() {
  if (Role == PCGRole::Main)
    addPass(new CodeGenOrderPass(PCG->Order, requiresCodeGenSCCOrder()));
  else if (requiresCodeGenSCCOrder())
    addPass(new CodeGenOrderPass(Order, /*SCCOrder=*/true));
}

/// Add common passes that perform LLVM IR to IR transforms in preparation for
/// instruction selection.
void TargetPassConfig::addISelPrepare() {
  addPreISel();

  addCodeGenOrderPass();

  beginPCGRange();

  addPass(createInlineAsmPreparePass());

  // Add the stack protection pass: it only protects functions that have the
  // corresponding attributes.
  addPass(createStackProtectorPass());

  // All passes which modify the LLVM IR are now complete; run the verifier
  // to ensure that the IR is valid.
  // With parallel machine code generation, beginPCGRange adds the verifier.
  if (!DisableVerify && Role == PCGRole::Serial)
    addPass(createVerifierPass());
}

bool TargetPassConfig::addCoreISelPasses() {
  // FastISel by default at -O0, SelectionDAG otherwise.
  TM->setO0WantsFastISel(true);
  if (TM->getOptLevel() == CodeGenOptLevel::None && TM->getO0WantsFastISel())
    TM->setFastISel(true);

  if (addInstSelector())
    return true;

  // Expand pseudo-instructions emitted by ISel. Don't run the verifier before
  // FinalizeISel.
  addPass(&FinalizeISelID);

  // Print the instruction selected machine code...
  printAndVerify("After Instruction Selection");

  return false;
}

bool TargetPassConfig::addISelPasses() {
  if (TM->useEmulatedTLS())
    addPass(createLowerEmuTLSPass());

  PM->add(createTargetTransformInfoWrapperPass(TM->getTargetIRAnalysis()));
  addPass(createPreISelIntrinsicLoweringPass());
  beginIRRegion();
  addPass(createExpandIRInstsPass(getOptLevel()));
  addIRPasses();

  addCodeGenPrepare();
  addPassesToHandleExceptions();
  addISelPrepare();

  return addCoreISelPasses();
}

/// Add the complete set of target-independent postISel code generator passes.
///
/// This can be read as the standard order of major LLVM CodeGen stages. Stages
/// with nontrivial configuration or multiple passes are broken out below in
/// add%Stage routines.
///
/// Any TargetPassConfig::addXX routine may be overriden by the Target. The
/// addPre/Post methods with empty header implementations allow injecting
/// target-specific fixups just before or after major stages. Additionally,
/// targets have the flexibility to change pass order within a stage by
/// overriding default implementation of add%Stage routines below. Each
/// technique has maintainability tradeoffs because alternate pass orders are
/// not well supported. addPre/Post works better if the target pass is easily
/// tied to a common pass. But if it has subtle dependencies on multiple passes,
/// the target should override the stage instead.
///
/// TODO: We could use a single addPre/Post(ID) hook to allow pass injection
/// before/after any target-independent pass. But it's currently overkill.
void TargetPassConfig::addMachinePasses() {
  AddingMachinePasses = true;

  // Add passes that optimize machine instructions in SSA form.
  if (getOptLevel() != CodeGenOptLevel::None) {
    addMachineSSAOptimization();
  } else {
    // If the target requests it, assign local variables to stack slots relative
    // to one another and simplify frame index references where possible.
    addPass(&LocalStackSlotAllocationID);
  }

  if (TM->Options.EnableIPRA)
    addPass(createRegUsageInfoPropPass());

  // Run pre-ra passes.
  addPreRegAlloc();

  // Run register allocation and passes that are tightly coupled with it,
  // including phi elimination and scheduling.
  if (getOptimizeRegAlloc())
    addOptimizedRegAlloc();
  else
    addFastRegAlloc();

  // Run post-ra passes.
  addPostRegAlloc();

  addPass(&RemoveRedundantDebugValuesID);

  // Insert prolog/epilog code.  Eliminate abstract frame index references...
  if (getOptLevel() != CodeGenOptLevel::None) {
    addPass(&PostRAMachineSinkingID);
    addPass(&ShrinkWrapID);
  }

  // Prolog/Epilog inserter needs a TargetMachine to instantiate. But only
  // do so if it hasn't been disabled, substituted, or overridden.
  if (!isPassSubstitutedOrOverridden(&PrologEpilogCodeInserterID))
      addPass(createPrologEpilogInserterPass());

  /// Add passes that optimize machine instructions after register allocation.
  if (getOptLevel() != CodeGenOptLevel::None)
      addMachineLateOptimization();

  // Expand pseudo instructions before second scheduling pass.
  addPass(&ExpandPostRAPseudosID);

  // Run pre-sched2 passes.
  addPreSched2();

  // Second pass scheduler. Targets substitute PostMachineSchedulerID for it, or
  // insert one themselves at some other point.
  if (getOptLevel() != CodeGenOptLevel::None &&
      !TM->targetSchedulesPostRAScheduling())
    addPass(&PostRASchedulerID);

  // Basic block placement.
  if (getOptLevel() != CodeGenOptLevel::None)
    addBlockPlacement();

  addPass(&FEntryInserterID);
  addPass(&PatchableFunctionID);

  addPreEmitPass();

  if (TM->Options.EnableIPRA)
    // Collect register usage information and produce a register mask of
    // clobbered registers, to be used to optimize call sites.
    addPass(createRegUsageInfoCollector());

  // FIXME: Some backends are incompatible with running the verifier after
  // addPreEmitPass.  Maybe only pass "false" here for those targets?
  addPass(&FuncletLayoutID);

  addPass(&RemoveLoadsIntoFakeUsesID);
  addPass(&LiveDebugValuesID);

  endPCGRange();

  // llvm-pe: every function is compiled now (the outliner keeps them all).
  if (TM->Options.EnableIPRA && addsMachineOutliner())
    addPass(createIPRACalleeSavesPass());

  if (addsMachineOutliner())
    addPass(createMachineOutlinerPass(BackendOpts.EnableMachineOutliner));

  if (TM->Options.EnableStaticDataPartitioning) {
    // The static data splitter pass is a machine function pass. and
    // static data annotator pass is a module-wide pass. See the file comment
    // in StaticDataAnnotator.cpp for the motivation.
    addPass(createStaticDataSplitterLegacyPass());
    addPass(createStaticDataAnnotatorLegacyPass());
  }

  addPostBBSections();

  if (TM->Options.EnableCFIFixup)
    addPass(createCFIFixupLegacy());

  // Add passes that directly emit MI after all other MI passes.
  addPreEmitPass2();

  AddingMachinePasses = false;
}

/// Add passes that optimize machine instructions in SSA form.
void TargetPassConfig::addMachineSSAOptimization() {
  // Pre-ra tail duplication.
  addPass(&EarlyTailDuplicateLegacyID);

  // Optimize PHIs before DCE: removing dead PHI cycles may make more
  // instructions dead.
  addPass(&OptimizePHIsLegacyID);

  // This pass merges large allocas. StackSlotColoring is a different pass
  // which merges spill slots.
  addPass(&StackColoringLegacyID);

  // If the target requests it, assign local variables to stack slots relative
  // to one another and simplify frame index references where possible.
  addPass(&LocalStackSlotAllocationID);

  // With optimization, dead code should already be eliminated. However
  // there is one known exception: lowered code for arguments that are only
  // used by tail calls, where the tail calls reuse the incoming stack
  // arguments directly (see t11 in test/CodeGen/X86/sibcall.ll).
  addPass(&DeadMachineInstructionElimID);

  // Allow targets to insert passes that improve instruction level parallelism,
  // like if-conversion. Such passes will typically need dominator trees and
  // loop info, just like LICM and CSE below.
  addILPOpts();

  addPass(&EarlyMachineLICMID);
  addPass(&MachineCSELegacyID);

  addPass(&MachineSinkingLegacyID);

  addPass(&PeepholeOptimizerLegacyID);
  // Clean-up the dead code that may have been generated by peephole
  // rewriting.
  addPass(&DeadMachineInstructionElimID);
}

//===---------------------------------------------------------------------===//
/// Register Allocation Pass Configuration
//===---------------------------------------------------------------------===//

bool TargetPassConfig::getOptimizeRegAlloc() const {
  return getOptLevel() != CodeGenOptLevel::None;
}

/// Instantiate the default register allocator pass for this target for either
/// the optimized or unoptimized allocation path. This will be added to the pass
/// manager by addFastRegAlloc in the unoptimized case or addOptimizedRegAlloc
/// in the optimized case.
///
/// A target that uses the standard regalloc pass order for fast or optimized
/// allocation may still override this for per-target regalloc selection.
FunctionPass *TargetPassConfig::createTargetRegisterAllocator(bool Optimized) {
  if (Optimized)
    return createGreedyRegisterAllocator();
  else
    return createFastRegisterAllocator();
}

/// Find and instantiate the register allocation pass requested by this target
/// at the current optimization level.  Different register allocators are
/// defined as separate passes because they may require different analysis.
FunctionPass *TargetPassConfig::createRegAllocPass(bool Optimized) {
  return createTargetRegisterAllocator(Optimized);
}

bool TargetPassConfig::addRegAssignAndRewriteFast() {
  addPass(createRegAllocPass(false));

  return true;
}

bool TargetPassConfig::addRegAssignAndRewriteOptimized() {
  // Add the selected register allocation pass.
  addPass(createRegAllocPass(true));

  // Allow targets to change the register assignments before rewriting.
  addPreRewrite();

  // Finally rewrite virtual registers.
  addPass(&VirtRegRewriterID);
  return true;
}

/// Add the minimum set of target-independent passes that are required for
/// register allocation. No coalescing or scheduling. The fast register
/// allocator lowers tied operands itself, so TwoAddressInstructionPass does not
/// run.
void TargetPassConfig::addFastRegAlloc() {
  addPass(&PHIEliminationID);
  addRegAssignAndRewriteFast();
}

/// Add standard target-independent passes that are tightly coupled with
/// optimized register allocation, including coalescing, machine instruction
/// scheduling, and register allocation itself.
void TargetPassConfig::addOptimizedRegAlloc() {
  addPass(&DetectDeadLanesID);

  addPass(&InitUndefID);

  addPass(&ProcessImplicitDefsID);

  // LiveIntervals requires pure SSA form and no unreachable blocks.
  // Explicit addition of UnreachableMachineBlockElim allows stopping before or
  // after it with -stop-before/-stop-after.
  addPass(&UnreachableMachineBlockElimID);

  addPass(&LiveIntervalsID);

  // Edge splitting is smarter with machine loop info.
  addPass(&MachineLoopInfoID);
  addPass(&PHIEliminationID);

  addPass(&TwoAddressInstructionPassID);
  addPass(&RegisterCoalescerID);

  // The machine scheduler may accidentally create disconnected components
  // when moving subregister definitions around, avoid this by splitting them to
  // separate vregs before. Splitting can also improve reg. allocation quality.
  addPass(&RenameIndependentSubregsID);

  // PreRA instruction scheduling.
  addPass(&MachineSchedulerID);

  if (addRegAssignAndRewriteOptimized()) {
    // Perform stack slot coloring and post-ra machine LICM.
    addPass(&StackSlotColoringID);

    // Allow targets to expand pseudo instructions depending on the choice of
    // registers before MachineCopyPropagation.
    addPostRewrite();

    // Copy propagate to forward register uses and try to eliminate COPYs that
    // were not coalesced.
    addPass(&MachineCopyPropagationID);

    // Run post-ra machine LICM to hoist reloads / remats.
    //
    // FIXME: can this move into MachineLateOptimization?
    addPass(&MachineLICMID);
  }
}

//===---------------------------------------------------------------------===//
/// Post RegAlloc Pass Configuration
//===---------------------------------------------------------------------===//

/// Add passes that optimize machine instructions after register allocation.
void TargetPassConfig::addMachineLateOptimization() {
  // Cleanup of redundant immediate/address loads.
  addPass(&MachineLateInstrsCleanupID);

  // Branch folding must be run after regalloc and prolog/epilog insertion.
  addPass(&BranchFolderPassID);

  // Tail duplication.
  // Note that duplicating tail just increases code size and degrades
  // performance for targets that require Structured Control Flow.
  // In addition it can also make CFG irreducible. Thus we disable it.
  if (!TM->requiresStructuredCFG())
    addPass(&TailDuplicateLegacyID);

  // Copy propagation.
  addPass(&MachineCopyPropagationID);
}

/// Add standard basic block placement passes.
void TargetPassConfig::addBlockPlacement() {
  addPass(&MachineBlockPlacementID);
}
