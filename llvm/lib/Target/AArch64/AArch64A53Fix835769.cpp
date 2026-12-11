//===-- AArch64A53Fix835769.cpp -------------------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
// This pass changes code to work around Cortex-A53 erratum 835769.
// It works around it by separating code sequences that in some
// circumstances may trigger the erratum: llvm-pe moves a neighbouring
// independent instruction between them where it can, else it inserts a nop.
// The sequence is the following 2 classes of instructions:
// instr 1: mem-instr (including loads, stores and prefetches).
// instr 2: non-SIMD integer multiply-accumulate writing 64-bit X registers.
//===----------------------------------------------------------------------===//

#include "AArch64.h"
#include "AArch64Subtarget.h"
#include "llvm/ADT/Statistic.h"
#include "llvm/CodeGen/MachineFunction.h"
#include "llvm/CodeGen/MachineFunctionPass.h"
#include "llvm/CodeGen/MachineInstr.h"
#include "llvm/CodeGen/MachineInstrBuilder.h"
#include "llvm/CodeGen/TargetInstrInfo.h"
#include "llvm/Support/Debug.h"
#include "llvm/Support/raw_ostream.h"

using namespace llvm;

#define DEBUG_TYPE "aarch64-fix-cortex-a53-835769"

STATISTIC(NumNopsAdded, "Number of Nops added to work around erratum 835769");
STATISTIC(NumMoved, "Number of instructions moved to work around erratum "
                    "835769 instead of a nop");

//===----------------------------------------------------------------------===//
// Helper functions

// Is the instruction a match for the instruction that comes first in the
// sequence of instructions that can trigger the erratum?
static bool isFirstInstructionInSequence(MachineInstr *MI) {
  // Must return true if this instruction is a load, a store or a prefetch.
  switch (MI->getOpcode()) {
  case AArch64::PRFMl:
  case AArch64::PRFMroW:
  case AArch64::PRFMroX:
  case AArch64::PRFMui:
  case AArch64::PRFUMi:
    return true;
  default:
    return MI->mayLoadOrStore();
  }
}

// Is the instruction a match for the instruction that comes second in the
// sequence that can trigger the erratum?
static bool isSecondInstructionInSequence(MachineInstr *MI) {
  // Must return true for non-SIMD integer multiply-accumulates, writing
  // to a 64-bit register.
  switch (MI->getOpcode()) {
  // Erratum cannot be triggered when the destination register is 32 bits,
  // therefore only include the following.
  case AArch64::MSUBXrrr:
  case AArch64::MADDXrrr:
  case AArch64::SMADDLrrr:
  case AArch64::SMSUBLrrr:
  case AArch64::UMADDLrrr:
  case AArch64::UMSUBLrrr:
    // Erratum can only be triggered by multiply-adds, not by regular
    // non-accumulating multiplies, i.e. when Ra=XZR='11111'
    return MI->getOperand(3).getReg() != AArch64::XZR;
  default:
    return false;
  }
}


//===----------------------------------------------------------------------===//

namespace {
class AArch64A53Fix835769Impl {
public:
  bool run(MachineFunction &MF);

private:
  const TargetInstrInfo *TII;
  bool runOnBasicBlock(MachineBasicBlock &MBB);
};

class AArch64A53Fix835769Legacy : public MachineFunctionPass {
public:
  static char ID;
  explicit AArch64A53Fix835769Legacy() : MachineFunctionPass(ID) {}

  bool runOnMachineFunction(MachineFunction &F) override;

  MachineFunctionProperties getRequiredProperties() const override {
    return MachineFunctionProperties().setNoVRegs();
  }

  StringRef getPassName() const override {
    return "Workaround A53 erratum 835769 pass";
  }

  void getAnalysisUsage(AnalysisUsage &AU) const override {
    AU.setPreservesCFG();
    MachineFunctionPass::getAnalysisUsage(AU);
  }
};
char AArch64A53Fix835769Legacy::ID = 0;

} // end anonymous namespace

INITIALIZE_PASS(AArch64A53Fix835769Legacy, "aarch64-fix-cortex-a53-835769-pass",
                "AArch64 fix for A53 erratum 835769", false, false)

//===----------------------------------------------------------------------===//

PreservedAnalyses
AArch64A53Fix835769Pass::run(MachineFunction &MF,
                             MachineFunctionAnalysisManager &MFAM) {
  bool Changed = AArch64A53Fix835769Impl().run(MF);
  if (!Changed)
    return PreservedAnalyses::all();
  PreservedAnalyses PA = getMachineFunctionPassPreservedAnalyses();
  PA.preserveSet<CFGAnalyses>();
  return PA;
}

bool AArch64A53Fix835769Legacy::runOnMachineFunction(MachineFunction &F) {
  return AArch64A53Fix835769Impl().run(F);
}

bool AArch64A53Fix835769Impl::run(MachineFunction &MF) {
  LLVM_DEBUG(dbgs() << "***** AArch64A53Fix835769 *****\n");
  auto &STI = MF.getSubtarget<AArch64Subtarget>();
  // Fix not requested, skip pass.
  if (!STI.fixCortexA53_835769())
    return false;

  bool Changed = false;
  TII = STI.getInstrInfo();

  for (auto &MBB : MF) {
    Changed |= runOnBasicBlock(MBB);
  }
  return Changed;
}

// Return the block that was fallen through to get to MBB, if any,
// otherwise nullptr.
static MachineBasicBlock *getBBFallenThrough(MachineBasicBlock *MBB,
                                             const TargetInstrInfo *TII) {
  // Get the previous machine basic block in the function.
  MachineFunction::iterator MBBI(MBB);

  // Can't go off top of function.
  if (MBBI == MBB->getParent()->begin())
    return nullptr;

  MachineBasicBlock *TBB = nullptr, *FBB = nullptr;
  SmallVector<MachineOperand, 2> Cond;

  MachineBasicBlock *PrevBB = &*std::prev(MBBI);
  for (MachineBasicBlock *S : MBB->predecessors())
    if (S == PrevBB && !TII->analyzeBranch(*PrevBB, TBB, FBB, Cond) && !TBB &&
        !FBB)
      return S;

  return nullptr;
}

// Iterate through fallen through blocks trying to find a previous non-pseudo if
// there is one, otherwise return nullptr. Only look for instructions in
// previous blocks, not the current block, since we only use this to look at
// previous blocks.
static MachineInstr *getLastNonPseudo(MachineBasicBlock &MBB,
                                      const TargetInstrInfo *TII) {
  MachineBasicBlock *FMBB = &MBB;

  // If there is no non-pseudo in the current block, loop back around and try
  // the previous block (if there is one).
  while ((FMBB = getBBFallenThrough(FMBB, TII))) {
    for (MachineInstr &I : llvm::reverse(*FMBB))
      if (!I.isPseudo())
        return &I;
  }

  // There was no previous non-pseudo in the fallen through blocks
  return nullptr;
}

/// llvm-pe: whether \p A and \p B, adjacent in this order, can trade places:
/// neither reads or writes a register that the other writes, and \p Moved
/// (the one that moves next to the multiply-accumulate) is a plain
/// computation: no memory access, no control flow, no side effects, no frame
/// setup or destruction (its CFI would follow it), and no multiply-accumulate
/// itself.
static bool canSwap(const MachineInstr &A, const MachineInstr &B,
                    const MachineInstr &Moved, const TargetRegisterInfo *TRI) {
  if (Moved.isPseudo() || Moved.isMetaInstruction() || Moved.isCall() ||
      Moved.isBranch() || Moved.isTerminator() || Moved.isInlineAsm() ||
      Moved.hasUnmodeledSideEffects() || Moved.hasOrderedMemoryRef() ||
      Moved.isBundled() ||
      Moved.getFlag(MachineInstr::FrameSetup) ||
      Moved.getFlag(MachineInstr::FrameDestroy) ||
      isFirstInstructionInSequence(const_cast<MachineInstr *>(&Moved)) ||
      isSecondInstructionInSequence(const_cast<MachineInstr *>(&Moved)))
    return false;
  // A register that one of them writes, or reads for the last time (a kill
  // flag that would be wrong after the swap), must not appear in the other.
  auto Conflicts = [TRI](const MachineInstr &X, const MachineInstr &Y) {
    for (const MachineOperand &D : X.operands()) {
      if (D.isRegMask())
        return true;
      if (!D.isReg() || !D.getReg() || !(D.isDef() || D.isKill()))
        continue;
      for (const MachineOperand &O : Y.operands())
        if (O.isRegMask() ||
            (O.isReg() && O.getReg() && TRI->regsOverlap(D.getReg(),
                                                         O.getReg())))
          return true;
    }
    return false;
  };
  return !Conflicts(A, B) && !Conflicts(B, A);
}

/// llvm-pe: separates the memory instruction \p Mem from the multiply-
/// accumulate \p MAcc (in \p MBB) that is the next instruction after it by
/// moving one between them, which costs no code: the instruction after
/// \p MAcc moves before it, or, when \p Mem is right before \p MAcc in the
/// same block, the instruction before \p Mem moves after it. Returns false
/// when neither can move.
static bool separateByMove(MachineBasicBlock &MBB, MachineInstr &Mem,
                          MachineInstr &MAcc, const TargetRegisterInfo *TRI) {
  MachineBasicBlock::instr_iterator MemI = Mem.getIterator();
  MachineBasicBlock::instr_iterator MAccI = MAcc.getIterator();
  if (Mem.getParent() == &MBB && std::next(MemI) == MAccI &&
      MemI != MBB.instr_begin()) {
    MachineInstr &Prev = *std::prev(MemI);
    if (canSwap(Prev, Mem, Prev, TRI)) {
      MBB.splice(MAccI, &MBB, Prev.getIterator());
      ++NumMoved;
      return true;
    }
  }
  MachineBasicBlock::instr_iterator NextI = std::next(MAccI);
  if (NextI != MBB.instr_end() && canSwap(MAcc, *NextI, *NextI, TRI)) {
    MBB.splice(MAccI, &MBB, NextI);
    ++NumMoved;
    return true;
  }
  return false;
}

static void insertNopBeforeInstruction(MachineBasicBlock &MBB, MachineInstr* MI,
                                       const TargetInstrInfo *TII) {
  // If we are the first instruction of the block, put the NOP at the end of
  // the previous fallthrough block
  if (MI == MBB.getFirstNonDebugInstr()) {
    MachineInstr *I = getLastNonPseudo(MBB, TII);
    assert(I && "Expected instruction");
    DebugLoc DL = I->getDebugLoc();
    BuildMI(I->getParent(), DL, TII->get(AArch64::NOP));
  } else {
    DebugLoc DL = MI->getDebugLoc();
    BuildMI(MBB, MI, DL, TII->get(AArch64::NOP));
  }

  ++NumNopsAdded;
}

bool AArch64A53Fix835769Impl::runOnBasicBlock(MachineBasicBlock &MBB) {
  bool Changed = false;
  LLVM_DEBUG(dbgs() << "Running on MBB: " << MBB
                    << " - scanning instructions...\n");

  // First, scan the basic block, looking for a sequence of 2 instructions
  // that match the conditions under which the erratum may trigger.

  // List of the sequences found: their memory and multiply-accumulate
  // instructions.
  std::vector<std::pair<MachineInstr *, MachineInstr *>> Sequences;
  unsigned Idx = 0;
  MachineInstr *PrevInstr = nullptr;

  // Try and find the last non-pseudo instruction in any fallen through blocks,
  // if there isn't one, then we use nullptr to represent that.
  PrevInstr = getLastNonPseudo(MBB, TII);

  for (auto &MI : MBB) {
    MachineInstr *CurrInstr = &MI;
    LLVM_DEBUG(dbgs() << "  Examining: " << MI);
    if (PrevInstr) {
      LLVM_DEBUG(dbgs() << "    PrevInstr: " << *PrevInstr
                        << "    CurrInstr: " << *CurrInstr
                        << "    isFirstInstructionInSequence(PrevInstr): "
                        << isFirstInstructionInSequence(PrevInstr) << "\n"
                        << "    isSecondInstructionInSequence(CurrInstr): "
                        << isSecondInstructionInSequence(CurrInstr) << "\n");
      if (isFirstInstructionInSequence(PrevInstr) &&
          isSecondInstructionInSequence(CurrInstr)) {
        LLVM_DEBUG(dbgs() << "   ** pattern found at Idx " << Idx << "!\n");
        (void) Idx;
        Sequences.push_back({PrevInstr, CurrInstr});
      }
    }
    if (!CurrInstr->isPseudo())
      PrevInstr = CurrInstr;
    ++Idx;
  }

  LLVM_DEBUG(dbgs() << "Scan complete, " << Sequences.size()
                    << " occurrences of pattern found.\n");

  // Then update the basic block, moving an instruction or inserting a nop
  // between the detected sequences.
  const TargetRegisterInfo *TRI = MBB.getParent()->getSubtarget().getRegisterInfo();
  for (auto [Mem, MI] : Sequences) {
    Changed = true;
    if (separateByMove(MBB, *Mem, *MI, TRI))
      continue;
    insertNopBeforeInstruction(MBB, MI, TII);
  }

  return Changed;
}

// Factory function used by AArch64TargetMachine to add the pass to
// the passmanager.
FunctionPass *llvm::createAArch64A53Fix835769LegacyPass() {
  return new AArch64A53Fix835769Legacy();
}
