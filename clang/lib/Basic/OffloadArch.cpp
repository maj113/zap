//===----------------------------------------------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
#include "clang/Basic/OffloadArch.h"

#include "llvm/ADT/StringRef.h"
#include "llvm/TargetParser/Triple.h"

namespace clang {

const char *OffloadArchToString(OffloadArch A) {
  switch (A.targetArch()) {
  case OffloadArch::TargetArch::Unused:
    return "";
  case OffloadArch::TargetArch::AMDGCNSPIRV:
    return "amdgcnspirv";
  case OffloadArch::TargetArch::IntelCPU:
    return "graniterapids";
  case OffloadArch::TargetArch::Generic:
    return "generic";
  case OffloadArch::TargetArch::Unknown:
  case OffloadArch::TargetArch::NVPTX:
  case OffloadArch::TargetArch::AMDGPU:
  case OffloadArch::TargetArch::IntelGPU:
  case OffloadArch::TargetArch::IntelIGCA:
    break;
  }
  return "unknown";
}

OffloadArch StringToOffloadArch(llvm::StringRef S) {
  // The empty string denotes the "unused" architecture.
  if (S.empty())
    return OffloadArch::getUnused();
  if (S == "amdgcnspirv")
    return OffloadArch::getAMDGCNSPIRV();
  if (S == "generic")
    return OffloadArch::getGeneric();
  if (S == "graniterapids")
    return OffloadArch::getIntelCPU();
  return OffloadArch::getUnknown();
}

llvm::Triple OffloadArchToTriple(const llvm::Triple &DefaultToolchainTriple,
                                 OffloadArch ID) {
  if (ID.isAMDGCNSPIRV())
    return llvm::Triple(llvm::Triple::spirv64, llvm::Triple::NoSubArch,
                        llvm::Triple::AMD, llvm::Triple::AMDHSA);
  return {};
}

} // namespace clang
