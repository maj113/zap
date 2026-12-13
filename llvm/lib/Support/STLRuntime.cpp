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
// threads, mutexes, condition variables and clocks on kernel32, a mutex being
// an SRW lock with its owning thread and a count of its locks; and the
// system_error maps and messages.
//
//===----------------------------------------------------------------------===//

#include "llvm/Support/ErrorHandling.h"
#include "llvm/Support/Windows/WindowsSupport.h"
#include <new>
#include <system_error>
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

// The system_error messages of system_category: the system's text for the
// code in US English, else the system language, else any, without its
// trailing whitespace (a size of 0 when there is none).
size_t __stdcall __std_system_error_allocate_message(unsigned long MessageId,
                                                     char **Message) noexcept {
  DWORD Characters = 0;
  for (int Attempt = 0; Attempt < 3 && Characters == 0; ++Attempt) {
    DWORD Language = 0;
    if (Attempt == 0)
      Language = 0x0409;
    else if (Attempt == 1 &&
             !::GetLocaleInfoEx(LOCALE_NAME_SYSTEM_DEFAULT,
                                LOCALE_ILANGUAGE | LOCALE_RETURN_NUMBER,
                                reinterpret_cast<LPWSTR>(&Language),
                                sizeof(Language) / sizeof(wchar_t)))
      continue;
    Characters = ::FormatMessageA(
        FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM |
            FORMAT_MESSAGE_IGNORE_INSERTS,
        nullptr, MessageId, Language, reinterpret_cast<char *>(Message), 0,
        nullptr);
  }
  size_t Size = Characters;
  for (; Size; --Size) {
    char C = (*Message)[Size - 1];
    if (C != ' ' && C != '\n' && C != '\r' && C != '\t' && C != '\0')
      break;
  }
  return Size;
}
void __stdcall __std_system_error_deallocate_message(char *Message) noexcept {
  ::LocalFree(Message);
}

} // extern "C"

namespace {
using std::errc;

/// The POSIX error of each Windows error with one, by Windows error.
struct WindowsErrorEntry {
  int Windows;
  errc Posix;
};
constexpr WindowsErrorEntry WindowsErrors[] = {
    {ERROR_INVALID_FUNCTION, errc::function_not_supported},
    {ERROR_FILE_NOT_FOUND, errc::no_such_file_or_directory},
    {ERROR_PATH_NOT_FOUND, errc::no_such_file_or_directory},
    {ERROR_TOO_MANY_OPEN_FILES, errc::too_many_files_open},
    {ERROR_ACCESS_DENIED, errc::permission_denied},
    {ERROR_INVALID_HANDLE, errc::invalid_argument},
    {ERROR_NOT_ENOUGH_MEMORY, errc::not_enough_memory},
    {ERROR_INVALID_ACCESS, errc::permission_denied},
    {ERROR_OUTOFMEMORY, errc::not_enough_memory},
    {ERROR_INVALID_DRIVE, errc::no_such_device},
    {ERROR_CURRENT_DIRECTORY, errc::permission_denied},
    {ERROR_NOT_SAME_DEVICE, errc::cross_device_link},
    {ERROR_WRITE_PROTECT, errc::permission_denied},
    {ERROR_BAD_UNIT, errc::no_such_device},
    {ERROR_NOT_READY, errc::resource_unavailable_try_again},
    {ERROR_SEEK, errc::io_error},
    {ERROR_WRITE_FAULT, errc::io_error},
    {ERROR_READ_FAULT, errc::io_error},
    {ERROR_SHARING_VIOLATION, errc::permission_denied},
    {ERROR_LOCK_VIOLATION, errc::no_lock_available},
    {ERROR_HANDLE_DISK_FULL, errc::no_space_on_device},
    {ERROR_NOT_SUPPORTED, errc::not_supported},
    {ERROR_BAD_NETPATH, errc::no_such_file_or_directory},
    {ERROR_DEV_NOT_EXIST, errc::no_such_device},
    {ERROR_BAD_NET_NAME, errc::no_such_file_or_directory},
    {ERROR_FILE_EXISTS, errc::file_exists},
    {ERROR_CANNOT_MAKE, errc::permission_denied},
    {ERROR_INVALID_PARAMETER, errc::invalid_argument},
    {ERROR_BROKEN_PIPE, errc::broken_pipe},
    {ERROR_OPEN_FAILED, errc::io_error},
    {ERROR_BUFFER_OVERFLOW, errc::filename_too_long},
    {ERROR_DISK_FULL, errc::no_space_on_device},
    {ERROR_SEM_TIMEOUT, errc::timed_out},
    {ERROR_INVALID_NAME, errc::no_such_file_or_directory},
    {ERROR_NEGATIVE_SEEK, errc::invalid_argument},
    {ERROR_BUSY_DRIVE, errc::device_or_resource_busy},
    {ERROR_DIR_NOT_EMPTY, errc::directory_not_empty},
    {ERROR_BUSY, errc::device_or_resource_busy},
    {ERROR_ALREADY_EXISTS, errc::file_exists},
    {ERROR_FILENAME_EXCED_RANGE, errc::filename_too_long},
    {ERROR_LOCKED, errc::no_lock_available},
    {WAIT_TIMEOUT, errc::timed_out},
    {ERROR_DIRECTORY, errc::invalid_argument},
    {ERROR_OPERATION_ABORTED, errc::operation_canceled},
    {ERROR_NOACCESS, errc::permission_denied},
    {ERROR_CANTOPEN, errc::io_error},
    {ERROR_CANTREAD, errc::io_error},
    {ERROR_CANTWRITE, errc::io_error},
    {ERROR_RETRY, errc::resource_unavailable_try_again},
    {ERROR_TIMEOUT, errc::timed_out},
    {ERROR_OPEN_FILES, errc::device_or_resource_busy},
    {ERROR_DEVICE_IN_USE, errc::device_or_resource_busy},
    {ERROR_REPARSE_TAG_INVALID, errc::invalid_argument},
    {WSAEINTR, errc::interrupted},
    {WSAEBADF, errc::bad_file_descriptor},
    {WSAEACCES, errc::permission_denied},
    {WSAEFAULT, errc::bad_address},
    {WSAEINVAL, errc::invalid_argument},
    {WSAEMFILE, errc::too_many_files_open},
    {WSAEWOULDBLOCK, errc::operation_would_block},
    {WSAEINPROGRESS, errc::operation_in_progress},
    {WSAEALREADY, errc::connection_already_in_progress},
    {WSAENOTSOCK, errc::not_a_socket},
    {WSAEDESTADDRREQ, errc::destination_address_required},
    {WSAEMSGSIZE, errc::message_size},
    {WSAEPROTOTYPE, errc::wrong_protocol_type},
    {WSAENOPROTOOPT, errc::no_protocol_option},
    {WSAEPROTONOSUPPORT, errc::protocol_not_supported},
    {WSAEOPNOTSUPP, errc::operation_not_supported},
    {WSAEAFNOSUPPORT, errc::address_family_not_supported},
    {WSAEADDRINUSE, errc::address_in_use},
    {WSAEADDRNOTAVAIL, errc::address_not_available},
    {WSAENETDOWN, errc::network_down},
    {WSAENETUNREACH, errc::network_unreachable},
    {WSAENETRESET, errc::network_reset},
    {WSAECONNABORTED, errc::connection_aborted},
    {WSAECONNRESET, errc::connection_reset},
    {WSAENOBUFS, errc::no_buffer_space},
    {WSAEISCONN, errc::already_connected},
    {WSAENOTCONN, errc::not_connected},
    {WSAETIMEDOUT, errc::timed_out},
    {WSAECONNREFUSED, errc::connection_refused},
    {WSAENAMETOOLONG, errc::filename_too_long},
    {WSAEHOSTUNREACH, errc::host_unreachable},
};

/// The text of each POSIX error.
struct PosixErrorEntry {
  errc Code;
  const char *Name;
};
constexpr PosixErrorEntry PosixErrors[] = {
    {static_cast<errc>(0), "success"},
    {errc::address_family_not_supported, "address family not supported"},
    {errc::address_in_use, "address in use"},
    {errc::address_not_available, "address not available"},
    {errc::already_connected, "already connected"},
    {errc::argument_list_too_long, "argument list too long"},
    {errc::argument_out_of_domain, "argument out of domain"},
    {errc::bad_address, "bad address"},
    {errc::bad_file_descriptor, "bad file descriptor"},
    {errc::bad_message, "bad message"},
    {errc::broken_pipe, "broken pipe"},
    {errc::connection_aborted, "connection aborted"},
    {errc::connection_already_in_progress, "connection already in progress"},
    {errc::connection_refused, "connection refused"},
    {errc::connection_reset, "connection reset"},
    {errc::cross_device_link, "cross device link"},
    {errc::destination_address_required, "destination address required"},
    {errc::device_or_resource_busy, "device or resource busy"},
    {errc::directory_not_empty, "directory not empty"},
    {errc::executable_format_error, "executable format error"},
    {errc::file_exists, "file exists"},
    {errc::file_too_large, "file too large"},
    {errc::filename_too_long, "filename too long"},
    {errc::function_not_supported, "function not supported"},
    {errc::host_unreachable, "host unreachable"},
    {errc::identifier_removed, "identifier removed"},
    {errc::illegal_byte_sequence, "illegal byte sequence"},
    {errc::inappropriate_io_control_operation, "inappropriate io control operation"},
    {errc::interrupted, "interrupted"},
    {errc::invalid_argument, "invalid argument"},
    {errc::invalid_seek, "invalid seek"},
    {errc::io_error, "io error"},
    {errc::is_a_directory, "is a directory"},
    {errc::message_size, "message size"},
    {errc::network_down, "network down"},
    {errc::network_reset, "network reset"},
    {errc::network_unreachable, "network unreachable"},
    {errc::no_buffer_space, "no buffer space"},
    {errc::no_child_process, "no child process"},
    {errc::no_link, "no link"},
    {errc::no_lock_available, "no lock available"},
    {errc::no_message_available, "no message available"},
    {errc::no_message, "no message"},
    {errc::no_protocol_option, "no protocol option"},
    {errc::no_space_on_device, "no space on device"},
    {errc::no_stream_resources, "no stream resources"},
    {errc::no_such_device_or_address, "no such device or address"},
    {errc::no_such_device, "no such device"},
    {errc::no_such_file_or_directory, "no such file or directory"},
    {errc::no_such_process, "no such process"},
    {errc::not_a_directory, "not a directory"},
    {errc::not_a_socket, "not a socket"},
    {errc::not_a_stream, "not a stream"},
    {errc::not_connected, "not connected"},
    {errc::not_enough_memory, "not enough memory"},
    {errc::not_supported, "not supported"},
    {errc::operation_canceled, "operation canceled"},
    {errc::operation_in_progress, "operation in progress"},
    {errc::operation_not_permitted, "operation not permitted"},
    {errc::operation_not_supported, "operation not supported"},
    {errc::operation_would_block, "operation would block"},
    {errc::owner_dead, "owner dead"},
    {errc::permission_denied, "permission denied"},
    {errc::protocol_error, "protocol error"},
    {errc::protocol_not_supported, "protocol not supported"},
    {errc::read_only_file_system, "read only file system"},
    {errc::resource_deadlock_would_occur, "resource deadlock would occur"},
    {errc::resource_unavailable_try_again, "resource unavailable try again"},
    {errc::result_out_of_range, "result out of range"},
    {errc::state_not_recoverable, "state not recoverable"},
    {errc::stream_timeout, "stream timeout"},
    {errc::text_file_busy, "text file busy"},
    {errc::timed_out, "timed out"},
    {errc::too_many_files_open_in_system, "too many files open in system"},
    {errc::too_many_files_open, "too many files open"},
    {errc::too_many_links, "too many links"},
    {errc::too_many_symbolic_link_levels, "too many symbolic link levels"},
    {errc::value_too_large, "value too large"},
    {errc::wrong_protocol_type, "wrong protocol type"},
};
} // namespace

namespace std {
/// The POSIX error of a Windows error, 0 without one.
int __cdecl _Winerror_map(int Code) {
  for (const WindowsErrorEntry &E : WindowsErrors)
    if (E.Windows == Code)
      return static_cast<int>(E.Posix);
  return 0;
}

/// The text of a POSIX error (generic_category's messages).
const char *__cdecl _Syserror_map(int Code) {
  for (const PosixErrorEntry &E : PosixErrors)
    if (static_cast<int>(E.Code) == Code)
      return E.Name;
  return "unknown error";
}
} // namespace std
