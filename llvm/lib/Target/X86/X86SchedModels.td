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

include "X86SchedSandyBridge.td"
include "X86SchedHaswell.td"
include "X86ScheduleZnver4.td"
include "X86SchedSkylakeClient.td"
include "X86SchedSkylakeServer.td"
include "X86SchedAlderlakeP.td"

defvar AlderlakePSched     = AlderlakePModel;
defvar AtomSched           = SandyBridgeModel;
defvar BdVer2Sched         = SandyBridgeModel;
defvar BroadwellSched      = HaswellModel;
defvar BtVer2Sched         = SandyBridgeModel;
defvar C864GM4Sched        = Znver4Model;
defvar C864GM7Sched        = Znver4Model;
defvar C864GM8Sched        = Znver4Model;
defvar HaswellSched        = HaswellModel;
defvar IceLakeSched        = SkylakeServerModel;
defvar LunarlakePSched     = AlderlakePModel;
defvar SLMSched            = SandyBridgeModel;
defvar SandyBridgeSched    = SandyBridgeModel;
defvar SapphireRapidsSched = SkylakeServerModel;
defvar SkylakeClientSched  = SkylakeClientModel;
defvar SkylakeServerSched  = SkylakeServerModel;
defvar Znver1Sched         = Znver4Model;
defvar Znver2Sched         = Znver4Model;
defvar Znver3Sched         = Znver4Model;
defvar Znver4Sched         = Znver4Model;
