//===- Entry.cpp - How a Zap process starts and ends ----------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// The start and end of Zap's programs (the shipped clang, lld, llvm-ar and
// llvm-profdata, and the TableGen programs), which link no C runtime start
// files: Windows/Entry.inc and Unix/Entry.inc.
//
//===----------------------------------------------------------------------===//

#ifdef _WIN32
#include "Windows/Entry.inc"
#else
#include "Unix/Entry.inc"
#endif
