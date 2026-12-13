//===- STLRuntime.cpp - What the Microsoft STL's library gave Zap ---------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// Zap's own definitions of what the Microsoft STL's headers call into its
// library (msvcprt/libcpmt), so Zap's images link no C runtime (ZAP.md), as
// the STL's sources implement them (Apache-2.0 WITH LLVM-exception):
// std::nothrow, the raise handler and the errors (fatal with exceptions off);
// and threads, mutexes, condition variables and clocks on kernel32, a mutex
// being an SRW lock with its owning thread and a count of its locks.
//
//===----------------------------------------------------------------------===//

#include "llvm/Support/ErrorHandling.h"
#include "llvm/Support/Windows/WindowsSupport.h"
#include <new>
#include <xthreads.h>

const std::nothrow_t std::nothrow{};
std::_Prhand std::_Raise_handler = nullptr;

namespace std {
[[noreturn]] void __cdecl _Xbad_alloc() {
  llvm::report_bad_alloc_error("Allocation failed");
}
[[noreturn]] void __cdecl _Xbad_function_call() {
  llvm::report_fatal_error("bad function call");
}
[[noreturn]] void __cdecl _Xinvalid_argument(const char *Message) {
  llvm::report_fatal_error(Message);
}
[[noreturn]] void __cdecl _Xlength_error(const char *Message) {
  llvm::report_fatal_error(Message);
}
[[noreturn]] void __cdecl _Xout_of_range(const char *Message) {
  llvm::report_fatal_error(Message);
}
[[noreturn]] void __cdecl _Xruntime_error(const char *Message) {
  llvm::report_fatal_error(Message);
}
[[noreturn]] void __cdecl _Throw_Cpp_error(int) {
  llvm::report_fatal_error("invalid use of a std::thread or std::mutex");
}
} // namespace std

static PSRWLOCK srwLock(_Mtx_t Mutex) {
  return reinterpret_cast<PSRWLOCK>(&Mutex->_Critical_section._M_srw_lock);
}
static PCONDITION_VARIABLE conditionVariable(_Cnd_t Condition) {
  return reinterpret_cast<PCONDITION_VARIABLE>(&Condition->_Stl_cv._Win_cv);
}

extern "C" {

uintptr_t __cdecl _beginthreadex(void *, unsigned StackSize,
                                 unsigned(__stdcall *Start)(void *),
                                 void *Argument, unsigned Flags,
                                 unsigned *ThreadId) {
  return reinterpret_cast<uintptr_t>(::CreateThread(
      nullptr, StackSize, reinterpret_cast<LPTHREAD_START_ROUTINE>(Start),
      Argument, Flags, reinterpret_cast<DWORD *>(ThreadId)));
}

_Thrd_result _Thrd_join(_Thrd_t Thread, int *Result) noexcept {
  if (::WaitForSingleObjectEx(Thread._Hnd, INFINITE, FALSE) == WAIT_FAILED)
    return _Thrd_result::_Error;
  if (Result) {
    DWORD Code;
    if (!::GetExitCodeThread(Thread._Hnd, &Code))
      return _Thrd_result::_Error;
    *Result = int(Code);
  }
  return ::CloseHandle(Thread._Hnd) ? _Thrd_result::_Success
                                    : _Thrd_result::_Error;
}
_Thrd_id_t _Thrd_id() noexcept { return ::GetCurrentThreadId(); }
void __stdcall _Thrd_sleep_for(unsigned long Milliseconds) noexcept {
  ::Sleep(Milliseconds);
}
void _Thrd_yield() noexcept { ::SwitchToThread(); }

_Thrd_result _Mtx_lock(_Mtx_t Mutex) noexcept {
  long Self = long(::GetCurrentThreadId());
  if (Mutex->_Thread_id != Self)
    ::AcquireSRWLockExclusive(srwLock(Mutex));
  if (++Mutex->_Count == 1) {
    Mutex->_Thread_id = Self;
  } else if (!(Mutex->_Type & _Mtx_recursive)) {
    // A plain mutex this thread already holds (std::mutex::lock fails).
    --Mutex->_Count;
    return _Thrd_result::_Busy;
  }
  return _Thrd_result::_Success;
}
_Thrd_result _Mtx_unlock(_Mtx_t Mutex) noexcept {
  if (--Mutex->_Count == 0) {
    Mutex->_Thread_id = -1;
    ::ReleaseSRWLockExclusive(srwLock(Mutex));
  }
  return _Thrd_result::_Success;
}

_Thrd_result _Cnd_wait(_Cnd_t Condition, _Mtx_t Mutex) noexcept {
  Mutex->_Thread_id = -1;
  --Mutex->_Count;
  ::SleepConditionVariableSRW(conditionVariable(Condition), srwLock(Mutex),
                              INFINITE, 0);
  Mutex->_Thread_id = long(::GetCurrentThreadId());
  ++Mutex->_Count;
  return _Thrd_result::_Success;
}
_Thrd_result _Cnd_broadcast(_Cnd_t Condition) noexcept {
  ::WakeAllConditionVariable(conditionVariable(Condition));
  return _Thrd_result::_Success;
}
_Thrd_result _Cnd_signal(_Cnd_t Condition) noexcept {
  ::WakeConditionVariable(conditionVariable(Condition));
  return _Thrd_result::_Success;
}

// The notifications a thread owes at its end (std::promise's *_at_thread_exit):
// the mutex it holds until then, the condition variable to wake and the flag
// to set. Every std::thread calls _Cnd_do_broadcast_at_thread_exit last.
namespace {
struct ThreadExitNotification {
  _Thrd_id_t Thread;
  _Mtx_t Mutex;
  _Cnd_t Condition;
  int *Ready;
};
} // namespace
static constexpr unsigned MaxThreadExitNotifications = 64;
static ThreadExitNotification
    ThreadExitNotifications[MaxThreadExitNotifications];
static SRWLOCK ThreadExitLock = SRWLOCK_INIT;

void _Cnd_register_at_thread_exit(_Cnd_t Condition, _Mtx_t Mutex,
                                  int *Ready) noexcept {
  ::AcquireSRWLockExclusive(&ThreadExitLock);
  ThreadExitNotification *Free = nullptr;
  for (ThreadExitNotification &N : ThreadExitNotifications)
    if (!N.Mutex) {
      Free = &N;
      break;
    }
  if (!Free)
    llvm::report_fatal_error("too many notifications at thread exit");
  *Free = {::GetCurrentThreadId(), Mutex, Condition, Ready};
  ::ReleaseSRWLockExclusive(&ThreadExitLock);
}
void _Cnd_unregister_at_thread_exit(_Mtx_t Mutex) noexcept {
  ::AcquireSRWLockExclusive(&ThreadExitLock);
  for (ThreadExitNotification &N : ThreadExitNotifications)
    if (N.Mutex == Mutex)
      N = {};
  ::ReleaseSRWLockExclusive(&ThreadExitLock);
}
void _Cnd_do_broadcast_at_thread_exit() noexcept {
  _Thrd_id_t Self = ::GetCurrentThreadId();
  ::AcquireSRWLockExclusive(&ThreadExitLock);
  for (ThreadExitNotification &N : ThreadExitNotifications)
    if (N.Mutex && N.Thread == Self) {
      if (N.Ready)
        *N.Ready = 1;
      _Cnd_broadcast(N.Condition);
      _Mtx_unlock(N.Mutex);
      N = {};
    }
  ::ReleaseSRWLockExclusive(&ThreadExitLock);
}

long long _Query_perf_counter() noexcept {
  LARGE_INTEGER Count;
  ::QueryPerformanceCounter(&Count);
  return Count.QuadPart;
}
long long _Query_perf_frequency() noexcept {
  LARGE_INTEGER Frequency;
  ::QueryPerformanceFrequency(&Frequency);
  return Frequency.QuadPart;
}
// Windows 8's, which WindowsSupport.h's _WIN32_WINNT leaves undeclared.
__declspec(dllimport) void WINAPI GetSystemTimePreciseAsFileTime(LPFILETIME);

/// The system time in 100 ns units since 1970 (std::chrono::system_clock).
long long _Xtime_get_ticks() noexcept {
  FILETIME Time;
  ::GetSystemTimePreciseAsFileTime(&Time);
  return static_cast<long long>(
      ((static_cast<unsigned long long>(Time.dwHighDateTime) << 32) |
       Time.dwLowDateTime) -
      0x19DB1DED53E8000ULL);
}

} // extern "C"
