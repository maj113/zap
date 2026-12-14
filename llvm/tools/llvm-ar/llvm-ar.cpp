//===-- llvm-ar.cpp - LLVM archive librarian utility ----------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// Builds up (relatively) standard unix archive files (.a) containing LLVM
// bitcode or other files.
//
//===----------------------------------------------------------------------===//

#include "llvm/ADT/StringSwitch.h"
#include "llvm/Object/Archive.h"
#include "llvm/Object/ArchiveWriter.h"
#include "llvm/Object/COFFImportFile.h"
#include "llvm/Object/COFFModuleDefinition.h"
#include "llvm/Object/WindowsMachineFlag.h"
#include "llvm/Support/CommandLine.h"
#include "llvm/Support/Driver.h"
#include "llvm/Support/Errc.h"
#include "llvm/Support/MemoryBuffer.h"
#include "llvm/Support/Path.h"
#include "llvm/Support/StringSaver.h"
#include "llvm/Support/TargetSelect.h"
#include "llvm/Support/WithColor.h"
#include "llvm/Support/raw_ostream.h"

#ifdef _WIN32
#include "llvm/Support/Windows/WindowsSupport.h"
#endif

using namespace llvm;
using namespace llvm::object;

// The name this program was invoked as.
static StringRef ToolName;

// The basename of this program.
static StringRef Stem;

static void printArHelp(StringRef ToolName) {
  const char ArOptions[] =
      R"(OPTIONS:
  --def=<file>          - write the COFF import library of a module-definition
                          file to <archive>
  --format              - archive format to create
    =default            -   default
    =gnu                -   gnu
    =coff               -   coff
  -h --help             - display this help and exit
  --machine             - the machine of a --def import library
    =x86-64             -   x86-64
    =arm64              -   AArch64
  --version             - print the version and exit
  @<file>               - read options from <file>

OPERATIONS:
  q - quick append [files] to the archive
  r - replace or insert [files] into the archive
  s - create an archive index

MODIFIERS:
  [c] - do not warn if archive had to be created
  [h] - display this help and exit
  [s] - create an archive index
  [V] - display the version and exit
)";

  outs() << "OVERVIEW: LLVM Archiver\n\n"
         << "USAGE: " + ToolName +
                " [options] [-]<operation>[modifiers] <archive> [files]\n"
         << "       " + ToolName +
                " --def=<file> --machine=<machine> <archive>\n\n";

  outs() << ArOptions;
}

static void printHelpMessage() { printArHelp(Stem); }

// Show the error plus the usage message, and exit.
[[noreturn]] static void badUsage(Twine Error) {
  WithColor::error(errs(), ToolName) << Error << "\n";
  printHelpMessage();
  exit(1);
}

// Show the error message and exit.
[[noreturn]] static void fail(Twine Error) {
  WithColor::error(errs(), ToolName) << Error << "\n";
  exit(1);
}

static void failIfError(std::error_code EC, Twine Context = "") {
  if (!EC)
    return;

  std::string ContextStr = Context.str();
  if (ContextStr.empty())
    fail(EC.message());
  fail(Context + ": " + EC.message());
}

static void failIfError(Error E, Twine Context = "") {
  if (!E)
    return;

  handleAllErrors(std::move(E), [&](const llvm::ErrorInfoBase &EIB) {
    std::string ContextStr = Context.str();
    if (ContextStr.empty())
      fail(EIB.message());
    fail(Context + ": " + EIB.message());
  });
}

static void warn(Twine Message) {
  WithColor::warning(errs(), ToolName) << Message << "\n";
}

LLVM_NO_DESTROY static SmallVector<const char *, 256> PositionalArgs;

namespace {
enum Format {
  Default,
  GNU,
  COFFArchive,
  Unknown
};
}

static Format FormatType = Default;

LLVM_NO_DESTROY static std::string Options;

// This enumeration delineates the kinds of operations on an archive
// that are permitted.
enum ArchiveOperation {
  QuickAppend,     ///< Quickly append to end of archive
  ReplaceOrInsert, ///< Replace or Insert members
  CreateSymTab     ///< Create a symbol table in an existing archive
};

static bool Create = false; ///< 'c' modifier

// The archive file name as given on the command line (an argument or a string
// saved from a response file, alive until exit).
static StringRef ArchiveName;

// This variable holds the list of member files to proecess, as given
// on the command line.
LLVM_NO_DESTROY static std::vector<StringRef> Members;

// Static buffer to hold StringRefs.
LLVM_NO_DESTROY static BumpPtrAllocator Alloc;

// Parse the command line options as presented and return the operation
// specified. Process all modifiers and check to make sure that constraints on
// modifier/operation pairs have not been violated.
static ArchiveOperation parseCommandLine() {
  // Keep track of number of operations. We can only specify one
  // per execution.
  unsigned NumOperations = 0;

  // Keep track of which operation was requested
  ArchiveOperation Operation;

  bool MaybeJustCreateSymTab = false;

  for (char Option : Options) {
    switch (Option) {
    case 'q':
      ++NumOperations;
      Operation = QuickAppend;
      break;
    case 'r':
      ++NumOperations;
      Operation = ReplaceOrInsert;
      break;
    case 'c':
      Create = true;
      break;
    case 's':
      MaybeJustCreateSymTab = true;
      break;
    case 'V':
      cl::PrintVersionMessage();
      exit(0);
    case 'h':
      printHelpMessage();
      exit(0);
    default:
      badUsage(std::string("unknown option ") + Option);
    }
  }

  // At this point, the next thing on the command line must be
  // the archive name.
  if (PositionalArgs.empty())
    badUsage("an archive name must be specified");
  ArchiveName = PositionalArgs[0];

  // Everything on the command line at this point is a member.
  Members.assign(PositionalArgs.begin() + 1, PositionalArgs.end());

  if (NumOperations == 0 && MaybeJustCreateSymTab) {
    NumOperations = 1;
    Operation = CreateSymTab;
    if (!Members.empty())
      badUsage("the 's' operation takes only an archive as argument");
  }

  // Perform various checks on the operation/modifier specification
  // to make sure we are dealing with a legal request.
  if (NumOperations == 0)
    badUsage("you must specify at least one of the operations");
  if (NumOperations > 1)
    badUsage("only one operation may be specified");
  return Operation;
}

// Whether two member names name the same file: their file names, compared
// case-insensitively on Windows as its file system does.
static bool comparePaths(StringRef Path1, StringRef Path2) {
#ifdef _WIN32
  SmallVector<wchar_t, 128> WPath1, WPath2;
  failIfError(
      sys::windows::UTF8ToUTF16(sys::path::filename(Path1), WPath1));
  failIfError(
      sys::windows::UTF8ToUTF16(sys::path::filename(Path2), WPath2));

  return CompareStringOrdinal(WPath1.data(), WPath1.size(), WPath2.data(),
                              WPath2.size(), true) == CSTR_EQUAL;
#else
  return sys::path::filename(Path1) == sys::path::filename(Path2);
#endif
}

static NewArchiveMember getArchiveMember(StringRef FileName) {
  Expected<NewArchiveMember> NMOrErr =
      NewArchiveMember::getFile(FileName, /*Deterministic=*/true);
  failIfError(NMOrErr.takeError(), FileName);
  NMOrErr->MemberName = sys::path::filename(NMOrErr->MemberName);
  return std::move(*NMOrErr);
}

// The old archive's members in order, each replaced by the command line's
// file of the same name for 'r', then the remaining files.
static SmallVector<NewArchiveMember, 0>
computeNewArchiveMembers(ArchiveOperation Operation,
                         object::Archive *OldArchive) {
  SmallVector<NewArchiveMember, 0> Ret;
  if (OldArchive) {
    Error Err = Error::success();
    for (auto &Child : OldArchive->children(Err)) {
      Expected<StringRef> NameOrErr = Child.getName();
      failIfError(NameOrErr.takeError());
      auto MemberI = Members.end();
      if (Operation == ReplaceOrInsert)
        MemberI = find_if(Members, [Name = *NameOrErr](StringRef Path) {
          return comparePaths(Name, Path);
        });
      if (MemberI != Members.end()) {
        Ret.push_back(getArchiveMember(*MemberI));
        Members.erase(MemberI);
        continue;
      }
      Expected<NewArchiveMember> NMOrErr =
          NewArchiveMember::getOldMember(Child, /*Deterministic=*/true);
      failIfError(NMOrErr.takeError());
      Ret.push_back(std::move(*NMOrErr));
    }
    failIfError(std::move(Err));
  }
  for (StringRef Member : Members)
    Ret.push_back(getArchiveMember(Member));
  return Ret;
}

static void performWriteOperation(ArchiveOperation Operation,
                                  object::Archive *OldArchive,
                                  std::unique_ptr<MemoryBuffer> OldArchiveBuf) {
  SmallVector<NewArchiveMember, 0> NewMembers =
      computeNewArchiveMembers(Operation, OldArchive);

  object::Archive::Kind Kind;
  switch (FormatType) {
  case Default:
    if (OldArchive) {
      Kind = OldArchive->kind();
      std::optional<object::Archive::Kind> AltKind;
      if (Kind == object::Archive::K_BSD)
        AltKind = object::Archive::K_DARWIN;
      else if (Kind == object::Archive::K_GNU && !OldArchive->hasSymbolTable())
        // If there is no symbol table, we can't tell GNU from COFF format
        // from the old archive type.
        AltKind = object::Archive::K_COFF;
      if (AltKind && !NewMembers.empty() &&
          NewMembers.front().detectKindFromObject() == AltKind)
        Kind = *AltKind;
    } else
      Kind = !NewMembers.empty() ? NewMembers.front().detectKindFromObject()
                                 : object::Archive::getDefaultKind();
    break;
  case GNU:
    Kind = object::Archive::K_GNU;
    break;
  case COFFArchive:
    Kind = object::Archive::K_COFF;
    break;
  case Unknown:
    llvm_unreachable("");
  }

  failIfError(writeArchive(ArchiveName, NewMembers,
                           SymtabWritingMode::NormalSymtab, Kind,
                           /*Deterministic=*/true, /*Thin=*/false,
                           std::move(OldArchiveBuf)),
              ArchiveName);
}

static int performOperation(ArchiveOperation Operation) {
  // Create or open the archive object.
  ErrorOr<std::unique_ptr<MemoryBuffer>> Buf = MemoryBuffer::getFile(
      ArchiveName, /*IsText=*/false, /*RequiresNullTerminator=*/false);
  std::error_code EC = Buf.getError();
  if (EC && EC != errc::no_such_file_or_directory)
    fail("unable to open '" + ArchiveName + "': " + EC.message());

  if (!EC) {
    Expected<std::unique_ptr<object::Archive>> ArchiveOrError =
        object::Archive::create(Buf.get()->getMemBufferRef());
    if (!ArchiveOrError)
      failIfError(ArchiveOrError.takeError(),
                  "unable to load '" + ArchiveName + "'");
    object::Archive &Archive = **ArchiveOrError;
    // 's' alone only adds a missing symbol table (what ranlib-minded build
    // systems ask of every archive).
    if (Operation != CreateSymTab || !Archive.hasSymbolTable())
      performWriteOperation(Operation, &Archive, std::move(Buf.get()));
    return 0;
  }

  if (Operation == CreateSymTab)
    failIfError(EC, Twine("unable to load '") + ArchiveName + "'");
  if (!Create)
    warn("creating " + ArchiveName);
  performWriteOperation(Operation, nullptr, nullptr);
  return 0;
}

static bool handleGenericOption(StringRef arg) {
  if (arg == "--help" || arg == "-h") {
    printHelpMessage();
    return true;
  }
  if (arg == "--version") {
    cl::PrintVersionMessage();
    return true;
  }
  return false;
}

static const char *matchFlagWithArg(StringRef Expected,
                                    ArrayRef<const char *>::iterator &ArgIt,
                                    ArrayRef<const char *> Args) {
  StringRef Arg = *ArgIt;

  Arg.consume_front("--");

  size_t len = Expected.size();
  if (Arg == Expected) {
    if (++ArgIt == Args.end())
      fail(std::string(Expected) + " requires an argument");

    return *ArgIt;
  }
  if (Arg.starts_with(Expected) && Arg.size() > len && Arg[len] == '=')
    return Arg.data() + len + 1;

  return nullptr;
}

// Writes the COFF import library of the module-definition file DefPath to
// OutputPath, as lib.exe /def did.
static int writeDefImportLibrary(StringRef DefPath, StringRef MachineName,
                                 StringRef OutputPath) {
  // lib.exe's names of the two machines.
  COFF::MachineTypes Machine = getMachineType(
      MachineName == "x86-64" ? "x64" : MachineName == "arm64" ? "arm64" : "");
  if (!Machine)
    fail("--def needs --machine=x86-64 or --machine=arm64");
  ErrorOr<std::unique_ptr<MemoryBuffer>> MB =
      MemoryBuffer::getFile(DefPath, /*IsText=*/true);
  failIfError(MB.getError(), DefPath);
  if (!(*MB)->getBufferSize())
    fail(DefPath + ": definition file empty");
  Expected<COFFModuleDefinition> Def =
      parseCOFFModuleDefinition(**MB, Machine, /*MingwDef=*/false);
  if (!Def)
    failIfError(Def.takeError(), DefPath);
  failIfError(writeImportLibrary(Def->OutputFile, OutputPath, Def->Exports,
                                 Machine, /*MinGW=*/false),
              OutputPath);
  return 0;
}

static int ar_main(int argc, char **argv) {
  SmallVector<const char *, 0> Argv(argv + 1, argv + argc);
  StringSaver Saver(Alloc);
  const char *DefFile = nullptr;
  StringRef MachineName;

  // Response files are quoted as the host's command lines are.
#ifdef _WIN32
  cl::ExpandResponseFiles(Saver, cl::TokenizeWindowsCommandLine, Argv);
#else
  cl::ExpandResponseFiles(Saver, cl::TokenizeGNUCommandLine, Argv);
#endif

  for (ArrayRef<const char *>::iterator ArgIt = Argv.begin();
       ArgIt != Argv.end(); ++ArgIt) {
    const char *Match = nullptr;

    if (handleGenericOption(*ArgIt))
      return 0;
    if (strcmp(*ArgIt, "--") == 0) {
      ++ArgIt;
      for (; ArgIt != Argv.end(); ++ArgIt)
        PositionalArgs.push_back(*ArgIt);
      break;
    }

    if (*ArgIt[0] != '-') {
      if (Options.empty())
        Options += *ArgIt;
      else
        PositionalArgs.push_back(*ArgIt);
      continue;
    }

    Match = matchFlagWithArg("format", ArgIt, Argv);
    if (Match) {
      FormatType = StringSwitch<Format>(Match)
                       .Case("default", Default)
                       .Case("gnu", GNU)
                       .Case("coff", COFFArchive)
                       .Default(Unknown);
      if (FormatType == Unknown)
        fail(std::string("Invalid format ") + Match);
      continue;
    }

    if ((Match = matchFlagWithArg("def", ArgIt, Argv))) {
      DefFile = Match;
      continue;
    }

    if ((Match = matchFlagWithArg("machine", ArgIt, Argv))) {
      MachineName = Match;
      continue;
    }

    Options += *ArgIt + 1;
  }

  // With --def, the one word that is not an option is the import library.
  if (DefFile) {
    if (Options.empty() || !PositionalArgs.empty())
      badUsage("--def takes one archive name");
    return writeDefImportLibrary(DefFile, MachineName, Options);
  }

  return performOperation(parseCommandLine());
}

int llvm_ar_main(int argc, char **argv, const llvm::ToolContext &) {
  ToolName = argv[0];

  llvm::InitializeAllTargetInfos();
  llvm::InitializeAllTargetMCs();
  llvm::InitializeAllAsmParsers();

  Stem = sys::path::stem(ToolName);
  return ar_main(argc, argv);
}
