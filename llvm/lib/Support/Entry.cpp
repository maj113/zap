//===- Entry.cpp - How a Zap process starts and ends ----------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// The start and end of the shipped programs (clang, lld, llvm-ar,
// llvm-profdata), which link no C runtime start files: Windows/Entry.inc and
// Unix/Entry.inc. The TableGen programs keep the C runtime's, whose stdio and
// locales they still use.
//
//===----------------------------------------------------------------------===//

#ifdef _WIN32
#include "Windows/Entry.inc"
#else
#include "Unix/Entry.inc"
#endif
