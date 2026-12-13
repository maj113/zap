//===-- TargetOptionsCommandFlags.h ----------------------------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// Helper to create TargetOptions from command line flags.
//
//===----------------------------------------------------------------------===//

#ifndef LLD_COMMON_TARGETOPTIONSCOMMANDFLAGS_H
#define LLD_COMMON_TARGETOPTIONSCOMMANDFLAGS_H

#include "llvm/Target/TargetOptions.h"
#include <string>

namespace lld {
// The target options of LTO code generation: .init_array, those the -mllvm
// (-plugin-opt=-) options of llvm::BackendOptions set, and the MC options.
llvm::TargetOptions
getTargetOptions(const llvm::cl::LibraryOptionsContext &libraryOptions);
// The CPU of LTO code generation, which -mllvm -mcpu= (-plugin-opt=mcpu=)
// names.
std::string getCPUStr();
}

#endif
