//===- LTO.h ----------------------------------------------------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// This file provides a way to combine bitcode files into one COFF
// file by compiling them using LLVM.
//
// If LTO is in use, your input files are not in regular COFF files
// but instead LLVM bitcode files. In that case, the linker has to
// convert bitcode files into the native format so that we can create
// a COFF file that contains native code. This file provides that
// functionality.
//
//===----------------------------------------------------------------------===//

#ifndef LLD_COFF_LTO_H
#define LLD_COFF_LTO_H

#include "lld/Common/LLVM.h"
#include "llvm/ADT/SmallString.h"
#include "llvm/ADT/SmallVector.h"

namespace llvm::lto {
struct Config;
class LTO;
}

namespace lld::coff {

class BitcodeFile;
class InputFile;
class COFFLinkerContext;

class BitcodeCompiler {
public:
  BitcodeCompiler(COFFLinkerContext &ctx);
  ~BitcodeCompiler();

  void add(BitcodeFile &f);
  llvm::SmallVector<InputFile *, 0> compile();
  void setBitcodeLibFuncs(ArrayRef<StringRef> bitcodeLibFuncs);
  void waitForLTOCleanup();

private:
  llvm::lto::LTO *ltoObj; // owned
  llvm::SmallVector<std::pair<SmallString<0>, SmallString<0>>, 0> buf;

  llvm::lto::Config createConfig();

  COFFLinkerContext &ctx;
};
}

#endif
