//===- Startup.cpp - How a Zap process starts and ends on Windows ---------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// What the C runtime's startup gave a Zap image on Windows, Zap's own: the
// image's thread-local storage directory and the runner of thread_local
// destructors (which then ends the thread's heap), the thread-safe
// initialization of statics and abort's handler.
// Entry.cpp, linked into the shipped programs only, holds the rest.
//
//===----------------------------------------------------------------------===//

#include "llvm/Support/ErrorHandling.h"
#include "llvm/Support/Windows/WindowsSupport.h"
#include "llvm/Support/ZapAlloc.h"

extern "C" {

// Thread-local storage: the image's TLS directory, which the linker finds by
// the name _tls_used. The template of the thread-local variables lies
// between _tls_start (.tls) and _tls_end (.tls$ZZZ); the callbacks between
// __xl_a and __xl_z (.CRT$XLA-XLZ), where the destructor runner below puts
// its.
#pragma section(".tls", read, write)
#pragma section(".tls$ZZZ", read, write)
#pragma section(".CRT$XLA", long, read)
#pragma section(".CRT$XLD", long, read)
#pragma section(".CRT$XLZ", long, read)
#pragma section(".rdata$T", long, read)

unsigned long _tls_index = 0;
__declspec(allocate(".tls")) char _tls_start = 0;
__declspec(allocate(".tls$ZZZ")) char _tls_end = 0;
__declspec(allocate(".CRT$XLA")) PIMAGE_TLS_CALLBACK __xl_a = nullptr;
__declspec(allocate(".CRT$XLZ")) PIMAGE_TLS_CALLBACK __xl_z = nullptr;

// IMAGE_TLS_DIRECTORY64 with pointers, so that it is constant data.
struct TlsDirectory {
  void *StartOfRawData;
  void *EndOfRawData;
  unsigned long *Index;
  PIMAGE_TLS_CALLBACK *Callbacks;
  unsigned long SizeOfZeroFill;
  unsigned long Characteristics;
};
extern const __declspec(allocate(".rdata$T")) TlsDirectory _tls_used = {
    &_tls_start, &_tls_end, &_tls_index, &__xl_a + 1, 0, 0};

// The destructors of a thread's thread_local objects (__tlregdtor registers
// them), run in reverse when the thread or the process ends.
static constexpr unsigned MaxThreadDestructors = 64;
static thread_local void (*ThreadDestructors[MaxThreadDestructors])();
static thread_local unsigned ThreadDestructorCount;

int __tlregdtor(void (*Destructor)()) {
  if (ThreadDestructorCount == MaxThreadDestructors)
    llvm::report_fatal_error("too many thread_local destructors");
  ThreadDestructors[ThreadDestructorCount++] = Destructor;
  return 0;
}

} // extern "C"

void llvm::sys::windows::runThreadDestructors() {
  while (ThreadDestructorCount)
    ThreadDestructors[--ThreadDestructorCount]();
}

extern "C" {

static void NTAPI runThreadDestructorsAtDetach(void *, DWORD Reason, void *) {
  if (Reason == DLL_PROCESS_DETACH || Reason == DLL_THREAD_DETACH)
    llvm::sys::windows::runThreadDestructors();
  if (Reason == DLL_THREAD_DETACH)
    llvm::zapalloc::threadExit();
}
__declspec(allocate(".CRT$XLD")) PIMAGE_TLS_CALLBACK RunThreadDestructors =
    runThreadDestructorsAtDetach;

// Thread-safe initialization of function-local statics, the ABI MSVC's code
// generation calls: a guard is 0 before the initialization, -1 during it, and
// then the value of the global epoch at its end. A thread whose own epoch has
// reached a guard's value skips the call (the compiler tests that inline).
static SRWLOCK StaticsLock = SRWLOCK_INIT;
static CONDITION_VARIABLE StaticsDone = CONDITION_VARIABLE_INIT;
int _Init_global_epoch = -2147483647 - 1;
thread_local int _Init_thread_epoch = -2147483647 - 1;

void _Init_thread_header(int *Guard) {
  ::AcquireSRWLockExclusive(&StaticsLock);
  for (;;) {
    if (*Guard == 0) {
      *Guard = -1; // This thread initializes.
      break;
    }
    if (*Guard != -1) {
      _Init_thread_epoch = _Init_global_epoch;
      break;
    }
    ::SleepConditionVariableSRW(&StaticsDone, &StaticsLock, INFINITE, 0);
  }
  ::ReleaseSRWLockExclusive(&StaticsLock);
}

void _Init_thread_footer(int *Guard) {
  ::AcquireSRWLockExclusive(&StaticsLock);
  *Guard = ++_Init_global_epoch;
  _Init_thread_epoch = _Init_global_epoch;
  ::ReleaseSRWLockExclusive(&StaticsLock);
  ::WakeAllConditionVariable(&StaticsDone);
}

void _Init_thread_abort(int *Guard) {
  ::AcquireSRWLockExclusive(&StaticsLock);
  *Guard = 0;
  ::ReleaseSRWLockExclusive(&StaticsLock);
  ::WakeAllConditionVariable(&StaticsDone);
}

} // extern "C"

static llvm::sys::windows::AbortHandler CurrentAbortHandler = nullptr;

llvm::sys::windows::AbortHandler
llvm::sys::windows::setAbortHandler(AbortHandler Handler) {
  return reinterpret_cast<AbortHandler>(::InterlockedExchangePointer(
      reinterpret_cast<void *volatile *>(&CurrentAbortHandler),
      reinterpret_cast<void *>(Handler)));
}
