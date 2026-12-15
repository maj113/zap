//===- Windows/Entry.inc - How a Zap process starts and ends ----*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// The rest of the C runtime's startup on Windows, Zap's own, for the shipped
// programs (clang, lld, llvm-ar, llvm-profdata), which link no C runtime: the
// entry point (initializers, the UTF-8 argv, main), exit and atexit, abort,
// errno and the exception handler of __try/__except, each as the Universal C
// runtime and the Visual C++ runtime do it.
//
//===----------------------------------------------------------------------===//

#include "llvm/Support/ErrorHandling.h"
#include "llvm/Support/Windows/WindowsSupport.h"
#include <cstdint>
#include <cstdlib>

int main(int, char **);

extern "C" {

// The initializers the compiler and libraries place in .CRT$XIA-XIZ (C, an
// int result, nonzero failing the start) and .CRT$XCA-XCZ (C++ dynamic
// initialization), and the terminators in .CRT$XPA-XPZ and .CRT$XTA-XTZ.
// The linker sorts the sections by name and may pad between contributions
// with zeros.
#pragma section(".CRT$XIA", long, read)
#pragma section(".CRT$XIZ", long, read)
#pragma section(".CRT$XCA", long, read)
#pragma section(".CRT$XCZ", long, read)
#pragma section(".CRT$XPA", long, read)
#pragma section(".CRT$XPZ", long, read)
#pragma section(".CRT$XTA", long, read)
#pragma section(".CRT$XTZ", long, read)

using CInitializer = int(__cdecl *)();
using Initializer = void(__cdecl *)();

__declspec(allocate(".CRT$XIA")) static CInitializer CInitializersBegin =
    nullptr;
__declspec(allocate(".CRT$XIZ")) static CInitializer CInitializersEnd = nullptr;
__declspec(allocate(".CRT$XCA")) static Initializer InitializersBegin = nullptr;
__declspec(allocate(".CRT$XCZ")) static Initializer InitializersEnd = nullptr;
__declspec(allocate(".CRT$XPA")) static Initializer PreTerminatorsBegin =
    nullptr;
__declspec(allocate(".CRT$XPZ")) static Initializer PreTerminatorsEnd = nullptr;
__declspec(allocate(".CRT$XTA")) static Initializer TerminatorsBegin = nullptr;
__declspec(allocate(".CRT$XTZ")) static Initializer TerminatorsEnd = nullptr;

static void runAll(const Initializer *Begin, const Initializer *End) {
  for (const Initializer *I = Begin + 1; I < End; ++I)
    if (*I)
      (*I)();
}

// The functions atexit registers, run in reverse by exit. The table grows on
// the heap; a function may register more while the table runs.
static SRWLOCK ExitLock = SRWLOCK_INIT;
static Initializer *ExitFunctions = nullptr;
static size_t ExitFunctionCount = 0;
static size_t ExitFunctionCapacity = 0;
static DWORD ExitingThread = 0;

int __cdecl atexit(Initializer Function) {
  ::AcquireSRWLockExclusive(&ExitLock);
  if (ExitFunctionCount == ExitFunctionCapacity) {
    size_t Capacity = ExitFunctionCapacity ? 2 * ExitFunctionCapacity : 32;
    auto *Grown = static_cast<Initializer *>(
        std::realloc(ExitFunctions, Capacity * sizeof(Initializer)));
    if (!Grown) {
      ::ReleaseSRWLockExclusive(&ExitLock);
      return -1;
    }
    ExitFunctions = Grown;
    ExitFunctionCapacity = Capacity;
  }
  ExitFunctions[ExitFunctionCount++] = Function;
  ::ReleaseSRWLockExclusive(&ExitLock);
  return 0;
}

/// exit as the UCRT's: once, this thread's thread_local destructors, the
/// atexit functions and the terminators, then the end of the process. Other
/// threads calling exit meanwhile wait for it; an exit from an atexit
/// function ends the process at once.
void __cdecl exit(int Code) {
  DWORD Self = ::GetCurrentThreadId();
  ::AcquireSRWLockExclusive(&ExitLock);
  if (ExitingThread) {
    ::ReleaseSRWLockExclusive(&ExitLock);
    if (ExitingThread != Self)
      for (;;)
        ::Sleep(INFINITE);
    ::ExitProcess(UINT(Code));
  }
  ExitingThread = Self;
  ::ReleaseSRWLockExclusive(&ExitLock);
  llvm::sys::windows::runThreadDestructors();
  for (;;) {
    ::AcquireSRWLockExclusive(&ExitLock);
    if (!ExitFunctionCount) {
      ::ReleaseSRWLockExclusive(&ExitLock);
      break;
    }
    Initializer Function = ExitFunctions[--ExitFunctionCount];
    ::ReleaseSRWLockExclusive(&ExitLock);
    Function();
  }
  runAll(&PreTerminatorsBegin, &PreTerminatorsEnd);
  runAll(&TerminatorsBegin, &TerminatorsEnd);
  ::ExitProcess(UINT(Code));
}

/// abort as the UCRT's: the handler of the abort signal, if one is set (then
/// the exit code 3), else a fail-fast exception.
void __cdecl abort() {
  if (auto Handler = llvm::sys::windows::setAbortHandler(nullptr)) {
    Handler();
    ::ExitProcess(3);
  }
  __fastfail(FAST_FAIL_FATAL_APP_EXIT);
}

/// The C runtime's errno, one per thread.
int *__cdecl _errno() {
  static thread_local int Errno;
  return &Errno;
}

/// The exception handler of the functions with __try: the Visual C++
/// runtime's __C_specific_handler, walking the scope table the compiler
/// writes (Wine's and ReactOS's reading of it). Zap has no __finally, so the
/// unwind pass calls termination handlers only for completeness.
EXCEPTION_DISPOSITION __cdecl __C_specific_handler(
    EXCEPTION_RECORD *Record, void *Frame, CONTEXT *Context,
    DISPATCHER_CONTEXT *Dispatch) {
  uintptr_t Base = Dispatch->ImageBase;
  uintptr_t Pc = Dispatch->ControlPc;
  const auto *Table = static_cast<const SCOPE_TABLE_AMD64 *>(
      Dispatch->HandlerData);
  auto InScope = [&](const auto &Scope, uintptr_t Address) {
    return Address >= Base + Scope.BeginAddress &&
           Address < Base + Scope.EndAddress;
  };
  if (Record->ExceptionFlags & (EXCEPTION_UNWINDING | EXCEPTION_EXIT_UNWIND)) {
    for (DWORD I = Dispatch->ScopeIndex; I < Table->Count; ++I) {
      const auto &Scope = Table->ScopeRecord[I];
      if (!InScope(Scope, Pc) || Scope.JumpTarget)
        continue;
      if ((Record->ExceptionFlags & EXCEPTION_TARGET_UNWIND) &&
          InScope(Scope, Dispatch->TargetIp))
        break;
      Dispatch->ScopeIndex = I + 1;
      reinterpret_cast<void(__cdecl *)(BOOLEAN, void *)>(
          Base + Scope.HandlerAddress)(TRUE, Frame);
    }
    return ExceptionContinueSearch;
  }
  EXCEPTION_POINTERS Pointers = {Record, Context};
  for (DWORD I = Dispatch->ScopeIndex; I < Table->Count; ++I) {
    const auto &Scope = Table->ScopeRecord[I];
    if (!InScope(Scope, Pc) || !Scope.JumpTarget)
      continue;
    if (Scope.HandlerAddress != EXCEPTION_EXECUTE_HANDLER) {
      LONG Filter = reinterpret_cast<LONG(__cdecl *)(EXCEPTION_POINTERS *,
                                                     void *)>(
          Base + Scope.HandlerAddress)(&Pointers, Frame);
      if (Filter < 0)
        return ExceptionContinueExecution;
      if (Filter == 0)
        continue;
    }
    // The __except block receives the exception code.
    ::RtlUnwindEx(Frame, reinterpret_cast<void *>(Base + Scope.JumpTarget),
                  Record,
                  reinterpret_cast<void *>(uintptr_t(Record->ExceptionCode)),
                  Dispatch->ContextRecord, Dispatch->HistoryTable);
  }
  return ExceptionContinueSearch;
}

/// The narrow argv of a command line, as the UCRT splits it: the program
/// name up to a space or tab outside quotes (quotes dropped), then arguments
/// split at spaces and tabs outside quotes, where 2n backslashes before a
/// quote are n and the quote toggles quoting (or, doubled in quotes, is a
/// quote), 2n+1 are n and a quote, and others are themselves. The line is
/// UTF-8, whose multibyte sequences hold none of these bytes, so the split is
/// the one of the UTF-16 line (wmain's argv). Writes Argv (Count entries and a
/// null) and Text when given, and counts.
static void splitCommandLine(const char *Line, char **Argv, char *Text,
                             size_t &Count, size_t &Characters) {
  Characters = 0;
  Count = 1;
  const char *P = Line;
  if (Argv)
    *Argv++ = Text;
  bool Quoted = false;
  char C;
  do {
    if (*P == '"') {
      Quoted = !Quoted;
      C = *P++;
      continue;
    }
    ++Characters;
    if (Text)
      *Text++ = *P;
    C = *P++;
  } while (C != '\0' && (Quoted || (C != ' ' && C != '\t')));
  if (C == '\0')
    --P;
  else if (Text)
    *(Text - 1) = '\0';

  Quoted = false;
  for (;;) {
    if (*P)
      while (*P == ' ' || *P == '\t')
        ++P;
    if (*P == '\0')
      break;
    if (Argv)
      *Argv++ = Text;
    ++Count;
    for (;;) {
      bool Copy = true;
      unsigned Slashes = 0;
      while (*P == '\\') {
        ++P;
        ++Slashes;
      }
      if (*P == '"') {
        if (Slashes % 2 == 0) {
          if (Quoted && P[1] == '"') {
            ++P; // A doubled quote in quotes.
          } else {
            Copy = false;
            Quoted = !Quoted;
          }
        }
        Slashes /= 2;
      }
      for (; Slashes; --Slashes) {
        if (Text)
          *Text++ = '\\';
        ++Characters;
      }
      if (*P == '\0' || (!Quoted && (*P == ' ' || *P == '\t')))
        break;
      if (Copy) {
        if (Text)
          *Text++ = *P;
        ++Characters;
      }
      ++P;
    }
    if (Text)
      *Text++ = '\0';
    ++Characters;
  }
  if (Argv)
    *Argv = nullptr;
  ++Count;
}

/// The entry point of a console program: the initializers, then main with
/// the argv of the command line in the process parameters, in UTF-8 (as
/// LLVM's file and stream functions take text), then exit.
void mainCRTStartup() {
  for (const CInitializer *I = &CInitializersBegin + 1; I < &CInitializersEnd;
       ++I)
    if (*I && (*I)() != 0)
      ::ExitProcess(255);
  runAll(&InitializersBegin, &InitializersEnd);

  // An unpaired surrogate becomes U+FFFD, as in InitLLVM's UTF-8 argv.
  const UNICODE_STRING &Wide = llvm::sys::windows::commandLine();
  int WideLength = int(Wide.Length / sizeof(wchar_t));
  int Bytes = ::WideCharToMultiByte(CP_UTF8, 0, Wide.Buffer, WideLength,
                                    nullptr, 0, nullptr, nullptr);
  auto *Line = static_cast<char *>(std::malloc(size_t(Bytes) + 1));
  if (!Line)
    llvm::report_bad_alloc_error("Allocation failed");
  ::WideCharToMultiByte(CP_UTF8, 0, Wide.Buffer, WideLength, Line, Bytes,
                        nullptr, nullptr);
  Line[Bytes] = '\0';
  size_t Count, Characters;
  splitCommandLine(Line, nullptr, nullptr, Count, Characters);
  auto **Argv = static_cast<char **>(
      std::malloc(Count * sizeof(char *) + Characters));
  if (!Argv)
    llvm::report_bad_alloc_error("Allocation failed");
  splitCommandLine(Line, Argv, reinterpret_cast<char *>(Argv + Count), Count,
                   Characters);
  std::free(Line);
  exit(main(int(Count - 1), Argv));
}

} // extern "C"
