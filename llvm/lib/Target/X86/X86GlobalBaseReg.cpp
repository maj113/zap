//===- X86GlobalBaseReg.cpp - PIC Global Base Register Initialization -----===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// This file contains the pass that initializes the PIC global base register
// (the GOT address) for the large code model and for operands that need it.
//
//===----------------------------------------------------------------------===//

#include "X86.h"
#include "X86InstrInfo.h"
#include "X86MachineFunctionInfo.h"
#include "X86Subtarget.h"
#include "X86TargetMachine.h"
#include "llvm/CodeGen/MachineFunctionPass.h"
#include "llvm/CodeGen/MachineInstrBuilder.h"
#include "llvm/CodeGen/MachineRegisterInfo.h"

using namespace llvm;

namespace {
class X86GlobalBaseRegLegacy : public MachineFunctionPass {
public:
  static const PassInfo ID;
  X86GlobalBaseRegLegacy() : MachineFunctionPass(ID) {}

  bool runOnMachineFunction(MachineFunction &MF) override;

  StringRef getPassName() const override {
    return "X86 PIC Global Base Reg Initialization";
  }

  void getAnalysisUsage(AnalysisUsage &AU) const override {
    AU.setPreservesCFG();
    MachineFunctionPass::getAnalysisUsage(AU);
  }
};
} // end anonymous namespace

PASS_INFO(X86GlobalBaseRegLegacy, "X86 PIC Global Base Reg Initialization",
          false, false)

FunctionPass *llvm::createX86GlobalBaseRegLegacyPass() {
  return new X86GlobalBaseRegLegacy();
}

static bool initGlobalBaseReg(MachineFunction &MF) {
  const X86TargetMachine *TM =
      static_cast<const X86TargetMachine *>(&MF.getTarget());
  const X86Subtarget &STI = MF.getSubtarget<X86Subtarget>();

  // Only emit a global base reg in PIC mode.
  if (!TM->isPositionIndependent())
    return false;

  X86MachineFunctionInfo *X86FI = MF.getInfo<X86MachineFunctionInfo>();
  Register GlobalBaseReg = X86FI->getGlobalBaseReg();

  // If we didn't need a GlobalBaseReg, don't insert code.
  if (GlobalBaseReg == 0)
    return false;

  // Insert the set of GlobalBaseReg into the first MBB of the function
  MachineBasicBlock &FirstMBB = MF.front();
  MachineBasicBlock::iterator MBBI = FirstMBB.begin();
  DebugLoc DL = FirstMBB.findDebugLoc(MBBI);
  MachineRegisterInfo &RegInfo = MF.getRegInfo();
  const X86InstrInfo *TII = STI.getInstrInfo();

  Register PC = GlobalBaseReg;

  if (TM->getCodeModel() == CodeModel::Large) {
    // In the large code model, we are aiming for this code, though the
    // register allocation may vary:
    //   leaq .LN$pb(%rip), %rax
    //   movq $_GLOBAL_OFFSET_TABLE_ - .LN$pb, %rcx
    //   addq %rcx, %rax
    // RAX now holds address of _GLOBAL_OFFSET_TABLE_.
    Register PBReg = RegInfo.createVirtualRegister(&X86::GR64RegClass);
    Register GOTReg = RegInfo.createVirtualRegister(&X86::GR64RegClass);
    BuildMI(FirstMBB, MBBI, DL, TII->get(X86::LEA64r), PBReg)
        .addReg(X86::RIP)
        .addImm(0)
        .addReg(0)
        .addSym(MF.getPICBaseSymbol())
        .addReg(0);
    std::prev(MBBI)->setPreInstrSymbol(MF, MF.getPICBaseSymbol());
    BuildMI(FirstMBB, MBBI, DL, TII->get(X86::MOV64ri), GOTReg)
        .addExternalSymbol("_GLOBAL_OFFSET_TABLE_", X86II::MO_PIC_BASE_OFFSET);
    BuildMI(FirstMBB, MBBI, DL, TII->get(X86::ADD64rr), PC)
        .addReg(PBReg)
        .addReg(GOTReg)
        .setOperandDead(3); // implicit-def $eflags
  } else {
    // In other code models, use a RIP-relative LEA to materialize the
    // GOT.
    BuildMI(FirstMBB, MBBI, DL, TII->get(X86::LEA64r), PC)
        .addReg(X86::RIP)
        .addImm(0)
        .addReg(0)
        .addExternalSymbol("_GLOBAL_OFFSET_TABLE_")
        .addReg(0);
  }

  return true;
}

bool X86GlobalBaseRegLegacy::runOnMachineFunction(MachineFunction &MF) {
  return initGlobalBaseReg(MF);
}

