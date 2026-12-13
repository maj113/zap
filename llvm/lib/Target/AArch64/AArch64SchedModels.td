//===-- AArch64SchedModels.td - AArch64 scheduling models --*- tablegen -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// The scheduling models Zap builds, and the model each CPU family schedules
// with. The processor definitions name the families below, never a model, so
// a family whose model is not kept points at the nearest kept model here and
// its include goes; -mcpu and -mtune keep accepting every CPU name.
//
//===----------------------------------------------------------------------===//

include "AArch64SchedA320.td"
include "AArch64SchedA53.td"
include "AArch64SchedA55.td"
include "AArch64SchedA510.td"
include "AArch64SchedA57.td"
include "AArch64SchedC1Nano.td"
include "AArch64SchedC1Ultra.td"
include "AArch64SchedC1Premium.td"
include "AArch64SchedCyclone.td"
include "AArch64SchedFalkor.td"
include "AArch64SchedKryo.td"
include "AArch64SchedExynosM3.td"
include "AArch64SchedExynosM4.td"
include "AArch64SchedExynosM5.td"
include "AArch64SchedThunderX.td"
include "AArch64SchedThunderX2T99.td"
include "AArch64SchedA64FX.td"
include "AArch64SchedThunderX3T110.td"
include "AArch64SchedTSV110.td"
include "AArch64SchedHIP12.td"
include "AArch64SchedAmpere1.td"
include "AArch64SchedAmpere1B.td"
include "AArch64SchedNeoverseN1.td"
include "AArch64SchedNeoverseN2.td"
include "AArch64SchedNeoverseN3.td"
include "AArch64SchedNeoverseV1.td"
include "AArch64SchedNeoverseV2.td"
include "AArch64SchedNeoverseV3.td"
include "AArch64SchedNeoverseV3AE.td"
include "AArch64SchedOlympus.td"
include "AArch64SchedOryon.td"

defvar A64FXSched         = A64FXModel;
defvar Ampere1BSched      = Ampere1BModel;
defvar Ampere1Sched       = Ampere1Model;
defvar C1NanoSched        = C1NanoModel;
defvar C1PremiumSched     = C1PremiumModel;
defvar C1UltraSched       = C1UltraModel;
defvar CortexA320Sched    = CortexA320Model;
defvar CortexA510Sched    = CortexA510Model;
defvar CortexA53Sched     = CortexA53Model;
defvar CortexA55Sched     = CortexA55Model;
defvar CortexA57Sched     = CortexA57Model;
defvar CycloneSched       = CycloneModel;
defvar ExynosM3Sched      = ExynosM3Model;
defvar ExynosM4Sched      = ExynosM4Model;
defvar ExynosM5Sched      = ExynosM5Model;
defvar FalkorSched        = FalkorModel;
defvar HIP12Sched         = HIP12Model;
defvar KryoSched          = KryoModel;
defvar NeoverseN1Sched    = NeoverseN1Model;
defvar NeoverseN2Sched    = NeoverseN2Model;
defvar NeoverseN3Sched    = NeoverseN3Model;
defvar NeoverseV1Sched    = NeoverseV1Model;
defvar NeoverseV2Sched    = NeoverseV2Model;
defvar NeoverseV3AESched  = NeoverseV3AEModel;
defvar NeoverseV3Sched    = NeoverseV3Model;
defvar OlympusSched       = OlympusModel;
defvar OryonSched         = OryonModel;
defvar TSV110Sched        = TSV110Model;
defvar ThunderX2T99Sched  = ThunderX2T99Model;
defvar ThunderX3T110Sched = ThunderX3T110Model;
defvar ThunderXT8XSched   = ThunderXT8XModel;
