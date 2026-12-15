//===-- driver.cpp - Clang GCC-Compatible Driver --------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// This is the entry point to the clang driver; it is a thin wrapper
// for functionality in the Driver clang library.
//
//===----------------------------------------------------------------------===//

#include "clang/Driver/Driver.h"
#include "clang/Basic/DiagnosticOptions.h"
#include "clang/Basic/HeaderInclude.h"
#include "clang/Basic/Stack.h"
#include "clang/Config/config.h"
#include "clang/Driver/Compilation.h"
#include "clang/Driver/DriverDiagnostic.h"
#include "clang/Driver/ToolChain.h"
#include "clang/Frontend/CompilerInvocation.h"
#include "clang/Frontend/TextDiagnosticPrinter.h"
#include "clang/Options/Options.h"
#include "llvm/ADT/ArrayRef.h"
#include "llvm/ADT/SmallString.h"
#include "llvm/ADT/SmallVector.h"
#include "llvm/ADT/StringSet.h"
#include "llvm/Config/llvm-config.h" // for LLVM_ON_UNIX
#include "llvm/Option/ArgList.h"
#include "llvm/Option/OptTable.h"
#include "llvm/Option/Option.h"
#include "llvm/Support/BackendOptions.h"
#include "llvm/Support/CommandLine.h"
#include "llvm/Support/CrashRecoveryContext.h"
#include "llvm/Support/Driver.h"
#include "llvm/Support/ErrorHandling.h"
#include "llvm/Support/FileSystem.h"
#include "llvm/Support/IOSandbox.h"
#include "llvm/Support/Job.h"
#include "llvm/Support/Path.h"
#include "llvm/Support/PrettyStackTrace.h"
#include "llvm/Support/Process.h"
#include "llvm/Support/Program.h"
#include "llvm/Support/Signals.h"
#include "llvm/Support/TargetSelect.h"
#include "llvm/Support/raw_ostream.h"
#include "llvm/TargetParser/Host.h"
#include <memory>
#include <optional>
#include <set>
#include <system_error>
#if LLVM_ON_UNIX
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>
extern char **environ;
#endif
#ifdef _WIN32
#include <intrin.h>
#endif

using namespace clang;
using namespace clang::driver;
using namespace llvm::opt;

std::string GetExecutablePath(const char *Argv0, bool CanonicalPrefixes) {
  if (!CanonicalPrefixes) {
    SmallString<128> ExecutablePath(Argv0);
    // Do a PATH lookup if Argv0 isn't a valid path.
    if (!llvm::sys::fs::exists(ExecutablePath))
      if (llvm::ErrorOr<std::string> P =
              llvm::sys::findProgramByName(ExecutablePath))
        ExecutablePath = *P;
    return std::string(ExecutablePath);
  }

  // The image doesn't move while the process runs: a compile worker's jobs
  // (whose argv[0] is the worker's) ask the system once.
  static std::string Path;
  if (Path.empty()) {
    // This just needs to be some symbol in the binary; C++ doesn't
    // allow taking the address of ::main however.
    void *P = (void *)(intptr_t)GetExecutablePath;
    Path = llvm::sys::fs::getMainExecutable(Argv0, P);
  }
  return Path;
}

static const char *GetStableCStr(llvm::StringSet<> &SavedStrings, StringRef S) {
  return SavedStrings.insert(S).first->getKeyData();
}

extern int cc1_main(ArrayRef<const char *> Argv, const char *Argv0,
                    void *MainAddr);
extern int cc1as_main(ArrayRef<const char *> Argv, const char *Argv0,
                      void *MainAddr);

static void insertTargetAndModeArgs(const ParsedClangName &NameParts,
                                    SmallVectorImpl<const char *> &ArgVector,
                                    llvm::StringSet<> &SavedStrings) {
  // Put target and mode arguments at the start of argument list so that
  // arguments specified in command line could override them. Avoid putting
  // them at index 0, as an option like '-cc1' must remain the first.
  int InsertionPoint = 0;
  if (ArgVector.size() > 0)
    ++InsertionPoint;

  if (NameParts.DriverMode) {
    // Add the mode flag to the arguments.
    ArgVector.insert(ArgVector.begin() + InsertionPoint,
                     GetStableCStr(SavedStrings, NameParts.DriverMode));
  }

  if (NameParts.TargetIsValid) {
    const char *arr[] = {"-target", GetStableCStr(SavedStrings,
                                                  NameParts.TargetPrefix)};
    ArgVector.insert(ArgVector.begin() + InsertionPoint,
                     std::begin(arr), std::end(arr));
  }
}

template <class T>
static T checkEnvVar(const char *EnvOptSet, const char *EnvOptFile,
                     Driver &TheDriver, StringRef &OptFile) {
  std::optional<std::string> Str = llvm::sys::Process::GetEnv(EnvOptSet);
  if (!Str)
    return T{};

  T OptVal = Str->c_str();
  if (std::optional<std::string> Var = llvm::sys::Process::GetEnv(EnvOptFile))
    OptFile = TheDriver.saveString(*Var);
  return OptVal;
}

static bool SetBackdoorDriverOutputsFromEnvVars(Driver &TheDriver) {
  TheDriver.CCPrintOptions =
      checkEnvVar<bool>("CC_PRINT_OPTIONS", "CC_PRINT_OPTIONS_FILE", TheDriver,
                        TheDriver.CCPrintOptionsFilename);
  if (checkEnvVar<bool>("CC_PRINT_HEADERS", "CC_PRINT_HEADERS_FILE", TheDriver,
                        TheDriver.CCPrintHeadersFilename)) {
    TheDriver.CCPrintHeadersFormat = HIFMT_Textual;
    TheDriver.CCPrintHeadersFiltering = HIFIL_None;
  } else {
    std::string EnvVar = checkEnvVar<std::string>(
        "CC_PRINT_HEADERS_FORMAT", "CC_PRINT_HEADERS_FILE", TheDriver,
        TheDriver.CCPrintHeadersFilename);
    if (!EnvVar.empty()) {
      TheDriver.CCPrintHeadersFormat =
          stringToHeaderIncludeFormatKind(EnvVar.c_str());
      if (!TheDriver.CCPrintHeadersFormat) {
        TheDriver.Diag(clang::diag::err_drv_print_header_env_var)
            << 0 << EnvVar;
        return false;
      }

      std::optional<std::string> FilteringStr =
          llvm::sys::Process::GetEnv("CC_PRINT_HEADERS_FILTERING");
      if (!FilteringStr) {
        TheDriver.Diag(clang::diag::err_drv_print_header_env_var_invalid_format)
            << EnvVar;
        return false;
      }
      HeaderIncludeFilteringKind Filtering;
      if (!stringToHeaderIncludeFiltering(FilteringStr->c_str(), Filtering)) {
        TheDriver.Diag(clang::diag::err_drv_print_header_env_var)
            << 1 << *FilteringStr;
        return false;
      }

      if ((TheDriver.CCPrintHeadersFormat == HIFMT_Textual &&
           Filtering != HIFIL_None) ||
          (TheDriver.CCPrintHeadersFormat == HIFMT_JSON &&
           Filtering == HIFIL_None)) {
        TheDriver.Diag(clang::diag::err_drv_print_header_env_var_combination)
            << EnvVar << *FilteringStr;
        return false;
      }
      TheDriver.CCPrintHeadersFiltering = Filtering;
    }
  }

  TheDriver.CCPrintProcessStats =
      checkEnvVar<bool>("CC_PRINT_PROC_STAT", "CC_PRINT_PROC_STAT_FILE",
                        TheDriver, TheDriver.CCPrintStatReportFilename);

  return true;
}

static void FixupDiagPrefixExeName(TextDiagnosticPrinter *DiagClient,
                                   const std::string &Path) {
  DiagClient->setPrefix(std::string(llvm::sys::path::stem(Path)));
}

static int ExecuteCC1Tool(SmallVectorImpl<const char *> &ArgV) {
  // If we call the cc1 tool from the clangDriver library (through
  // Driver::CC1Main), an earlier cc1 in this process may have set the backend
  // options, which are global.
  llvm::resetBackendOptions();

  llvm::BumpPtrAllocator A;
  llvm::cl::ExpansionContext ECtx(A, llvm::cl::TokenizeGNUCommandLine);
  if (llvm::Error Err = ECtx.expandResponseFiles(ArgV)) {
    llvm::errs() << toString(std::move(Err)) << '\n';
    return 1;
  }
  StringRef Tool = ArgV[1];
  void *GetExecutablePathVP = (void *)(intptr_t)GetExecutablePath;
  if (Tool == "-cc1")
    return cc1_main(ArrayRef(ArgV).slice(1), ArgV[0], GetExecutablePathVP);
  if (Tool == "-cc1as")
    return cc1as_main(ArrayRef(ArgV).slice(2), ArgV[0], GetExecutablePathVP);
  // Reject unknown tools.
  llvm::errs() << "error: unknown integrated tool '" << Tool << "'. "
               << "Valid tools include '-cc1' and '-cc1as'.\n";
  return 1;
}

// A compile worker, `clang -zap-worker CHANNEL`, started by the build tool's
// pool (utils/zap/build/build.cpp), runs the compile jobs the tool hands it,
// one at a time, each in its own sys::JobContext (llvm/Support/Job.h), until
// the tool ends it or goes away. A job runs as the command would in a process
// of its own: its words as argv (argv[0] is this image, as the tool started
// it, so the driver finds the same paths), its directory as that process would
// see it, the tool's environment with the job's changes applied, and its
// output as stdout and stderr. A job whose cc1 crashed, or that ended with a
// status other than 0 or 1, ends the worker after its reply: its state can't
// be trusted; the pool starts another. A fatal error ends the worker without
// a reply; the tool takes the process's exit status as the job's.
//
// Windows: CHANNEL is three inherited handles, SECTION:REQUEST:DONE in
// hexadecimal: the shared section that holds a job (ZapWorkerSlot, then its
// text) and its reply, the event that says a job is there and the event that
// says a reply is (and once, at the start, that the worker is ready); Output
// is the job's output handle, already duplicated into this process.
// Unix: CHANNEL is an inherited stream socket's descriptor: a job is a
// ZapWorkerSlot and its text, with the output's descriptor attached
// (SCM_RIGHTS) to its first byte; a reply is a ZapWorkerSlot, and one is sent
// at the start (Ready, Replied 0). The tool closing its end ends the worker.
namespace {
struct ZapWorkerSlot {
  uint32_t Version;    // 1
  uint32_t Bytes;      // the request text's size
  uint32_t NumEnv;     // NAME=value changes (NAME= drops NAME)
  uint32_t NumArgs;    // argv words
  uint64_t Output;     // Windows: the job's output handle in this process
  int32_t Status;      // reply: the exit status
  uint32_t Sequence;   // the job's number, from 1
  uint64_t Cycles;     // reply: the job thread's cycles (Unix: nanoseconds)
  uint64_t PeakCommit; // reply: peak commit (Unix: peak resident), in bytes
  uint32_t Replied;    // reply: the number of the job the reply is for
  uint32_t Ready;      // 1 once the worker has started
  uint64_t Retained;   // reply: commit (Unix: resident) after the job, bytes
};
static_assert(sizeof(ZapWorkerSlot) == 64, "the tool's layout");
constexpr size_t ZapWorkerTextBytes = (size_t(1) << 20) - 64;
} // namespace

int clang_main(int Argc, char **Argv, const llvm::ToolContext &ToolContext);

// Whether a job's cc1 crashed: its crash was recovered (CrashRecoveryContext),
// and the driver may still have returned 1.
static bool ZapWorkerJobCrashed;

// Whether the NAME=value entry names the variable that Change (NAME=...)
// changes; Windows compares the names without case.
static bool changesVariable(StringRef Entry, StringRef Change) {
  StringRef Name = Entry.split('=').first, Changed = Change.split('=').first;
#ifdef _WIN32
  return Name.equals_insensitive(Changed);
#else
  return Name == Changed;
#endif
}

static StringRef processDirectory(StringRef Dir, llvm::BumpPtrAllocator &A);

// Runs the job of Slot, whose words are in Text, on the descriptors OutFD and
// ErrFD (closed after); Base is the tool's environment. Fills the reply but
// for PeakCommit and Retained.
static void runZapJob(ZapWorkerSlot &Slot, char *Text,
                      ArrayRef<const char *> Base, int OutFD, int ErrFD,
                      llvm::BumpPtrAllocator &A,
                      uint64_t (*ThreadCycles)()) {
  // The words stay where they are until the reply.
  auto Next = [&Text] {
    char *W = Text;
    Text += strlen(Text) + 1;
    return W;
  };
  StringRef Cwd = Next();
  StringRef *Changes = A.Allocate<StringRef>(Slot.NumEnv);
  for (uint32_t I = 0; I < Slot.NumEnv; ++I)
    Changes[I] = Next();
  char **Argv = A.Allocate<char *>(Slot.NumArgs + 1);
  for (uint32_t I = 0; I < Slot.NumArgs; ++I)
    Argv[I] = Next();
  Argv[Slot.NumArgs] = nullptr;
  ArrayRef<StringRef> JobChanges(Changes, Slot.NumEnv);

  // The tool's environment without the variables the job changes, then the
  // job's values: the block a process of its own gets.
  const char **Env = A.Allocate<const char *>(Base.size() + Slot.NumEnv + 1);
  size_t NumEnv = 0;
  for (const char *Var : Base)
    if (llvm::none_of(JobChanges, [&](StringRef C) {
          return changesVariable(Var, C);
        }))
      Env[NumEnv++] = Var;
  for (StringRef C : JobChanges)
    if (!C.ends_with("="))
      Env[NumEnv++] = C.data();
  Env[NumEnv] = nullptr;

  llvm::sys::JobContext Job;
  Job.Env = Env;
  Job.Cwd = processDirectory(Cwd, A);
  Job.FreeMemory = true;
  Job.OutFD = OutFD;
  Job.ErrFD = ErrFD;
  {
    llvm::raw_fd_ostream Out(OutFD, /*shouldClose=*/true);
    llvm::raw_fd_ostream Err(ErrFD, /*shouldClose=*/true, /*unbuffered=*/true);
    Job.Out = &Out;
    Job.Err = &Err;
    llvm::ToolContext Tool = {Argv[0], nullptr, false};
    uint64_t Before = ThreadCycles();
    llvm::sys::beginJob(Job);
    Slot.Status = clang_main(int(Slot.NumArgs), Argv, Tool);
    llvm::sys::endJob();
    Slot.Cycles = ThreadCycles() - Before;
  }
  if (ZapWorkerJobCrashed && Slot.Status == 0)
    Slot.Status = 1;
  Slot.Replied = Slot.Sequence;
}

// Whether the worker ends after a job with this status.
static bool zapWorkerEnds(int Status) {
  return ZapWorkerJobCrashed || (Status != 0 && Status != 1);
}

#ifdef _WIN32
// ntdll's calls; the process's environment comes from its parameters.
extern "C" {
__declspec(dllimport) long __stdcall NtMapViewOfSection(void *, void *, void **,
                                                        uintptr_t, size_t,
                                                        int64_t *, size_t *,
                                                        unsigned long,
                                                        unsigned long,
                                                        unsigned long);
__declspec(dllimport) long __stdcall NtWaitForSingleObject(void *,
                                                           unsigned char,
                                                           int64_t *);
__declspec(dllimport) long __stdcall NtSetEvent(void *, long *);
__declspec(dllimport) long __stdcall NtDuplicateObject(void *, void *, void *,
                                                       void **, unsigned long,
                                                       unsigned long,
                                                       unsigned long);
__declspec(dllimport) long __stdcall NtQueryInformationThread(
    void *, unsigned, void *, unsigned long, unsigned long *);
__declspec(dllimport) long __stdcall NtQueryInformationProcess(
    void *, unsigned, void *, unsigned long, unsigned long *);
__declspec(dllimport) long __stdcall RtlUnicodeToUTF8N(char *, unsigned long,
                                                       unsigned long *,
                                                       const wchar_t *,
                                                       unsigned long);
__declspec(dllimport) long __stdcall RtlUTF8ToUnicodeN(wchar_t *, unsigned long,
                                                       unsigned long *,
                                                       const char *,
                                                       unsigned long);
__declspec(dllimport) unsigned long __stdcall RtlGetFullPathName_U(
    const wchar_t *, unsigned long, wchar_t *, wchar_t **);
}

static uint64_t threadCycles() {
  uint64_t Cycles[2] = {}; // THREAD_CYCLE_TIME_INFORMATION
  NtQueryInformationThread(reinterpret_cast<void *>(intptr_t(-2)),
                           23 /* ThreadCycleTime */, Cycles, sizeof(Cycles),
                           nullptr);
  return Cycles[0];
}

// The directory as a process started in it sees it (CreateProcess's
// directory, then GetCurrentDirectory): the full path, with backslashes,
// without a final one but a root's. The debug info records it.
static StringRef processDirectory(StringRef Dir, llvm::BumpPtrAllocator &A) {
  unsigned long Bytes = 0, Max = 32768;
  wchar_t *Wide = A.Allocate<wchar_t>(Max), *Full = A.Allocate<wchar_t>(Max);
  if (RtlUTF8ToUnicodeN(Wide, 2 * (Max - 1), &Bytes, Dir.data(),
                        unsigned(Dir.size())) < 0)
    return Dir;
  Wide[Bytes / 2] = 0;
  size_t N = RtlGetFullPathName_U(Wide, 2 * Max, Full, nullptr) / 2;
  if (!N || N >= Max)
    return Dir;
  if (N > 3 && Full[N - 1] == L'\\')
    --N;
  char *Text = A.Allocate<char>(3 * N);
  RtlUnicodeToUTF8N(Text, unsigned(3 * N), &Bytes, Full, unsigned(2 * N));
  return StringRef(Text, Bytes);
}

static int runZapWorker(StringRef Channel) {
  void *const Self = reinterpret_cast<void *>(intptr_t(-1));
  constexpr unsigned long SameAccess = 2;  // DUPLICATE_SAME_ACCESS
  uint64_t Values[3] = {};
  StringRef Rest = Channel;
  for (uint64_t &Value : Values) {
    auto [Part, After] = Rest.split(':');
    Part.getAsInteger(16, Value);
    Rest = After;
  }
  void *View = nullptr;
  size_t ViewSize = 0;
  if (!Values[0] || !Values[1] || !Values[2] ||
      NtMapViewOfSection(reinterpret_cast<void *>(uintptr_t(Values[0])), Self,
                         &View, 0, 0, nullptr, &ViewSize, 2 /* ViewUnmap */,
                         0, 4 /* PAGE_READWRITE */) < 0 ||
      ViewSize < sizeof(ZapWorkerSlot) + ZapWorkerTextBytes) {
    llvm::errs() << "clang: -zap-worker " << Channel << ": no pool\n";
    return 2;
  }
  auto *Slot = static_cast<ZapWorkerSlot *>(View);
  char *Text = static_cast<char *>(View) + sizeof(ZapWorkerSlot);
  void *Request = reinterpret_cast<void *>(uintptr_t(Values[1]));
  void *Done = reinterpret_cast<void *>(uintptr_t(Values[2]));

  // The tool's environment, which a job changes: the process parameters'
  // block (PEB+0x20, then +0x80), in UTF-8.
  llvm::BumpPtrAllocator Process, PerJob;
  const auto *Parameters =
      *reinterpret_cast<const char *const *>(__readgsqword(0x60) + 0x20);
  const wchar_t *Block =
      *reinterpret_cast<const wchar_t *const *>(Parameters + 0x80);
  size_t NumVars = 0;
  for (const wchar_t *E = Block; *E; E += wcslen(E) + 1)
    ++NumVars;
  const char **Environment = Process.Allocate<const char *>(NumVars);
  NumVars = 0;
  for (const wchar_t *E = Block; *E; E += wcslen(E) + 1) {
    unsigned long Wide = unsigned(2 * wcslen(E)), Bytes = 0;
    RtlUnicodeToUTF8N(nullptr, 0, &Bytes, E, Wide);
    char *Var = Process.Allocate<char>(Bytes + 1);
    RtlUnicodeToUTF8N(Var, Bytes, &Bytes, E, Wide);
    Var[Bytes] = 0;
    Environment[NumVars++] = Var;
  }

  Slot->Ready = 1;
  NtSetEvent(Done, nullptr);
  for (;;) {
    if (NtWaitForSingleObject(Request, 0, nullptr) != 0)
      return 2;
    if (Slot->Version != 1 || Slot->Bytes > ZapWorkerTextBytes)
      return 2;
    // stdout and stderr: the job's output handle, and a second handle to it
    // (the same file and file pointer, as a process's stdout and stderr),
    // in text mode as a process's descriptors 1 and 2.
    void *OutHandle = reinterpret_cast<void *>(uintptr_t(Slot->Output));
    void *ErrHandle = nullptr;
    NtDuplicateObject(Self, OutHandle, Self, &ErrHandle, 0, 0, SameAccess);
    if (!OutHandle || !ErrHandle)
      return 2;
    int OutFD = llvm::sys::fs::convertNativeFileToFD(
        OutHandle, llvm::sys::fs::OF_TextWithCRLF);
    int ErrFD = llvm::sys::fs::convertNativeFileToFD(
        ErrHandle, llvm::sys::fs::OF_TextWithCRLF);
    runZapJob(*Slot, Text, ArrayRef(Environment, NumVars), OutFD, ErrFD,
              PerJob, threadCycles);
    PerJob.Reset();
    uint64_t Counters[11] = {}; // VM_COUNTERS: PagefileUsage, then the peak
    NtQueryInformationProcess(Self, 3 /* ProcessVmCounters */, Counters,
                              sizeof(Counters), nullptr);
    Slot->Retained = Counters[9];
    Slot->PeakCommit = Counters[10];
    int Status = Slot->Status;
    NtSetEvent(Done, nullptr);
    if (zapWorkerEnds(Status))
      return Status ? Status : 1;
  }
}
#else
static uint64_t threadCycles() {
  struct timespec T = {};
  clock_gettime(CLOCK_THREAD_CPUTIME_ID, &T);
  return uint64_t(T.tv_sec) * 1000000000 + uint64_t(T.tv_nsec);
}

// The directory as a process started in it sees it (chdir, then getcwd): the
// real path. The debug info records it. Dir is NUL-ended (the job's text).
static StringRef processDirectory(StringRef Dir, llvm::BumpPtrAllocator &A) {
  char *Real = A.Allocate<char>(PATH_MAX);
  return realpath(Dir.data(), Real) ? StringRef(Real) : Dir;
}

// The resident size (/proc/self/statm's second field, in pages), or 0.
static uint64_t residentBytes() {
  char Text[64] = {};
  int FD = open("/proc/self/statm", O_RDONLY | O_CLOEXEC);
  if (FD < 0)
    return 0;
  ssize_t Got = read(FD, Text, sizeof(Text) - 1);
  close(FD);
  uint64_t Pages = 0;
  if (Got <= 0 ||
      StringRef(Text, size_t(Got)).split(' ').second.split(' ').first
          .getAsInteger(10, Pages))
    return 0;
  return Pages * uint64_t(llvm::sys::Process::getPageSizeEstimate());
}

// Reads or writes all of Bytes; false at the end of the stream or an error.
static bool transferAll(int FD, char *Data, size_t Bytes, bool Write) {
  while (Bytes) {
    ssize_t Done = Write ? send(FD, Data, Bytes, MSG_NOSIGNAL)
                         : read(FD, Data, Bytes);
    if (Done < 0 && errno == EINTR)
      continue;
    if (Done <= 0)
      return false;
    Data += Done;
    Bytes -= size_t(Done);
  }
  return true;
}

static int runZapWorker(StringRef Channel) {
  int Socket = -1;
  if (Channel.getAsInteger(10, Socket) || Socket < 0) {
    llvm::errs() << "clang: -zap-worker " << Channel << ": no pool\n";
    return 2;
  }
  fcntl(Socket, F_SETFD, FD_CLOEXEC);
  size_t NumVars = 0;
  while (environ[NumVars])
    ++NumVars;
  llvm::BumpPtrAllocator Process, PerJob;
  const char **Environment = Process.Allocate<const char *>(NumVars);
  for (size_t I = 0; I < NumVars; ++I) {
    size_t Bytes = strlen(environ[I]) + 1;
    char *Var = Process.Allocate<char>(Bytes);
    memcpy(Var, environ[I], Bytes);
    Environment[I] = Var;
  }
  char *Text = Process.Allocate<char>(ZapWorkerTextBytes);

  ZapWorkerSlot Slot = {};
  Slot.Ready = 1;
  if (!transferAll(Socket, reinterpret_cast<char *>(&Slot), sizeof(Slot),
                   true))
    return 2;
  for (;;) {
    // The header, with the output's descriptor on its first byte.
    alignas(struct cmsghdr) char Control[CMSG_SPACE(sizeof(int))];
    struct iovec Part = {&Slot, sizeof(Slot)};
    struct msghdr Message = {};
    Message.msg_iov = &Part;
    Message.msg_iovlen = 1;
    Message.msg_control = Control;
    Message.msg_controllen = sizeof(Control);
    ssize_t Got;
    do
      Got = recvmsg(Socket, &Message, MSG_CMSG_CLOEXEC);
    while (Got < 0 && errno == EINTR);
    if (Got <= 0)
      return 0; // the tool went away
    struct cmsghdr *Attached = CMSG_FIRSTHDR(&Message);
    int OutFD = -1;
    if (Attached && Attached->cmsg_level == SOL_SOCKET &&
        Attached->cmsg_type == SCM_RIGHTS)
      memcpy(&OutFD, CMSG_DATA(Attached), sizeof(int));
    if (OutFD < 0 ||
        !transferAll(Socket, reinterpret_cast<char *>(&Slot) + Got,
                     sizeof(Slot) - size_t(Got), false) ||
        Slot.Version != 1 || Slot.Bytes > ZapWorkerTextBytes ||
        !transferAll(Socket, Text, Slot.Bytes, false))
      return 2;
    int ErrFD = fcntl(OutFD, F_DUPFD_CLOEXEC, 3);
    if (ErrFD < 0)
      return 2;
    runZapJob(Slot, Text, ArrayRef(Environment, NumVars), OutFD, ErrFD, PerJob,
              threadCycles);
    PerJob.Reset();
    struct rusage Usage = {};
    getrusage(RUSAGE_SELF, &Usage);
    Slot.PeakCommit = uint64_t(Usage.ru_maxrss) * 1024;
    Slot.Retained = residentBytes();
    int Status = Slot.Status;
    if (!transferAll(Socket, reinterpret_cast<char *>(&Slot), sizeof(Slot),
                     true))
      return 2;
    if (zapWorkerEnds(Status))
      return Status ? Status : 1;
  }
}
#endif

int clang_main(int Argc, char **Argv, const llvm::ToolContext &ToolContext) {
  if (Argc == 3 && StringRef(Argv[1]) == "-zap-worker")
    return runZapWorker(Argv[2]);
  noteBottomOfStack();
  llvm::setBugReportMsg("PLEASE submit a bug report to " BUG_REPORT_URL
                        " and include the crash backtrace and"
                        " dumped files.\n");
  SmallVector<const char *, 256> Args(Argv, Argv + Argc);

  if (llvm::sys::Process::FixupStandardFileDescriptors())
    return 1;

  llvm::InitializeAllTargets();

  llvm::BumpPtrAllocator A;

  const char *ProgName =
      ToolContext.NeedsPrependArg ? ToolContext.PrependArg : ToolContext.Path;

  if (llvm::Error Err = expandResponseFiles(Args, A)) {
    llvm::errs() << toString(std::move(Err)) << '\n';
    return 1;
  }

  // Handle -cc1 integrated tools.
  if (Args.size() >= 2 && StringRef(Args[1]).starts_with("-cc1")) {
    // Note that this only enables the sandbox for direct -cc1 invocations and
    // out-of-process -cc1 invocations launched by the driver. For in-process
    // -cc1 invocations launched by the driver, the sandbox is enabled in
    // CC1Command::Execute() for better crash recovery.
    auto EnableSandbox = llvm::sys::sandbox::scopedEnable();
    return ExecuteCC1Tool(Args);
  }

  // Handle options that need handling before the real command line parsing in
  // Driver::BuildCompilation()
  bool CanonicalPrefixes = true;
  for (int i = 1, size = Args.size(); i < size; ++i) {
    // Skip end-of-line response file markers
    if (Args[i] == nullptr)
      continue;
    if (StringRef(Args[i]) == "-canonical-prefixes")
      CanonicalPrefixes = true;
    else if (StringRef(Args[i]) == "-no-canonical-prefixes")
      CanonicalPrefixes = false;
  }

  llvm::StringSet<> SavedStrings;
  // Handle CCC_OVERRIDE_OPTIONS, used for editing a command line behind the
  // scenes.
  if (std::optional<std::string> OverrideStr =
          llvm::sys::Process::GetEnv("CCC_OVERRIDE_OPTIONS")) {
    // FIXME: Driver shouldn't take extra initial argument.
    driver::applyOverrideOptions(Args, OverrideStr->c_str(), SavedStrings,
                                 "CCC_OVERRIDE_OPTIONS", &llvm::errs());
  }

  std::string Path = GetExecutablePath(ToolContext.Path, CanonicalPrefixes);

  // Whether the cc1 tool should be called inside the current process, or if we
  // should spawn a new clang subprocess (old behavior).
  // Not having an additional process saves some execution time of Windows,
  // and makes debugging and profiling easier.
  bool UseNewCC1Process = CLANG_SPAWN_CC1;
  for (const char *Arg : Args)
    UseNewCC1Process = llvm::StringSwitch<bool>(Arg)
                           .Case("-fno-integrated-cc1", true)
                           .Case("-fintegrated-cc1", false)
                           .Default(UseNewCC1Process);

  llvm::Arena DiagStrings(size_t(1) << 24);
  DiagnosticOptions DiagOpts;
  PopulateDiagOpts(DiagOpts, DiagStrings, Args);
  // Driver's diagnostics don't use suppression mappings, so don't bother
  // parsing them. CC1 still receives full args, so this doesn't impact other
  // actions.
  DiagOpts.DiagnosticSuppressionMappingsFile.clear();

  TextDiagnosticPrinter *DiagClient =
      new TextDiagnosticPrinter(llvm::errs(), DiagOpts);
  FixupDiagPrefixExeName(DiagClient, ProgName);

  DiagnosticsEngine Diags(DiagnosticIDs::create(), DiagOpts, DiagClient);

  ProcessWarningOptions(Diags, DiagOpts, /*ReportDiags=*/false);

  Driver TheDriver(Path, llvm::sys::getDefaultTargetTriple(), Diags,
                   /*Title=*/"clang LLVM compiler");
  auto TargetAndMode = ToolChain::getTargetAndModeFromProgramName(ProgName);
  TheDriver.setTargetAndMode(TargetAndMode);
  // If -canonical-prefixes is set, GetExecutablePath may have resolved Path
  // to the llvm driver binary, not clang. In this case, we need to use
  // PrependArg which should be clang-*. A hard link named after clang (the
  // Windows multicall install) resolves to itself and needs none: `clang.exe
  // clang -cc1` would pass "clang" as an input. Outside the multicall driver,
  // PrependArg is null and setPrependArg is a no-op.
  if (ToolContext.NeedsPrependArg ||
      (CanonicalPrefixes && !ToolContext.getCallableTool(Path)))
    TheDriver.setPrependArg(ToolContext.PrependArg);

  insertTargetAndModeArgs(TargetAndMode, Args, SavedStrings);

  if (!SetBackdoorDriverOutputsFromEnvVars(TheDriver))
    return 1;

  auto ExecuteCC1WithContext = [](SmallVectorImpl<const char *> &ArgV) {
    return ExecuteCC1Tool(ArgV);
  };
  if (!UseNewCC1Process) {
    TheDriver.CC1Main = ExecuteCC1WithContext;
    // Ensure the CC1Command actually catches cc1 crashes
    llvm::CrashRecoveryContext::Enable(
        /*NeedsPOSIXUtilitySignalHandling=*/true);
  }

  std::unique_ptr<Compilation> C(TheDriver.BuildCompilation(Args));

  Driver::ReproLevel ReproLevel = Driver::ReproLevel::OnCrash;
  if (Arg *A = C->getArgs().getLastArg(options::OPT_gen_reproducer_eq)) {
    auto Level =
        llvm::StringSwitch<std::optional<Driver::ReproLevel>>(A->getValue())
            .Case("off", Driver::ReproLevel::Off)
            .Case("crash", Driver::ReproLevel::OnCrash)
            .Case("error", Driver::ReproLevel::OnError)
            .Case("always", Driver::ReproLevel::Always)
            .Default(std::nullopt);
    if (!Level) {
      llvm::errs() << "Unknown value for " << A->getSpelling() << ": '"
                   << A->getValue() << "'\n";
      return 1;
    }
    ReproLevel = *Level;
  }
  bool ForceCrash =
      llvm::sys::Process::GetEnv("FORCE_CLANG_DIAGNOSTICS_CRASH").has_value();
  if (ForceCrash)
    ReproLevel = Driver::ReproLevel::Always;

  int Res = 1;
  bool IsCrash = false;
  Driver::CommandStatus CommandStatus = Driver::CommandStatus::Ok;
  // Pretend the first command failed if ReproStatus is Always.
  const Command *FailingCommand = nullptr;
  int CommandRes = 0;
  if (!C->getJobs().empty())
    FailingCommand = &*C->getJobs().begin();
  if (C && !C->containsError()) {
    SmallVector<std::pair<int, const Command *>, 4> FailingCommands;
    Res = TheDriver.ExecuteCompilation(*C, FailingCommands);

    for (const auto &P : FailingCommands) {
      CommandRes = P.first;
      FailingCommand = P.second;
      if (!Res)
        Res = CommandRes;

      // If result status is < 0, then the driver command signalled an error.
      // If result status is 70, then the driver command reported a fatal error.
      // On Windows, abort will return an exit code of 3.  In these cases,
      // generate additional diagnostic information if possible.
      IsCrash = CommandRes < 0 || CommandRes == 70;
#ifdef _WIN32
      IsCrash |= CommandRes == 3;
#endif
#if LLVM_ON_UNIX
      // When running in integrated-cc1 mode, the CrashRecoveryContext returns
      // the same codes as if the program crashed. See section "Exit Status for
      // Commands":
      // https://pubs.opengroup.org/onlinepubs/9699919799/xrat/V4_xcu_chap02.html
      IsCrash |= CommandRes > 128;
#endif
      CommandStatus =
          IsCrash ? Driver::CommandStatus::Crash : Driver::CommandStatus::Error;
      ZapWorkerJobCrashed |= IsCrash;
      if (IsCrash)
        break;
    }
  }

  // Print the bug report message that would be printed if we did actually
  // crash, but only if we're crashing due to FORCE_CLANG_DIAGNOSTICS_CRASH.
  if (ForceCrash)
    llvm::dbgs() << llvm::getBugReportMsg();
  if (FailingCommand != nullptr &&
    TheDriver.maybeGenerateCompilationDiagnostics(CommandStatus, ReproLevel,
                                                  *C, *FailingCommand))
    Res = 1;

#ifdef _WIN32
  // Exit status should not be negative on Win32, unless abnormal termination.
  // Once abnormal termination was caught, negative status should not be
  // propagated.
  if (Res < 0)
    Res = 1;
#endif

#if LLVM_ON_UNIX
  // On Unix, signals are represented by return codes of 128 plus the signal
  // number. If the return code indicates it was from a signal handler, raise
  // the signal so that the exit code includes the signal number, as required
  // by POSIX. Return code 255 is excluded because some tools, such as
  // llvm-ifs, exit with code 255 (-1) on failure.
  if (CommandRes > 128 && CommandRes != 255) {
    llvm::sys::unregisterHandlers();
    // DiagnosticConsumer must be always destroyed.
    Diags.getClient()->~DiagnosticConsumer();
    raise(CommandRes - 128);
  }
  // When cc1 runs out-of-process (CLANG_SPAWN_CC1), ExecuteAndWait returns -2
  // if the child was killed by a signal. The signal number is not preserved,
  // so resignal with SIGABRT to ensure the driver exits via signal.
  if (CommandRes == -2) {
    llvm::sys::unregisterHandlers();
    // DiagnosticConsumer must be always destroyed.
    Diags.getClient()->~DiagnosticConsumer();
    raise(SIGABRT);
  }
#endif

  // If we have multiple failing commands, we return the result of the first
  // failing command.
  return Res;
}
