//===-- X86SchedModels.td - X86 scheduling models ----------*- tablegen -*-===//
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

include "X86ScheduleAtom.td"
include "X86SchedSandyBridge.td"
include "X86SchedHaswell.td"
include "X86SchedBroadwell.td"
include "X86ScheduleSLM.td"
include "X86ScheduleZnver1.td"
include "X86ScheduleZnver2.td"
include "X86ScheduleZnver3.td"
include "X86ScheduleZnver4.td"
include "X86ScheduleBdVer2.td"
include "X86ScheduleBtVer2.td"
include "X86SchedSkylakeClient.td"
include "X86SchedSkylakeServer.td"
include "X86SchedIceLake.td"
include "X86SchedAlderlakeP.td"
include "X86SchedLunarlakeP.td"
include "X86SchedSapphireRapids.td"
include "X86ScheduleC864GM4.td"
include "X86ScheduleC864GM7.td"
include "X86ScheduleC864GM8.td"

defvar AlderlakePSched     = AlderlakePModel;
defvar AtomSched           = AtomModel;
defvar BdVer2Sched         = BdVer2Model;
defvar BroadwellSched      = BroadwellModel;
defvar BtVer2Sched         = BtVer2Model;
defvar C864GM4Sched        = C864GM4Model;
defvar C864GM7Sched        = C864GM7Model;
defvar C864GM8Sched        = C864GM8Model;
defvar HaswellSched        = HaswellModel;
defvar IceLakeSched        = IceLakeModel;
defvar LunarlakePSched     = LunarlakePModel;
defvar SLMSched            = SLMModel;
defvar SandyBridgeSched    = SandyBridgeModel;
defvar SapphireRapidsSched = SapphireRapidsModel;
defvar SkylakeClientSched  = SkylakeClientModel;
defvar SkylakeServerSched  = SkylakeServerModel;
defvar Znver1Sched         = Znver1Model;
defvar Znver2Sched         = Znver2Model;
defvar Znver3Sched         = Znver3Model;
defvar Znver4Sched         = Znver4Model;
