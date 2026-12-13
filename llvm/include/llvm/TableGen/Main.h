//===- llvm/TableGen/Main.h - tblgen entry point ----------------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// This file declares the common entry point for tblgen tools.
//
//===----------------------------------------------------------------------===//

#ifndef LLVM_TABLEGEN_MAIN_H
#define LLVM_TABLEGEN_MAIN_H

#include "llvm/ADT/STLFunctionalExtras.h"
#include "llvm/ADT/StringRef.h"
#include "llvm/Support/Compiler.h"
#include <map>
#include <string>

namespace llvm {

class raw_ostream;
class RecordKeeper;

struct TableGenOutputFiles {
  std::string MainFile;

  // Translates additional output file names to their contents.
  std::map<StringRef, std::string> AdditionalFiles;
};

/// Returns true on error, false otherwise.
using TableGenMainFn =
    function_ref<bool(raw_ostream &OS, const RecordKeeper &Records)>;

/// Perform the action using Records, and store output in OutFiles.
/// Returns true on error, false otherwise.
using MultiFileTableGenMainFn = function_ref<bool(TableGenOutputFiles &OutFiles,
                                                  const RecordKeeper &Records)>;

/// Parses the command line, reads the input and runs the action: the backend
/// the action option names, else MainFn.
///
///   [-o <file>] [-d <depfile>] [-I<dir>|-I <dir>]... [-D<name>|-D <name>]...
///   [--write-if-changed] [--long-string-literals=<bool>]
///   [--no-warn-on-unused-template-args] [-E] [-<action>] [<backend option>]...
///   [<input>]
///
/// The backend options are -omit-comments, -intrinsic-prefix=<prefix>,
/// -asmwriternum=<n>, -instr-info-expand-mi-operand-info=<bool> and
/// -clang-component=<component>. Either spelling takes - or --.
LLVM_ABI int TableGenMain(int argc, char **argv, TableGenMainFn MainFn);

LLVM_ABI int TableGenMain(int argc, char **argv,
                          MultiFileTableGenMainFn MainFn = nullptr);

namespace TableGen {
/// The action option without its dashes (e.g. "gen-instr-info"), or "" if
/// none was given.
LLVM_ABI StringRef getAction();
} // namespace TableGen

/// Controls emitting large character arrays as strings or character arrays.
/// Typically set to false when building with MSVC.
extern LLVM_ABI bool EmitLongStrLiterals;

/// The backend options (see TableGenMain).
extern LLVM_ABI bool OmitComments;
extern LLVM_ABI std::string IntrinsicPrefix;
extern LLVM_ABI unsigned AsmWriterNum;
extern LLVM_ABI bool ExpandMIOperandInfo;
extern LLVM_ABI std::string ClangComponent;

} // end namespace llvm

#endif // LLVM_TABLEGEN_MAIN_H
