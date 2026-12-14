//===- FrontendOptions.h ----------------------------------------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef LLVM_CLANG_FRONTEND_FRONTENDOPTIONS_H
#define LLVM_CLANG_FRONTEND_FRONTENDOPTIONS_H

#include "clang/Basic/LangStandard.h"
#include "llvm/ADT/StringRef.h"
#include "llvm/Support/Compiler.h"
#include "llvm/Support/MemoryBuffer.h"
#include <cassert>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace llvm {

class MemoryBuffer;

} // namespace llvm

namespace clang {

namespace frontend {

enum ActionKind {
  /// Emit a .s file.
  EmitAssembly,

  /// Emit a .bc file.
  EmitBC,

  /// Emit a .ll file.
  EmitLLVM,

  /// Emit a .o file.
  EmitObj,

  /// Generate pre-compiled header.
  GeneratePCH,

  /// Parse and perform semantic analysis.
  ParseSyntaxOnly,

  /// -E mode.
  PrintPreprocessedInput,

  /// Just lex, no output.
  RunPreprocessorOnly
};

} // namespace frontend

/// The kind of a file that we've been handed as an input.
class InputKind {
public:
  /// The input file format.
  enum Format {
    Source,
    Precompiled
  };

private:
  Language Lang;
  LLVM_PREFERRED_TYPE(Format)
  unsigned Fmt : 3;
  LLVM_PREFERRED_TYPE(bool)
  unsigned Preprocessed : 1;
  LLVM_PREFERRED_TYPE(bool)
  unsigned IsHeader : 1;

public:
  constexpr InputKind(Language L = Language::Unknown, Format F = Source,
                      bool PP = false, bool HD = false)
      : Lang(L), Fmt(F), Preprocessed(PP), IsHeader(HD) {}

  Language getLanguage() const { return static_cast<Language>(Lang); }
  Format getFormat() const { return static_cast<Format>(Fmt); }
  bool isPreprocessed() const { return Preprocessed; }
  bool isHeader() const { return IsHeader; }

  /// Is the input kind fully-unknown?
  bool isUnknown() const { return Lang == Language::Unknown && Fmt == Source; }

  InputKind getPreprocessed() const {
    return InputKind(getLanguage(), getFormat(), true, isHeader());
  }

  InputKind getHeader() const {
    return InputKind(getLanguage(), getFormat(), isPreprocessed(), true);
  }

  InputKind withFormat(Format F) const {
    return InputKind(getLanguage(), F, isPreprocessed(), isHeader());
  }
};

/// An input file for the front end.
class FrontendInputFile {
  /// The file name, or "-" to read from standard input.
  std::string File;

  /// The input, if it comes from a buffer rather than a file (a buffer's data
  /// is never null). This object does not own the buffer, and the caller is
  /// responsible for ensuring that it outlives any users.
  llvm::MemoryBufferRef Buffer;

  /// The kind of input, e.g., C source, AST file, LLVM IR.
  InputKind Kind;

  /// Whether we're dealing with a 'system' input (vs. a 'user' input).
  bool IsSystem = false;

public:
  FrontendInputFile() = default;
  FrontendInputFile(StringRef File, InputKind Kind, bool IsSystem = false)
      : File(File.str()), Kind(Kind), IsSystem(IsSystem) {}
  FrontendInputFile(llvm::MemoryBufferRef Buffer, InputKind Kind,
                    bool IsSystem = false)
      : Buffer(Buffer), Kind(Kind), IsSystem(IsSystem) {}

  InputKind getKind() const { return Kind; }
  bool isSystem() const { return IsSystem; }

  bool isEmpty() const { return File.empty() && !isBuffer(); }
  bool isFile() const { return !isBuffer(); }
  bool isBuffer() const { return Buffer.getBufferStart() != nullptr; }
  bool isPreprocessed() const { return Kind.isPreprocessed(); }
  bool isHeader() const { return Kind.isHeader(); }

  StringRef getFile() const {
    assert(isFile());
    return File;
  }

  llvm::MemoryBufferRef getBuffer() const {
    assert(isBuffer());
    return Buffer;
  }
};

/// FrontendOptions - Options for controlling the behavior of the frontend.
class FrontendOptions {
public:
  /// Disable memory freeing on exit.
  LLVM_PREFERRED_TYPE(bool)
  unsigned DisableFree : 1;

  /// When generating PCH files, instruct the AST writer to create relocatable
  /// PCH files.
  LLVM_PREFERRED_TYPE(bool)
  unsigned RelocatablePCH : 1;

  /// Show the -help text.
  LLVM_PREFERRED_TYPE(bool)
  unsigned ShowHelp : 1;

  /// Show frontend performance metrics and statistics.
  LLVM_PREFERRED_TYPE(bool)
  unsigned ShowStats : 1;

  /// print the supported cpus for the current target
  LLVM_PREFERRED_TYPE(bool)
  unsigned PrintSupportedCPUs : 1;

  /// Print the supported extensions for the current target.
  LLVM_PREFERRED_TYPE(bool)
  unsigned PrintSupportedExtensions : 1;

  /// Print the extensions enabled for the current target.
  LLVM_PREFERRED_TYPE(bool)
  unsigned PrintEnabledExtensions : 1;

  /// Show the -version text.
  LLVM_PREFERRED_TYPE(bool)
  unsigned ShowVersion : 1;

  /// Skip over function bodies to speed up parsing in cases you do not need
  /// them (e.g. with code completion).
  LLVM_PREFERRED_TYPE(bool)
  unsigned SkipFunctionBodies : 1;

  /// Whether timestamps should be written to the produced PCH file.
  LLVM_PREFERRED_TYPE(bool)
  unsigned IncludeTimestamps : 1;

  /// Should a temporary file be used during compilation.
  LLVM_PREFERRED_TYPE(bool)
  unsigned UseTemporary : 1;

  /// Output (and read) PCM files regardless of compiler errors.
  LLVM_PREFERRED_TYPE(bool)
  unsigned AllowPCMWithCompilerErrors : 1;

  /// The input kind, either specified via -x argument or deduced from the input
  /// file name.
  InputKind DashX;

  /// The input files and their types.
  SmallVector<FrontendInputFile, 0> Inputs;

  /// The output file, if any.
  std::string OutputFile;

  /// In a compile worker (llvm/Support/Job.h), the invocation's options but
  /// the ones that name its files: jobs with the same key get the same
  /// predefined macros, which the worker builds once. Empty otherwise.
  std::string WorkerStateKey;

  /// The frontend action to perform.
  frontend::ActionKind ProgramAction = frontend::ParseSyntaxOnly;

  /// A list of arguments to forward to LLVM's option processing; this
  /// should only be used for debugging and experimental features. Views into
  /// the invocation's string arena, null-terminated.
  SmallVector<StringRef, 0> LLVMArgs;

public:
  FrontendOptions()
      : DisableFree(false), RelocatablePCH(false), ShowHelp(false),
        ShowStats(false), ShowVersion(false), SkipFunctionBodies(false),
        IncludeTimestamps(true), UseTemporary(true),
        AllowPCMWithCompilerErrors(false) {}

  /// getInputKindForExtension - Return the appropriate input kind for a file
  /// extension. For example, "c" would return Language::C.
  ///
  /// \return The input kind for the extension, or Language::Unknown if the
  /// extension is not recognized.
  static InputKind getInputKindForExtension(StringRef Extension);
};

} // namespace clang

#endif // LLVM_CLANG_FRONTEND_FRONTENDOPTIONS_H
