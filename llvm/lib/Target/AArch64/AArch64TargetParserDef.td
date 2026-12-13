//===-- AArch64TargetParserDef.td - AArch64 TargetParser ---*- tablegen -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

include "llvm/Target/TargetSubtarget.td"

include "AArch64Features.td"
include "AArch64FMV.td"

// The TargetParser tables do not use the scheduling models, which depend on
// the instruction definitions. Define placeholders for the model families
// (AArch64SchedModels.td) that the processor definitions name.
def A64FXSched : SchedMachineModel;
def Ampere1BSched : SchedMachineModel;
def Ampere1Sched : SchedMachineModel;
def C1NanoSched : SchedMachineModel;
def C1PremiumSched : SchedMachineModel;
def C1UltraSched : SchedMachineModel;
def CortexA320Sched : SchedMachineModel;
def CortexA510Sched : SchedMachineModel;
def CortexA53Sched : SchedMachineModel;
def CortexA55Sched : SchedMachineModel;
def CortexA57Sched : SchedMachineModel;
def CycloneSched : SchedMachineModel;
def ExynosM3Sched : SchedMachineModel;
def ExynosM4Sched : SchedMachineModel;
def ExynosM5Sched : SchedMachineModel;
def FalkorSched : SchedMachineModel;
def HIP12Sched : SchedMachineModel;
def KryoSched : SchedMachineModel;
def NeoverseN1Sched : SchedMachineModel;
def NeoverseN2Sched : SchedMachineModel;
def NeoverseN3Sched : SchedMachineModel;
def NeoverseV1Sched : SchedMachineModel;
def NeoverseV2Sched : SchedMachineModel;
def NeoverseV3AESched : SchedMachineModel;
def NeoverseV3Sched : SchedMachineModel;
def OlympusSched : SchedMachineModel;
def OryonSched : SchedMachineModel;
def ThunderX2T99Sched : SchedMachineModel;
def ThunderX3T110Sched : SchedMachineModel;
def ThunderXT8XSched : SchedMachineModel;
def TSV110Sched : SchedMachineModel;

include "AArch64Processors.td"
