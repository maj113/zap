//===- Args.h ---------------------------------------------------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef LLD_ARGS_H
#define LLD_ARGS_H

#include "lld/Common/LLVM.h"
#include "llvm/Option/OptTable.h"
#include "llvm/Support/CodeGen.h"
#include "llvm/Support/MemoryBuffer.h"

namespace llvm {
namespace opt {
class InputArgList;
}
} // namespace llvm

namespace lld {

// The masks of the visibilities in lld/Common/Options.td, the option table
// that ld.lld (llvm::opt::DefaultVis), lld-link and ld64.lld share.
enum OptionVisibility : unsigned {
  COFFOption = 1u << 1,
  MachOOption = 1u << 2,
};

// The option table of lld/Common/Options.td. The three linkers use the one
// table; each parses with its own visibility.
class LinkerOptTable : public llvm::opt::OptTable {
public:
  LinkerOptTable();
};

// Create enum with OPT_xxx values for each option in Options.td
enum {
  OPT_INVALID = 0,
#define OPTION(...) LLVM_MAKE_OPT_ID(__VA_ARGS__),
#include "lld/Common/Options.inc"
#undef OPTION
};

namespace args {

int getCGOptLevel(int optLevelLTO);

int64_t getInteger(llvm::opt::InputArgList &args, unsigned key,
                   int64_t Default);

int64_t getHex(llvm::opt::InputArgList &args, unsigned key, int64_t Default);

llvm::SmallVector<StringRef, 0> getStrings(llvm::opt::InputArgList &args,
                                           int id);

uint64_t getZOptionValue(llvm::opt::InputArgList &args, int id, StringRef key,
                         uint64_t Default);

llvm::SmallVector<StringRef, 0> getLines(MemoryBufferRef mb);

StringRef getFilenameWithoutExe(StringRef path);

} // namespace args
} // namespace lld

#endif
