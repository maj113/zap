//===- AArch64SchedPredicates.td - AArch64 Sched Preds -----*- tablegen -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// This file defines scheduling predicate definitions that are used by the
// AArch64 subtargets.
//
//===----------------------------------------------------------------------===//

// Function mappers.

// Check the extension type in arithmetic instructions.
let FunctionMapper = "AArch64_AM::getArithExtendType" in {
  def CheckExtUXTB                      : CheckImmOperand_s<3, "AArch64_AM::UXTB">;
  def CheckExtUXTH                      : CheckImmOperand_s<3, "AArch64_AM::UXTH">;
  def CheckExtUXTW                      : CheckImmOperand_s<3, "AArch64_AM::UXTW">;
  def CheckExtUXTX                      : CheckImmOperand_s<3, "AArch64_AM::UXTX">;
  def CheckExtSXTB                      : CheckImmOperand_s<3, "AArch64_AM::SXTB">;
  def CheckExtSXTH                      : CheckImmOperand_s<3, "AArch64_AM::SXTH">;
  def CheckExtSXTW                      : CheckImmOperand_s<3, "AArch64_AM::SXTW">;
  def CheckExtSXTX                      : CheckImmOperand_s<3, "AArch64_AM::SXTX">;
}

// Check for shifting in extended arithmetic instructions.
foreach I = {0-3} in {
  let FunctionMapper = "AArch64_AM::getArithShiftValue" in
  def CheckExtBy#I                      : CheckImmOperand<3, I>;
}

// Check for shifting in arithmetic and logic instructions.
foreach I = {0-4, 8} in {
  let FunctionMapper = "AArch64_AM::getShiftValue" in
  def CheckShiftBy#I                    : CheckImmOperand<3, I>;
}

// Check for scaling in the register offset addressing mode.
def CheckMemScaled                      : CheckImmOperand<4, 1>;

// Check the shifting type in arithmetic and logic instructions.
let FunctionMapper = "AArch64_AM::getShiftType" in {
  def CheckShiftLSL                : CheckImmOperand_s<3, "AArch64_AM::LSL">;
  def CheckShiftLSR                : CheckImmOperand_s<3, "AArch64_AM::LSR">;
  def CheckShiftASR                : CheckImmOperand_s<3, "AArch64_AM::ASR">;
  def CheckShiftROR                : CheckImmOperand_s<3, "AArch64_AM::ROR">;
  def CheckShiftMSL                : CheckImmOperand_s<3, "AArch64_AM::MSL">;
}

// Generic predicates.

// Check for ZR in a register operand.
foreach I = {0-3} in {
  def CheckIsReg#I#Zero : CheckAll<
                            [CheckIsRegOperand<I>,
                             CheckAny<
                               [CheckRegOperand<I, WZR>,
                                CheckRegOperand<I, XZR>]>]>;
}
def IsReg3ZeroPred  : MCSchedPredicate<CheckIsReg3Zero>;

// Identify arithmetic instructions with extend.
def IsArithExtOp           : CheckOpcode<[ADDWrx, ADDXrx, ADDSWrx, ADDSXrx,
                                          SUBWrx, SUBXrx, SUBSWrx, SUBSXrx,
                                          ADDXrx64, ADDSXrx64,
                                          SUBXrx64, SUBSXrx64]>;

// Identify arithmetic immediate instructions.
def IsArithImmOp           : CheckOpcode<[ADDWri, ADDXri, ADDSWri, ADDSXri,
                                          SUBWri, SUBXri, SUBSWri, SUBSXri]>;

// Identify arithmetic instructions with shift.
def IsArithShiftOp         : CheckOpcode<[ADDWrs, ADDXrs, ADDSWrs, ADDSXrs,
                                          SUBWrs, SUBXrs, SUBSWrs, SUBSXrs]>;

// Identify arithmetic instructions without shift.
def IsArithUnshiftOp       : CheckOpcode<[ADDWrr, ADDXrr, ADDSWrr, ADDSXrr,
                                          SUBWrr, SUBXrr, SUBSWrr, SUBSXrr]>;

// Identify logic immediate instructions.
def IsLogicImmOp           : CheckOpcode<[ANDWri, ANDXri,
                                          EORWri, EORXri,
                                          ORRWri, ORRXri]>;

// Identify logic instructions with shift.
def IsLogicShiftOp         : CheckOpcode<[ANDWrs, ANDXrs, ANDSWrs, ANDSXrs,
                                          BICWrs, BICXrs, BICSWrs, BICSXrs,
                                          EONWrs, EONXrs,
                                          EORWrs, EORXrs,
                                          ORNWrs, ORNXrs,
                                          ORRWrs, ORRXrs]>;

// Identify logic instructions without shift.
def IsLogicUnshiftOp       : CheckOpcode<[ANDWrr, ANDXrr, ANDSWrr, ANDSXrr,
                                          BICWrr, BICXrr, BICSWrr, BICSXrr,
                                          EONWrr, EONXrr,
                                          EORWrr, EORXrr,
                                          ORNWrr, ORNXrr,
                                          ORRWrr, ORRXrr]>;

// Identify arithmetic and logic immediate instructions.
def IsArithLogicImmOp      : CheckOpcode<!listconcat(IsArithImmOp.ValidOpcodes,
                                                     IsLogicImmOp.ValidOpcodes)>;

// Identify arithmetic and logic instructions with shift.
def IsArithLogicShiftOp    : CheckOpcode<!listconcat(IsArithShiftOp.ValidOpcodes,
                                                     IsLogicShiftOp.ValidOpcodes)>;

// Identify whether an instruction is a load using the register offset
// addressing mode.

def IsLoadRegOffsetWOp      : CheckOpcode<[PRFMroW,
                                           LDRBBroW, LDRSBWroW, LDRSBXroW,
                                           LDRHHroW, LDRSHWroW, LDRSHXroW,
                                           LDRWroW, LDRSWroW, LDRXroW,
                                           LDRBroW, LDRHroW, LDRSroW,
                                           LDRDroW, LDRQroW]>;
def IsLoadRegOffsetXOp      : CheckOpcode<[PRFMroX,
                                           LDRBBroX, LDRSBWroX, LDRSBXroX,
                                           LDRHHroX, LDRSHWroX, LDRSHXroX,
                                           LDRWroX, LDRSWroX, LDRXroX,
                                           LDRBroX, LDRHroX, LDRSroX,
                                           LDRDroX, LDRQroX]>;

def IsStoreRegOffsetWOp     : CheckOpcode<[STRBBroW, STRHHroW,
                                           STRWroW, STRXroW,
                                           STRBroW, STRHroW, STRSroW,
                                           STRDroW, STRQroW]>;
def IsStoreRegOffsetXOp     : CheckOpcode<[STRBBroX, STRHHroX,
                                           STRWroX, STRXroX,
                                           STRBroX, STRHroX, STRSroX,
                                           STRDroX, STRQroX]>;

def IsLoadStoreRegOffsetWOp : CheckOpcode<!listconcat(IsLoadRegOffsetWOp.ValidOpcodes,
                                                      IsStoreRegOffsetWOp.ValidOpcodes)>;
def IsLoadStoreRegOffsetXOp : CheckOpcode<!listconcat(IsLoadRegOffsetXOp.ValidOpcodes,
                                                      IsStoreRegOffsetXOp.ValidOpcodes)>;
def IsLoadStoreRegOffsetOp  : CheckOpcode<!listconcat(IsLoadStoreRegOffsetWOp.ValidOpcodes,
                                                      IsLoadStoreRegOffsetXOp.ValidOpcodes)>;

// Target predicates.

// Identify arithmetic instructions with an extended register.
def RegExtendedFn     : TIIPredicate<"hasExtendedReg",
                                     MCOpcodeSwitchStatement<
                                       [MCOpcodeSwitchCase<
                                         IsArithExtOp.ValidOpcodes,
                                         MCReturnStatement<
                                           CheckNot<CheckZeroOperand<3>>>>],
                                       MCReturnStatement<FalsePred>>>;

// Identify arithmetic and logic instructions with a shifted register.
def RegShiftedFn      : TIIPredicate<"hasShiftedReg",
                                     MCOpcodeSwitchStatement<
                                       [MCOpcodeSwitchCase<
                                          IsArithLogicShiftOp.ValidOpcodes,
                                          MCReturnStatement<
                                            CheckNot<CheckZeroOperand<3>>>>],
                                       MCReturnStatement<FalsePred>>>;
def RegShiftedPred    : MCSchedPredicate<RegShiftedFn>;

// Identify a load or store using the register offset addressing mode where the
// index requires extension or scaling.  The W forms always extend Wm to 64 bits;
// the X forms use uxtx/sxtx, which are no-ops, so only the scaling bit matters.
def ScaledIdxFn       : TIIPredicate<"isScaledAddr",
                                     MCOpcodeSwitchStatement<
                                       [MCOpcodeSwitchCase<
                                          IsLoadStoreRegOffsetWOp.ValidOpcodes,
                                          MCReturnStatement<TruePred>>,
                                        MCOpcodeSwitchCase<
                                          IsLoadStoreRegOffsetXOp.ValidOpcodes,
                                          MCReturnStatement<CheckMemScaled>>],
                                       MCReturnStatement<FalsePred>>>;
def ScaledIdxPred     : MCSchedPredicate<ScaledIdxFn>;

// Special cases.

// Check for LSL shift <= 4
def IsCheapLSL        : MCSchedPredicate<
                          CheckAll<
                            [CheckShiftLSL,
                             CheckAny<
                               [CheckShiftBy0,
                                CheckShiftBy1,
                                CheckShiftBy2,
                                CheckShiftBy3,
                                CheckShiftBy4]>]>>;

// Idioms.

// Identify an instruction that effectively transfers a register to another.
def IsCopyIdiomFn     : TIIPredicate<"isCopyIdiom",
                                     MCOpcodeSwitchStatement<
                                       [// MOV {Rd, SP}, {SP, Rn} =>
                                        // ADD {Rd, SP}, {SP, Rn}, #0
                                        MCOpcodeSwitchCase<
                                          [ADDWri, ADDXri],
                                          MCReturnStatement<
                                            CheckAll<
                                              [CheckAny<
                                                 [CheckRegOperand<0, WSP>,
                                                  CheckRegOperand<0, SP>,
                                                  CheckRegOperand<1, WSP>,
                                                  CheckRegOperand<1, SP>]>,
                                               CheckZeroOperand<2>]>>>,
                                        // MOV Rd, Rm =>
                                        // ORR Rd, ZR, Rm, LSL #0
                                        MCOpcodeSwitchCase<
                                          [ORRWrs, ORRXrs],
                                          MCReturnStatement<
                                            CheckAll<
                                              [CheckIsReg1Zero,
                                               CheckIsRegOperand<2>,
                                               CheckShiftBy0]>>>],
                                       MCReturnStatement<FalsePred>>>;

// Identify an instruction that effectively resets a FP register to zero.
def IsZeroFPIdiomFn   : TIIPredicate<"isZeroFPIdiom",
                                     MCOpcodeSwitchStatement<
                                       [// MOVI Vd, #0
                                        MCOpcodeSwitchCase<
                                          [MOVIv8b_ns, MOVIv16b_ns,
                                           MOVID, MOVIv2d_ns],
                                          MCReturnStatement<CheckZeroOperand<1>>>,
                                        // MOVI Vd, #0, LSL #0
                                        MCOpcodeSwitchCase<
                                          [MOVIv4i16, MOVIv8i16,
                                           MOVIv2i32, MOVIv4i32],
                                          MCReturnStatement<
                                            CheckAll<
                                              [CheckZeroOperand<1>,
                                               CheckZeroOperand<2>]>>>],
                                       MCReturnStatement<FalsePred>>>;

// Identify EXTR as the alias for ROR (immediate).
def IsRORImmIdiomPred : MCSchedPredicate< // EXTR Rd, Rs, Rs, #Imm
                          CheckAll<[CheckOpcode<[EXTRWrri, EXTRXrri]>,
                                    CheckSameRegOperand<1, 2>]>>;

// LSL Rd, Rn, #s alias of UBFM Rd, Rn, #(N-s), #(N-s-1)
class IsUBFMLSLImm<Instruction Opc, int Width> : CheckAll<[
       CheckOpcode<[Opc]>,
       CheckAny<!foreach(Shift, !range(1, Width),
         CheckAll<[CheckImmOperand<2, !sub(Width, Shift)>,
                   CheckImmOperand<3, !sub(!sub(Width, Shift), 1)>]>)>]>;

// LSR Rd, Rn, #s alias of UBFM Rd, Rn, #s, #(N-1)
class IsUBFMLSRImm<Instruction Opc, int Width> : CheckAll<[
       CheckOpcode<[Opc]>,
       CheckImmOperandRange<2, 0, !sub(Width, 1)>,
       CheckImmOperand<3, !sub(Width, 1)>]>;

// UXTB Wd, Wn alias of UBFM Wd, Wn, #0, #7
class IsUBFMUXTBImm<Instruction Opc> : CheckAll<[
       CheckOpcode<[Opc]>,
       CheckImmOperand<2, 0>,
       CheckImmOperand<3, 7>]>;

// ASR Rd, Rn, #s alias of SBFM Rd, Rn, #s, #(N-1)
class IsSBFMASRImm<Instruction Opc, int Width> : CheckAll<[
       CheckOpcode<[Opc]>,
       CheckImmOperandRange<2, 0, !sub(Width, 1)>,
       CheckImmOperand<3, !sub(Width, 1)>]>;

