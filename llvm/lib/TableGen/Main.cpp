//===- Main.cpp - Top-Level TableGen implementation -----------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// TableGen is a tool which can be used to build up a description of something,
// then invoke one or more "tablegen backends" to emit information about the
// description in some predefined format. In practice, this is used by the LLVM
// code generators to automate generation of a code generator through a
// high-level description of the target.
//
//===----------------------------------------------------------------------===//

#include "llvm/TableGen/Main.h"
#include "TGLexer.h"
#include "TGParser.h"
#include "llvm/ADT/StringRef.h"
#include "llvm/ADT/Twine.h"
#include "llvm/Support/ErrorOr.h"
#include "llvm/Support/FileSystem.h"
#include "llvm/Support/MemoryBuffer.h"
#include "llvm/Support/Path.h"
#include "llvm/Support/SMLoc.h"
#include "llvm/Support/SourceMgr.h"
#include "llvm/Support/ToolOutputFile.h"
#include "llvm/Support/VirtualFileSystem.h"
#include "llvm/Support/raw_ostream.h"
#include "llvm/TableGen/Error.h"
#include "llvm/TableGen/Record.h"
#include "llvm/TableGen/TableGenBackend.h"
#include <memory>
#include <string>
#include <system_error>
#include <utility>
#include <vector>
using namespace llvm;

// The command line (see TableGenMain).
static std::string OutputFilename = "-";
static std::string DependFilename;
static std::string InputFilename = "-";
static std::vector<std::string> IncludeDirs;
static std::vector<std::string> MacroNames;
static bool WriteIfChanged = false;
static bool NoWarnOnUnusedTemplateArgs = false;
static bool Preprocess = false;
static StringRef Action;

// When emitting large string tables, prefer string literals over
// comma-separated char literals. This can be a readability and compile-time
// performance win, but upsets some compilers.
bool llvm::EmitLongStrLiterals = true;

bool llvm::OmitComments = false;
std::string llvm::IntrinsicPrefix;
unsigned llvm::AsmWriterNum = 0;
bool llvm::ExpandMIOperandInfo = true;
std::string llvm::ClangComponent;

StringRef TableGen::getAction() { return Action; }

static int reportError(const char *ProgName, Twine Msg) {
  errs() << ProgName << ": " << Msg;
  errs().flush();
  return 1;
}

static bool parseBool(StringRef Value, bool &Result) {
  if (Value == "true" || Value == "1")
    Result = true;
  else if (Value == "false" || Value == "0")
    Result = false;
  else
    return false;
  return true;
}

// Parses argv into the options above. Returns false after reporting an error.
static bool parseCommandLine(int argc, char **argv) {
  bool HasInput = false;
  for (int I = 1; I < argc; ++I) {
    StringRef Arg = argv[I];
    if (Arg == "-" || !Arg.starts_with("-")) {
      if (HasInput) {
        reportError(argv[0], "more than one input file: " + Arg + "\n");
        return false;
      }
      InputFilename = Arg.str();
      HasInput = true;
      continue;
    }
    // A value in the next argument, for -o, -d, -I and -D.
    auto Next = [&](StringRef Name, std::string &Value) {
      if (++I == argc) {
        reportError(argv[0], "missing value after -" + Name + "\n");
        return false;
      }
      Value = argv[I];
      return true;
    };
    if (Arg == "-I" || Arg == "-D") {
      std::vector<std::string> &List = Arg == "-I" ? IncludeDirs : MacroNames;
      if (!Next(Arg.drop_front(), List.emplace_back()))
        return false;
      continue;
    }
    if (Arg.starts_with("-I") || Arg.starts_with("-D")) {
      (Arg[1] == 'I' ? IncludeDirs : MacroNames).push_back(Arg.substr(2).str());
      continue;
    }
    StringRef Name = Arg.drop_front(Arg.starts_with("--") ? 2 : 1);
    auto [Key, Value] = Name.split('=');
    bool HasValue = Name.contains('=');
    bool Ok = true;
    if (Key == "o" || Key == "d") {
      std::string &Target = Key == "o" ? OutputFilename : DependFilename;
      if (HasValue)
        Target = Value.str();
      else if (!Next(Key, Target))
        return false;
    } else if (Key == "write-if-changed" && !HasValue) {
      WriteIfChanged = true;
    } else if (Key == "no-warn-on-unused-template-args" && !HasValue) {
      NoWarnOnUnusedTemplateArgs = true;
    } else if (Key == "E" && !HasValue) {
      Preprocess = true;
    } else if (Key == "long-string-literals") {
      Ok = !HasValue ? (EmitLongStrLiterals = true)
                     : parseBool(Value, EmitLongStrLiterals);
    } else if (Key == "omit-comments") {
      Ok = !HasValue ? (OmitComments = true) : parseBool(Value, OmitComments);
    } else if (Key == "instr-info-expand-mi-operand-info") {
      Ok = !HasValue ? (ExpandMIOperandInfo = true)
                     : parseBool(Value, ExpandMIOperandInfo);
    } else if (Key == "intrinsic-prefix" && HasValue) {
      IntrinsicPrefix = Value.str();
    } else if (Key == "clang-component" && HasValue) {
      ClangComponent = Value.str();
    } else if (Key == "asmwriternum" && HasValue) {
      Ok = !Value.getAsInteger(10, AsmWriterNum);
    } else if (!HasValue && Action.empty()) {
      Action = Key;
    } else {
      reportError(argv[0], "unknown argument '" + Arg + "'\n");
      return false;
    }
    if (!Ok) {
      reportError(argv[0], "invalid value in '" + Arg + "'\n");
      return false;
    }
  }
  return true;
}

namespace {
/// Encapsulate file, line and column numbers from SourceMgr.
struct SMCoords {
  unsigned Buf = 0;
  unsigned Line = 0;
  unsigned Col = 0;
  SMCoords() = default;
  SMCoords(const SourceMgr &Mgr, SMLoc Loc) {
    Buf = Mgr.FindBufferContainingLoc(Loc);
    // TODO: Find a faster way to do this. For example we don't need the column
    // number for every token, only the first token on each output line.
    std::tie(Line, Col) = Mgr.getLineAndColumn(Loc, Buf);
  }
};
} // end anonymous namespace

/// Create preprocessed output for `-E` option.
static int preprocessInput(TGLexer &Lex, raw_ostream &OS) {
  SMCoords Last;
  while (true) {
    Lex.Lex();
    if (Lex.getCode() == tgtok::Eof || Lex.getCode() == tgtok::Error)
      break;
    SMCoords This(SrcMgr, Lex.getLoc());
    if (This.Buf == Last.Buf && This.Line == Last.Line) {
      // Add a single space between tokens on the same line. This is overkill in
      // many cases but at least it will parse correctly.
      OS << ' ';
    } else {
      // Always start a new line when including a new file or popping back out
      // to the previous file. This is just a heuristic to make the output look
      // reasonably pretty.
      if (Last.Buf)
        OS << '\n';
      // Indent the first token on a line to its original indentation, to make
      // the output look pretty.
      OS.indent(This.Col - 1);
    }

    const char *Start = Lex.getLoc().getPointer();
    const char *End = Lex.getLocRange().End.getPointer();
    StringRef Text(Start, End - Start);
    OS << Text;

    Last = This;
    // A code block is the only kind of token that can span multiple lines.
    // Record the line it ends on, so that a following token on that line stays
    // on the same output line. Count '\n' characters to match how SourceMgr
    // counts lines.
    if (Lex.getCode() == tgtok::CodeFragment)
      Last.Line += Text.count('\n');
  }
  if (Last.Buf != 0)
    OS << '\n';
  return Lex.getCode() == tgtok::Error;
}

/// Create a dependency file for `-d` option.
///
/// This functionality is really only for the benefit of the build system.
/// It is similar to GCC's `-M*` family of options.
static int createDependencyFile(const TGLexer::DependenciesSetTy &Dependencies,
                                const char *argv0) {
  if (OutputFilename == "-")
    return reportError(argv0, "the option -d must be used together with -o\n");

  std::error_code EC;
  ToolOutputFile DepOut(DependFilename, EC, sys::fs::OF_Text);
  if (EC)
    return reportError(argv0, "error opening " + DependFilename + ":" +
                                  EC.message() + "\n");
  DepOut.os() << OutputFilename << ":";

  // Emit the primary input file as a dependency. This matches C compilers like
  // Clang and GCC. Without it, a .td file with no `include` directives would
  // produce a depfile listing zero dependencies. CMake's
  // `cmake_transform_depfile` then collapses that to a 0-byte file, which Ninja
  // treats as a missing depfile and re-runs the rule on every incremental
  // build.
  if (InputFilename != "-")
    DepOut.os() << ' ' << InputFilename;

  for (const auto &Dep : Dependencies) {
    DepOut.os() << ' ' << Dep;
  }
  DepOut.os() << "\n";
  DepOut.keep();
  return 0;
}

static int WriteOutput(const char *argv0, StringRef Filename,
                       StringRef Content) {
  if (WriteIfChanged) {
    // Only updates the real output file if there are any differences.
    // This prevents recompilation of all the files depending on it if there
    // aren't any.
    if (auto ExistingOrErr = MemoryBuffer::getFile(Filename, /*IsText=*/true))
      if (std::move(ExistingOrErr.get())->getBuffer() == Content)
        return 0;
  }
  std::error_code EC;
  // On z/OS, text files default to IBM-1047, but generated files are UTF-8.
  // OF_ForceUTF8 has no effect on other platforms.
  ToolOutputFile OutFile(Filename, EC,
                         sys::fs::OF_Text | sys::fs::OF_ForceUTF8);
  if (EC)
    return reportError(argv0, "error opening " + Filename + ": " +
                                  EC.message() + "\n");
  OutFile.os() << Content;
  if (ErrorsPrinted == 0)
    OutFile.keep();

  return 0;
}

int llvm::TableGenMain(int argc, char **argv, MultiFileTableGenMainFn MainFn) {
  const char *argv0 = argv[0];
  if (!parseCommandLine(argc, argv))
    return 1;

  ErrorOr<std::unique_ptr<MemoryBuffer>> FileOrErr =
      MemoryBuffer::getFileOrSTDIN(InputFilename, /*IsText=*/true);
  if (std::error_code EC = FileOrErr.getError())
    return reportError(argv0, "Could not open input file '" + InputFilename +
                                  "': " + EC.message() + "\n");

  // Tell SrcMgr about this buffer, which is what TGParser will pick up.
  SrcMgr.AddNewSourceBuffer(std::move(*FileOrErr), SMLoc());

  // Record the location of the include directory so that the lexer can find
  // it later.
  SrcMgr.setIncludeDirs(IncludeDirs);
  SrcMgr.setVirtualFileSystem(vfs::getRealFileSystem());

  if (Preprocess) {
    TGLexer Lex(SrcMgr, MacroNames);
    std::string OutString;
    raw_string_ostream Out(OutString);
    if (int Ret = preprocessInput(Lex, Out))
      return Ret;
    // Return early if the lexer printed errors but still reached EOF (e.g., a
    // NUL character in the source).
    if (ErrorsPrinted > 0)
      return reportError(argv0, Twine(ErrorsPrinted) + " errors.\n");
    if (!DependFilename.empty()) {
      if (int Ret = createDependencyFile(Lex.getDependencies(), argv0))
        return Ret;
    }
    return WriteOutput(argv0, OutputFilename, OutString);
  }

  RecordKeeper Records;
  Records.saveInputFilename(InputFilename);

  // Parse the input file.
  TGParser Parser(SrcMgr, MacroNames, Records, NoWarnOnUnusedTemplateArgs);

  if (Parser.ParseFile())
    return 1;

  // Return early if any other errors were generated during parsing
  // (e.g., assert failures).
  if (ErrorsPrinted > 0)
    return reportError(argv0, Twine(ErrorsPrinted) + " errors.\n");

  // Write output to memory.
  TableGenOutputFiles OutFiles;
  unsigned status = 0;
  // ApplyCallback will return true if it did not apply any callback. In that
  // case, attempt to apply the MainFn.
  StringRef FilenamePrefix(sys::path::stem(OutputFilename));
  if (TableGen::Emitter::ApplyCallback(Records, OutFiles, FilenamePrefix)) {
    if (!MainFn)
      return reportError(argv0, "unknown action -" + TableGen::getAction() +
                                    "\n");
    status = MainFn(OutFiles, Records);
  }
  if (status)
    return 1;

  // Always write the depfile, even if the main output hasn't changed.
  // If it's missing, Ninja considers the output dirty. If this was below
  // the early exit below and someone deleted the .inc.d file but not the .inc
  // file, tablegen would never write the depfile.
  if (!DependFilename.empty()) {
    if (int Ret = createDependencyFile(Parser.getDependencies(), argv0))
      return Ret;
  }

  if (int Ret = WriteOutput(argv0, OutputFilename, OutFiles.MainFile))
    return Ret;
  for (auto [Suffix, Content] : OutFiles.AdditionalFiles) {
    SmallString<128> Filename(OutputFilename);
    // TODO: Format using the split-file convention when writing to stdout?
    if (Filename != "-") {
      sys::path::replace_extension(Filename, "");
      Filename.append(Suffix);
    }
    if (int Ret = WriteOutput(argv0, Filename, Content))
      return Ret;
  }

  if (ErrorsPrinted > 0)
    return reportError(argv0, Twine(ErrorsPrinted) + " errors.\n");
  return 0;
}

int llvm::TableGenMain(int argc, char **argv, TableGenMainFn MainFn) {
  return TableGenMain(argc, argv, [&MainFn](TableGenOutputFiles &OutFiles,
                                            const RecordKeeper &Records) {
    std::string S;
    raw_string_ostream OS(S);
    int Res = MainFn(OS, Records);
    OutFiles = {std::move(S), {}};
    return Res;
  });
}
