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

include "AArch64SchedA510.td"
include "AArch64SchedCyclone.td"
include "AArch64SchedNeoverseN1.td"
include "AArch64SchedNeoverseN2.td"
include "AArch64SchedNeoverseV1.td"

defvar A64FXSched         = NeoverseV1Model;
defvar Ampere1BSched      = NeoverseN1Model;
defvar Ampere1Sched       = NeoverseN1Model;
defvar C1NanoSched        = CortexA510Model;
defvar C1PremiumSched     = NeoverseN2Model;
defvar C1UltraSched       = NeoverseV1Model;
defvar CortexA320Sched    = CortexA510Model;
defvar CortexA510Sched    = CortexA510Model;
defvar CortexA53Sched     = CortexA510Model;
defvar CortexA55Sched     = CortexA510Model;
defvar CortexA57Sched     = NeoverseN1Model;
defvar CycloneSched       = CycloneModel;
defvar ExynosM3Sched      = NeoverseN1Model;
defvar ExynosM4Sched      = NeoverseN1Model;
defvar ExynosM5Sched      = NeoverseN1Model;
defvar FalkorSched        = NeoverseN1Model;
defvar HIP12Sched         = NeoverseN2Model;
defvar KryoSched          = NeoverseN1Model;
defvar NeoverseN1Sched    = NeoverseN1Model;
defvar NeoverseN2Sched    = NeoverseN2Model;
defvar NeoverseN3Sched    = NeoverseN2Model;
defvar NeoverseV1Sched    = NeoverseV1Model;
defvar NeoverseV2Sched    = NeoverseV1Model;
defvar NeoverseV3AESched  = NeoverseV1Model;
defvar NeoverseV3Sched    = NeoverseV1Model;
defvar OlympusSched       = NeoverseV1Model;
defvar OryonSched         = CycloneModel;
defvar TSV110Sched        = NeoverseN1Model;
defvar ThunderX2T99Sched  = NeoverseN1Model;
defvar ThunderX3T110Sched = NeoverseN1Model;
defvar ThunderXT8XSched   = CortexA510Model;
