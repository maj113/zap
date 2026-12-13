//===-- TargetOptionsCommandFlags.cpp ---------------------------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "lld/Common/TargetOptionsCommandFlags.h"
#include "llvm/ADT/StringSwitch.h"
#include "llvm/MC/MCTargetOptionsCommandFlags.h"
#include "llvm/Support/BackendOptions.h"
#include "llvm/Target/TargetOptions.h"
#include "llvm/TargetParser/Host.h"

using namespace llvm;

TargetOptions
lld::getTargetOptions(const cl::LibraryOptionsContext &libraryOptions) {
  TargetOptions options;
  options.UseInitArray = true;
  options.FunctionSections = valueOr(BackendOpts.FunctionSections, false);
  options.DataSections = valueOr(BackendOpts.DataSections, false);
  options.EmulatedTLS = valueOr(BackendOpts.EmulatedTLS, false);
  options.EnableTLSDESC = valueOr(BackendOpts.EnableTLSDESC, false);
  options.EmitStackSizeSection = BackendOpts.StackSizeSection;
  options.EmitCallGraphSection = BackendOpts.CallGraphSection;
  options.LoopAlignment = BackendOpts.AlignLoops;
  options.DebuggerTuning = StringSwitch<DebuggerKind>(BackendOpts.DebuggerTune)
                               .Case("gdb", DebuggerKind::GDB)
                               .Case("lldb", DebuggerKind::LLDB)
                               .Case("dbx", DebuggerKind::DBX)
                               .Case("sce", DebuggerKind::SCE)
                               .Default(DebuggerKind::Default);
  options.VecLib =
      StringSwitch<VectorLibrary>(BackendOpts.VectorLibrary)
          .Case("Accelerate", VectorLibrary::Accelerate)
          .Case("Darwin_libsystem_m", VectorLibrary::DarwinLibSystemM)
          .Case("LIBMVEC", VectorLibrary::LIBMVEC)
          .Case("MASSV", VectorLibrary::MASSV)
          .Case("SVML", VectorLibrary::SVML)
          .Case("sleefgnuabi", VectorLibrary::SLEEFGNUABI)
          .Case("ArmPL", VectorLibrary::ArmPL)
          .Case("AMDLIBM", VectorLibrary::AMDLIBM)
          .Default(VectorLibrary::NoLibrary);
  options.MCOptions = mc::getMCTargetOptions(libraryOptions);
  return options;
}

std::string lld::getCPUStr() {
  // "native" names the host's CPU; if it cannot be detected, the empty name
  // lets the target pick a basic default.
  if (BackendOpts.CPU == "native")
    return std::string(sys::getHostCPUName());
  return BackendOpts.CPU.str();
}
