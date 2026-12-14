//===- llvm/TargetParser/Win32/Host.inc -------------------------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// This file implements the Win32 Host support.
//
//===----------------------------------------------------------------------===//

// We need to include config.h here because LLVM_DEFAULT_TARGET_TRIPLE is not
// defined in llvm-config.h if it is unset.
#include "llvm/Config/config.h"
#include "llvm/Support/Windows/WindowsSupport.h"
#include <cstdio>
#include <string>

using namespace llvm;

std::string sys::getDefaultTargetTriple() { return LLVM_DEFAULT_TARGET_TRIPLE; }
