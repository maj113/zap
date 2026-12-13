//===- AArch64SchedPredNeoverse.td - AArch64 Sched Preds -----*- tablegen -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// This file defines scheduling predicate definitions that are used by the
// AArch64 Neoverse processors.
//
//===----------------------------------------------------------------------===//

// Auxiliary predicates.

// Check for LSL shift == 0
def NeoverseNoLSL : MCSchedPredicate<
                      CheckAll<[CheckShiftLSL,
                                CheckShiftBy0]>>;

// Check for LSL|LSR|ASR|ROR shift == 0
def NeoverseShift0 : MCSchedPredicate<
                      CheckAll<[CheckAny<[CheckShiftLSL,
					  CheckShiftLSR,
					  CheckShiftASR,
					  CheckShiftROR]>,
                                CheckShiftBy0]>>;

// W Form of extend ADD/SUB
def IsRealArithExtendW : MCSchedPredicate<
  CheckAll<[CheckOpcode<[ADDWrx, SUBWrx, ADDSWrx, SUBSWrx]>,
            CheckAny<[CheckExtUXTB, CheckExtUXTH,
                      CheckExtSXTB, CheckExtSXTH, CheckExtSXTW]>]>>;

// Identify "[SU]?(MADD|MSUB)L?" as the alias for "[SU]?(MUL|MNEG)L?".
def NeoverseMULIdiomPred : MCSchedPredicate< // <op> Rd, Rs, Rv, ZR
                             CheckAll<[CheckOpcode<
                                         [MADDWrrr, MADDXrrr,
                                          MSUBWrrr, MSUBXrrr,
                                          SMADDLrrr, UMADDLrrr,
                                          SMSUBLrrr, UMSUBLrrr]>,
                                       CheckIsReg3Zero]>>;

def NeoverseZeroMove : MCSchedPredicate<
                         CheckAny<[
                           // MOV Wd, #0
                           // MOV Xd, #0
                           CheckAll<[CheckOpcode<[MOVZWi, MOVZXi]>,
                                     CheckImmOperand<1, 0>,
                                     CheckImmOperand<2, 0>]>,
                           // MOV Wd, WZR
                           // MOV Xd, XZR
                           // MOV Wd, Wn
                           // MOV Xd, Xn
                           CheckAll<[CheckOpcode<[ORRWrs, ORRXrs]>,
                                     CheckAll<[CheckIsReg1Zero,
                                               CheckImmOperand<3, 0>]>]>,
                           // FMOV Hd, WZR
                           // FMOV Hd, XZR
                           // FMOV Sd, WZR
                           // FMOV Dd, XZR
                           CheckAll<[CheckOpcode<[FMOVWHr, FMOVXHr,
                                                  FMOVWSr, FMOVXDr]>,
                                     CheckIsReg1Zero]>,
                           // MOVI Dd, #0
                           // MOVI Vd.2D, #0
                           CheckAll<[CheckOpcode<[MOVID, MOVIv2d_ns]>,
                                     CheckImmOperand<1, 0>]>,
                           // MOV Zd, Zn
                           CheckAll<[CheckOpcode<[ORR_ZZZ]>,
                                     CheckSameRegOperand<1, 2>]>,
                           // MOV Vd, Vn
                           CheckAll<[CheckOpcode<[ORRv16i8, ORRv8i8]>,
                                     CheckSameRegOperand<1, 2>]>,
                         ]>>;

// Identify a load or store using the register offset addressing mode
// with a scaled register.
def NeoverseScaledIdxFn       : TIIPredicate<"isNeoverseScaledAddr",
                                     MCOpcodeSwitchStatement<
                                       [MCOpcodeSwitchCase<
                                          IsLoadStoreRegOffsetOp.ValidOpcodes,
                                          MCReturnStatement<
                                            CheckAny<[CheckMemScaled]>>>],
                                       MCReturnStatement<FalsePred>>>;
def NeoverseScaledIdxPred     : MCSchedPredicate<NeoverseScaledIdxFn>;
