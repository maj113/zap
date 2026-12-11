//===- tools/lld/lld.cpp - Linker Driver Dispatcher -----------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// This file contains the main function of the lld executable. The main
// function is a thin wrapper which dispatches to the platform specific
// driver.
//
// lld is a single executable that contains three different linkers for ELF,
// COFF and Mach-O. The main function dispatches according to argv[0] (i.e.
// command name). The most common name for each target is shown below:
//
//  - ld.lld:    ELF (Unix)
//  - ld64:      Mach-O (macOS)
//  - lld-link:  COFF (Windows)
//
// lld can be invoked as "lld" along with "-flavor" option. This is for
// backward compatibility and not recommended.
//
//===----------------------------------------------------------------------===//

#include "lld/Common/ErrorHandler.h"
#include "llvm/ADT/ArrayRef.h"
#include "llvm/ADT/SmallVector.h"
#include "llvm/ADT/StringSwitch.h"
#include "llvm/Support/Driver.h"
#include "llvm/Support/Path.h"
#include "llvm/Support/Process.h"
#include "llvm/Support/raw_ostream.h"

using namespace lld;
using namespace llvm;
using namespace llvm::sys;

namespace lld {
#define LLD_DRIVER(name)                                                       \
  namespace name {                                                             \
  bool link(llvm::ArrayRef<const char *> args, llvm::raw_ostream &stdoutOS,    \
            llvm::raw_ostream &stderrOS, bool exitEarly, bool disableOutput);  \
  }
LLD_DRIVER(coff)
LLD_DRIVER(elf)
LLD_DRIVER(macho)
#undef LLD_DRIVER
} // namespace lld

namespace {
enum Flavor {
  Invalid,
  Gnu,     // -flavor gnu
  WinLink, // -flavor link
  Darwin,  // -flavor darwin
};
} // namespace

static void err(const Twine &s) { llvm::errs() << s << "\n"; }

static Flavor getFlavor(StringRef s) {
  return StringSwitch<Flavor>(s)
      .CasesLower({"ld", "ld.lld", "gnu"}, Gnu)
      .CaseLower("link", WinLink)
      .CasesLower({"ld64", "ld64.lld", "darwin"}, Darwin)
      .Default(Invalid);
}

static Flavor parseProgname(StringRef progname) {
  // Use GNU driver for "ld" by default.
  if (progname == "ld")
    return Gnu;

  // Progname may be something like "lld-gnu". Parse it.
  SmallVector<StringRef, 3> v;
  progname.split(v, "-");
  for (StringRef s : v)
    if (Flavor f = getFlavor(s))
      return f;
  return Invalid;
}

static Flavor parseFlavor(SmallVectorImpl<const char *> &argsV) {
  // Parse -flavor option.
  if (argsV.size() > 1 && argsV[1] == StringRef("-flavor")) {
    if (argsV.size() <= 2) {
      err("missing arg value for '-flavor'");
      return Invalid;
    }
    Flavor f = getFlavor(argsV[2]);
    if (f == Invalid) {
      err("Unknown flavor: " + StringRef(argsV[2]));
      return Invalid;
    }
    argsV.erase(argsV.begin() + 1, argsV.begin() + 3);
    return f;
  }

  // Deduct the flavor from argv[0].
  StringRef arg0 = path::filename(argsV[0]);
  arg0.consume_back_insensitive(".exe");
  Flavor f = parseProgname(arg0);
  if (f == Invalid)
    err("lld is a generic driver.\n"
        "Invoke ld.lld (Unix), ld64.lld (macOS) or lld-link (Windows) instead");
  return f;
}

int lld_main(int argc, char **argv, const llvm::ToolContext &) {
  sys::Process::UseANSIEscapeCodes(true);

  SmallVector<const char *, 256> argsV(argv, argv + argc);
  bool ok = false;
  // Each driver exits through exitLld() without running destructors.
  switch (parseFlavor(argsV)) {
  case Gnu:
    ok = elf::link(argsV, llvm::outs(), llvm::errs(), /*exitEarly=*/true,
                   /*disableOutput=*/false);
    break;
  case WinLink:
    ok = coff::link(argsV, llvm::outs(), llvm::errs(), /*exitEarly=*/true,
                    /*disableOutput=*/false);
    break;
  case Darwin:
    ok = macho::link(argsV, llvm::outs(), llvm::errs(), /*exitEarly=*/true,
                     /*disableOutput=*/false);
    break;
  case Invalid:
    break;
  }
  exitLld(!ok);
}
