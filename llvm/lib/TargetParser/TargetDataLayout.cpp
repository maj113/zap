//===--- TargetDataLayout.cpp - Map Triple to LLVM data layout string -----===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "llvm/ADT/StringRef.h"
#include "llvm/TargetParser/Triple.h"
#include <string>
using namespace llvm;

static StringRef getManglingComponent(const Triple &T) {
  if (T.isOSBinFormatMachO())
    return "-m:o";
  if (T.isOSWindows() && T.isOSBinFormatCOFF())
    return "-m:w";
  return "-m:e";
}

static std::string computeAArch64DataLayout(const Triple &TT) {
  if (TT.isOSBinFormatMachO())
    return "e-m:o-p270:32:32-p271:32:32-p272:64:64-i64:64-i128:128-n32:64-S128-"
           "Fn32";
  if (TT.isOSBinFormatCOFF())
    return "e-m:w-p270:32:32-p271:32:32-p272:64:64-p:64:64-i32:32-i64:64-"
           "i128:128-n32:64-S128-Fn32";
  return "e-m:e-p270:32:32-p271:32:32-p272:64:64-i8:8:32-i16:16:32-i64:64-"
         "i128:128-n32:64-S128-Fn32";
}

static std::string computeX86DataLayout(const Triple &TT) {
  std::string Ret("e");
  Ret += getManglingComponent(TT);
  Ret += "-p270:32:32-p271:32:32-p272:64:64-i64:64-i128:128-f80:128-"
         "n8:16:32:64-S128";
  return Ret;
}

std::string Triple::computeDataLayout(StringRef ABIName) const {
  switch (getArch()) {
  case Triple::aarch64:
    return computeAArch64DataLayout(*this);
  case Triple::x86_64:
    return computeX86DataLayout(*this);
  default:
    // No backend, so no fixed LLVM data layout.
    return "";
  }
}
