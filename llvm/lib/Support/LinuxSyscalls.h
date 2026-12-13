//===- LinuxSyscalls.h - Raw Linux system calls -----------------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// The Linux system calls of Pages.cpp and Threading.cpp, without the C
// library. A result in [-4095, -1] is the negated errno. x86-64: rax = number,
// rdi, rsi, rdx, r10, r8, r9 = arguments, rcx and r11 clobbered. AArch64:
// x8 = number, x0-x5 = arguments, the result in x0.
//
//===----------------------------------------------------------------------===//

#ifndef LLVM_LIB_SUPPORT_LINUXSYSCALLS_H
#define LLVM_LIB_SUPPORT_LINUXSYSCALLS_H

#include <cstddef>
#include <cstdint>

namespace llvm {
namespace linux {

#if defined(__x86_64__)
enum : long {
  SysMmap = 9,
  SysMprotect = 10,
  SysMunmap = 11,
  SysMadvise = 28,
  SysGettid = 186,
  SysFutex = 202,
};

inline long syscall6(long Number, long A, long B, long C, long D, long E,
                     long F) {
  long Result;
  register long R10 __asm__("r10") = D;
  register long R8 __asm__("r8") = E;
  register long R9 __asm__("r9") = F;
  __asm__ volatile("syscall"
                   : "=a"(Result)
                   : "0"(Number), "D"(A), "S"(B), "d"(C), "r"(R10), "r"(R8),
                     "r"(R9)
                   : "rcx", "r11", "memory");
  return Result;
}
#elif defined(__aarch64__)
enum : long {
  SysMmap = 222,
  SysMprotect = 226,
  SysMunmap = 215,
  SysMadvise = 233,
  SysGettid = 178,
  SysFutex = 98,
};

inline long syscall6(long Number, long A, long B, long C, long D, long E,
                     long F) {
  register long X8 __asm__("x8") = Number;
  register long X0 __asm__("x0") = A;
  register long X1 __asm__("x1") = B;
  register long X2 __asm__("x2") = C;
  register long X3 __asm__("x3") = D;
  register long X4 __asm__("x4") = E;
  register long X5 __asm__("x5") = F;
  __asm__ volatile("svc #0"
                   : "+r"(X0)
                   : "r"(X8), "r"(X1), "r"(X2), "r"(X3), "r"(X4), "r"(X5)
                   : "memory");
  return X0;
}
#else
#error "Raw system calls for this architecture are not written"
#endif

inline bool syscallFailed(long Result) {
  return static_cast<unsigned long>(Result) > static_cast<unsigned long>(-4096);
}

enum : int {
  ProtNone = 0,
  ProtRead = 1,
  ProtWrite = 2,
  MapPrivate = 0x02,
  MapAnonymous = 0x20,
  MapNoReserve = 0x4000,
  MadviseDontNeed = 4,
  FutexWaitPrivate = 0 | 128,
  FutexWakePrivate = 1 | 128,
};

inline long sysMmap(void *Address, size_t Bytes, int Protection, int Flags) {
  return syscall6(SysMmap, reinterpret_cast<long>(Address), long(Bytes),
                  Protection, Flags, -1, 0);
}
inline long sysMprotect(void *Address, size_t Bytes, int Protection) {
  return syscall6(SysMprotect, reinterpret_cast<long>(Address), long(Bytes),
                  Protection, 0, 0, 0);
}
inline long sysMadvise(void *Address, size_t Bytes, int Advice) {
  return syscall6(SysMadvise, reinterpret_cast<long>(Address), long(Bytes),
                  Advice, 0, 0, 0);
}
inline long sysMunmap(void *Address, size_t Bytes) {
  return syscall6(SysMunmap, reinterpret_cast<long>(Address), long(Bytes), 0,
                  0, 0, 0);
}
inline long sysGettid() { return syscall6(SysGettid, 0, 0, 0, 0, 0, 0); }
/// Sleeps while *Address == Expected, until woken.
inline long sysFutexWait(uint32_t *Address, uint32_t Expected) {
  return syscall6(SysFutex, reinterpret_cast<long>(Address), FutexWaitPrivate,
                  long(Expected), 0, 0, 0);
}
/// Wakes up to \p Waiters threads waiting on \p Address.
inline long sysFutexWake(uint32_t *Address, int Waiters) {
  return syscall6(SysFutex, reinterpret_cast<long>(Address), FutexWakePrivate,
                  Waiters, 0, 0, 0);
}

} // namespace linux
} // namespace llvm

#endif // LLVM_LIB_SUPPORT_LINUXSYSCALLS_H
