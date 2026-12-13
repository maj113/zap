//===- Win32/Signals.cpp - Win32 Signals Implementation ---------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// This file provides the Win32 specific implementation of the Signals class.
// A crash prints the exception code and a stack of raw addresses, each with its
// module and offset: no dbghelp (symbols, minidumps), which would load
// dbghelp.dll and dbgcore.dll into every process at start.
//
//===----------------------------------------------------------------------===//
#include "llvm/Config/llvm-config.h"
#include "llvm/Support/ConvertUTF.h"
#include "llvm/Support/ExitCodes.h"
#include "llvm/Support/FileSystem.h"
#include "llvm/Support/Path.h"
#include "llvm/Support/Process.h"
#include <signal.h>
#include <stdio.h>

#include "llvm/Support/Format.h"
#include "llvm/Support/IOSandbox.h"
#include "llvm/Support/raw_ostream.h"

// The Windows.h header must be after LLVM and standard headers.
#include "llvm/Support/Windows/WindowsSupport.h"

#ifdef _MSC_VER
#include <crtdbg.h>
#endif

using namespace llvm;

// Forward declare.
static LONG WINAPI LLVMUnhandledExceptionFilter(LPEXCEPTION_POINTERS ep);
static BOOL WINAPI LLVMConsoleCtrlHandler(DWORD dwCtrlType);

// The function to call if ctrl-c is pressed.
static void (*InterruptFunction)() = 0;

static std::vector<std::string> *FilesToRemove = NULL;
static bool RegisteredUnhandledExceptionFilter = false;
static bool CleanupExecuted = false;
static PTOP_LEVEL_EXCEPTION_FILTER OldFilter = NULL;

/// The function to call on "SIGPIPE" (one-time use only).
static std::atomic<void (*)()> OneShotPipeSignalFunction(nullptr);

// Windows creates a new thread to execute the console handler when an event
// (such as CTRL/C) occurs.  This causes concurrency issues with the above
// globals which this critical section addresses.
static CRITICAL_SECTION CriticalSection;
static bool CriticalSectionInitialized = false;

namespace llvm {

//===----------------------------------------------------------------------===//
//=== WARNING: Implementation here must contain only Win32 specific code
//===          and must not be UNIX code
//===----------------------------------------------------------------------===//

#ifdef _MSC_VER
/// Emulates hitting "retry" from an "abort, retry, ignore" CRT debug report
/// dialog. "retry" raises an exception which ultimately triggers our stack
/// dumper.
[[maybe_unused]] static int AvoidMessageBoxHook(int ReportType, char *Message,
                                                int *Return) {
  // Set *Return to the retry code for the return value of _CrtDbgReport:
  // http://msdn.microsoft.com/en-us/library/8hyw4sy7(v=vs.71).aspx
  // This may also trigger just-in-time debugging via DebugBreak().
  if (Return)
    *Return = 1;
  // Don't call _CrtDbgReport.
  return TRUE;
}

#endif

extern "C" void HandleAbort(int Sig) {
  if (Sig == SIGABRT) {
    LLVM_BUILTIN_TRAP;
  }
}

static void InitializeThreading() {
  if (CriticalSectionInitialized)
    return;

  // Now's the time to create the critical section. This is the first time
  // through here, and there's only one thread.
  InitializeCriticalSection(&CriticalSection);
  CriticalSectionInitialized = true;
}

static void RegisterHandler() {
  if (RegisteredUnhandledExceptionFilter) {
    EnterCriticalSection(&CriticalSection);
    return;
  }

  InitializeThreading();

  // Enter it immediately.  Now if someone hits CTRL/C, the console handler
  // can't proceed until the globals are updated.
  EnterCriticalSection(&CriticalSection);

  RegisteredUnhandledExceptionFilter = true;
  OldFilter = SetUnhandledExceptionFilter(LLVMUnhandledExceptionFilter);
  SetConsoleCtrlHandler(LLVMConsoleCtrlHandler, TRUE);

  // IMPORTANT NOTE: Caller must call LeaveCriticalSection(&CriticalSection) or
  // else multi-threading problems will ensue.
}

// The public API
bool sys::RemoveFileOnSignal(StringRef Filename, std::string *ErrMsg) {
  RegisterHandler();

  if (CleanupExecuted) {
    if (ErrMsg)
      *ErrMsg = "Process terminating -- cannot register for removal";
    return true;
  }

  if (FilesToRemove == NULL) {
    FilesToRemove = new std::vector<std::string>;
    std::atexit([]() {
      delete FilesToRemove;
      FilesToRemove = NULL;
    });
  }

  FilesToRemove->push_back(std::string(Filename));

  LeaveCriticalSection(&CriticalSection);
  return false;
}

// The public API
void sys::DontRemoveFileOnSignal(StringRef Filename) {
  if (FilesToRemove == NULL)
    return;

  RegisterHandler();

  std::vector<std::string>::reverse_iterator I =
      find(reverse(*FilesToRemove), Filename);
  if (I != FilesToRemove->rend())
    FilesToRemove->erase(I.base() - 1);

  LeaveCriticalSection(&CriticalSection);
}

void sys::DisableSystemDialogsOnCrash() {
  // Crash to stack trace handler on abort.
  signal(SIGABRT, HandleAbort);

#ifdef _MSC_VER
  // We're already handling writing a "something went wrong" message.
  _set_abort_behavior(0, _WRITE_ABORT_MSG);
  // Disable Dr. Watson.
  _set_abort_behavior(0, _CALL_REPORTFAULT);
  _CrtSetReportHook(AvoidMessageBoxHook);
#endif

  // Disable standard error dialog box.
  SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX |
               SEM_NOOPENFILEERRORBOX);
  _set_error_mode(_OUT_TO_STDERR);
}

/// When an error signal (such as SIGABRT or SIGSEGV) is delivered to the
/// process, print a stack trace and then exit.
void sys::PrintStackTraceOnErrorSignal(StringRef Argv0,
                                       bool DisableCrashReporting) {
  if (DisableCrashReporting || Process::GetEnv("LLVM_DISABLE_CRASH_REPORT"))
    Process::PreventCoreFiles();

  DisableSystemDialogsOnCrash();
  RegisterHandler();
  LeaveCriticalSection(&CriticalSection);
}
} // namespace llvm

/// The module holding Address, or null.
static HMODULE moduleOf(DWORD64 Address) {
  HMODULE Module;
  return ::GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                                  GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                              reinterpret_cast<LPCWSTR>(Address), &Module)
             ? Module
             : nullptr;
}

/// Whether Address, a value on the stack, looks like a return address: inside
/// a module, right after a call instruction.
static bool isReturnAddress(DWORD64 Address) {
  HMODULE Module = moduleOf(Address);
  if (!Module || Address - DWORD64(Module) < 8)
    return false;
  const uint8_t *A = reinterpret_cast<const uint8_t *>(Address);
#if defined(_M_X64)
  // call rel32; call [rip+disp32]; call reg (with or without REX.B);
  // call [reg+disp8]; call [reg+disp32].
  return A[-5] == 0xE8 || (A[-6] == 0xFF && A[-5] == 0x15) ||
         (A[-2] == 0xFF && (A[-1] & 0xF8) == 0xD0) ||
         (A[-3] == 0xFF && (A[-2] & 0xF8) == 0x50) ||
         (A[-6] == 0xFF && (A[-5] & 0xF8) == 0x90);
#else
  // BL imm26; BLR Xn.
  uint32_t Instruction;
  memcpy(&Instruction, A - 4, 4);
  return (Instruction & 0xFC000000) == 0x94000000 ||
         (Instruction & 0xFFFFFC1F) == 0xD63F0000;
#endif
}

/// Prints the frames of C (the caller's when null), innermost first, as
/// "#N address module+offset". A function with unwind data unwinds through it.
/// Zap is built without unwind tables, so through the others the walk takes
/// the next stack slot that holds a return address (isReturnAddress): such a
/// frame may be a stale value left on the stack and is marked "?". The walk
/// ends at an address outside every module or at the end of the stack.
static void LocalPrintStackTrace(raw_ostream &OS, PCONTEXT C) {
  CONTEXT Context;
  if (C)
    Context = *C;
  else
    ::RtlCaptureContext(&Context);
  NT_TIB *Tib = reinterpret_cast<NT_TIB *>(NtCurrentTeb());
  DWORD64 StackLow = DWORD64(Tib->StackLimit);
  DWORD64 StackHigh = DWORD64(Tib->StackBase);
#if defined(_M_X64)
  DWORD64 &PC = Context.Rip, &SP = Context.Rsp;
#elif defined(_M_ARM64)
  DWORD64 &PC = Context.Pc, &SP = Context.Sp;
#else
#error Zap's Windows hosts are x86-64 and AArch64.
#endif

  bool Scanned = false;
  for (unsigned Frame = 0; Frame < 256 && PC; ++Frame) {
    HMODULE Module = moduleOf(PC);
    if (!Module) {
      OS << format("#%-3u 0x%016llX <unknown module>\n", Frame, PC);
      return;
    }
    wchar_t Path[MAX_PATH];
    DWORD Length = ::GetModuleFileNameW(Module, Path, MAX_PATH);
    const wchar_t *Name = Path + Length;
    while (Name != Path && Name[-1] != L'\\')
      --Name;
    SmallString<64> Name8;
    if (sys::windows::UTF16ToUTF8(Name, Path + Length - Name, Name8))
      Name8 = "?";
    OS << format("#%-3u 0x%016llX %s+0x%llX%s\n", Frame, PC, Name8.c_str(),
                 PC - DWORD64(Module), Scanned ? " ?" : "");

    DWORD64 OldPC = PC, OldSP = SP, ImageBase;
    if (PRUNTIME_FUNCTION Function =
            ::RtlLookupFunctionEntry(PC, &ImageBase, nullptr)) {
      PVOID HandlerData;
      DWORD64 EstablisherFrame;
      ::RtlVirtualUnwind(UNW_FLAG_NHANDLER, ImageBase, PC, Function, &Context,
                         &HandlerData, &EstablisherFrame, nullptr);
      Scanned = false;
    } else {
      DWORD64 Slot = SP & ~DWORD64(7);
      while (Slot + 8 <= StackHigh &&
             !isReturnAddress(*reinterpret_cast<DWORD64 *>(Slot)))
        Slot += 8;
      if (Slot + 8 > StackHigh)
        return;
      PC = *reinterpret_cast<DWORD64 *>(Slot);
      SP = Slot + 8;
      Scanned = true;
    }
    if ((PC == OldPC && SP == OldSP) || SP < StackLow || SP > StackHigh)
      return;
  }
}

void llvm::sys::PrintStackTrace(raw_ostream &OS, int Depth) {
  // FIXME: Handle "Depth" parameter to print stack trace upto specified Depth
  LocalPrintStackTrace(OS, nullptr);
}

void llvm::sys::SetInterruptFunction(void (*IF)()) {
  RegisterHandler();
  InterruptFunction = IF;
  LeaveCriticalSection(&CriticalSection);
}

void llvm::sys::SetInfoSignalFunction(void (*Handler)()) {
  // Unimplemented.
}

void llvm::sys::SetOneShotPipeSignalFunction(void (*Handler)()) {
  OneShotPipeSignalFunction.exchange(Handler);
}

void llvm::sys::DefaultOneShotPipeSignalHandler() {
  llvm::sys::Process::Exit(EX_IOERR, /*NoCleanup=*/true);
}

void llvm::sys::CallOneShotPipeSignalHandler() {
  if (auto OldOneShotPipeFunction = OneShotPipeSignalFunction.exchange(nullptr))
    OldOneShotPipeFunction();
}

/// Add a function to be called when a signal is delivered to the process. The
/// handler can have a cookie passed to it to identify what instance of the
/// handler it is.
void llvm::sys::AddSignalHandler(sys::SignalHandlerCallback FnPtr, void *Cookie,
                                 bool NeedsPOSIXUtilitySignalHandling) {
  insertSignalHandler(FnPtr, Cookie);
  RegisterHandler();
  LeaveCriticalSection(&CriticalSection);
}

static void Cleanup(bool ExecuteSignalHandlers) {
  if (CleanupExecuted)
    return;

  EnterCriticalSection(&CriticalSection);

  // Prevent other thread from registering new files and directories for
  // removal, should we be executing because of the console handler callback.
  CleanupExecuted = true;

  // FIXME: open files cannot be deleted.
  if (FilesToRemove != NULL)
    while (!FilesToRemove->empty()) {
      llvm::sys::fs::remove(FilesToRemove->back());
      FilesToRemove->pop_back();
    }

  if (ExecuteSignalHandlers)
    llvm::sys::RunSignalHandlers();

  LeaveCriticalSection(&CriticalSection);
}

void llvm::sys::RunInterruptHandlers() {
  // Let's not interfere with stack trace symbolication and friends.
  auto BypassSandbox = sandbox::scopedDisable();

  // The interrupt handler may be called from an interrupt, but it may also be
  // called manually (such as the case of report_fatal_error with no registered
  // error handler). We must ensure that the critical section is properly
  // initialized.
  InitializeThreading();
  Cleanup(true);
}

void sys::CleanupOnSignal(uintptr_t Context) {
  // Let's not interfere with stack trace symbolication and friends.
  auto BypassSandbox = sandbox::scopedDisable();

  LPEXCEPTION_POINTERS EP = (LPEXCEPTION_POINTERS)Context;
  // Broken pipe is not a crash.
  //
  // 0xE0000000 is combined with the return code in the exception raised in
  // CrashRecoveryContext::HandleExit().
  unsigned RetCode = EP->ExceptionRecord->ExceptionCode;
  if (RetCode == (0xE0000000 | EX_IOERR))
    return;
  LLVMUnhandledExceptionFilter(EP);
}

static LONG WINAPI LLVMUnhandledExceptionFilter(LPEXCEPTION_POINTERS ep) {
  // Let's not interfere with stack trace symbolication and friends.
  auto BypassSandbox = sys::sandbox::scopedDisable();

  Cleanup(true);

  // Write out the exception code.
  if (ep && ep->ExceptionRecord)
    llvm::errs() << format("Exception Code: 0x%08X",
                           ep->ExceptionRecord->ExceptionCode)
                 << "\n";

  // Stack unwinding appears to modify the context. Copy it to preserve the
  // caller's context.
  CONTEXT ContextCopy;
  if (ep)
    memcpy(&ContextCopy, ep->ContextRecord, sizeof(ContextCopy));

  LocalPrintStackTrace(llvm::errs(), ep ? &ContextCopy : nullptr);

  return EXCEPTION_EXECUTE_HANDLER;
}

static BOOL WINAPI LLVMConsoleCtrlHandler(DWORD dwCtrlType) {
  // Let's not interfere with stack trace symbolication and friends.
  auto BypassSandbox = sys::sandbox::scopedDisable();

  // We are running in our very own thread, courtesy of Windows.
  EnterCriticalSection(&CriticalSection);
  // This function is only ever called when a CTRL-C or similar control signal
  // is fired. Killing a process in this way is normal, so don't trigger the
  // signal handlers.
  Cleanup(false);

  // If an interrupt function has been set, go and run one it; otherwise,
  // the process dies.
  void (*IF)() = InterruptFunction;
  InterruptFunction = 0; // Don't run it on another CTRL-C.

  if (IF) {
    // Note: if the interrupt function throws an exception, there is nothing
    // to catch it in this thread so it will kill the process.
    IF(); // Run it now.
    LeaveCriticalSection(&CriticalSection);
    return TRUE; // Don't kill the process.
  }

  // Allow normal processing to take place; i.e., the process dies.
  LeaveCriticalSection(&CriticalSection);
  return FALSE;
}

void sys::unregisterHandlers() {}
