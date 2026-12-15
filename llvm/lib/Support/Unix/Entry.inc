//===- Unix/Entry.inc - How a Zap process starts on Linux -------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// The entry point of the shipped programs on Linux, static images that link
// no C library, C++ library or compiler support library. The kernel jumps
// to _start with argc, argv, the environment and the auxiliary vector on the
// stack and no dynamic loader before it, so _start does what the loader and
// __libc_start_main would: it sets up the main thread's thread-local storage
// (LinuxThreads.cpp), runs .preinit_array and .init_array, calls main and
// leaves through exit (LinuxThreads.cpp: thread_local destructors, the
// atexit functions, .fini_array).
//
//===----------------------------------------------------------------------===//

#include "../LinuxSyscalls.h"
#include <cstdlib>

const unsigned long *llvm::linux::AuxiliaryVector = nullptr;

extern "C" {

/// The environment the kernel passed.
char **environ = nullptr;

/// The program's main, by another name: C++ code cannot refer to main.
int programMain(int, char **) __asm__("main");

/// The image's handle for __cxa_atexit (crtbegin.o's in a C runtime link).
__attribute__((visibility("hidden"))) void *__dso_handle = &__dso_handle;

/// The bounds of .preinit_array and .init_array, which the linker defines.
using Initializer = void (*)(int, char **, char **);
extern Initializer __preinit_array_start[]
    __attribute__((visibility("hidden")));
extern Initializer __preinit_array_end[]
    __attribute__((visibility("hidden")));
extern Initializer __init_array_start[] __attribute__((visibility("hidden")));
extern Initializer __init_array_end[] __attribute__((visibility("hidden")));

/// \p Stack is the stack pointer at _start: argc, argv's entries, a null,
/// the environment, a null, the auxiliary vector. Nothing here may read a
/// thread-local variable (errno included) before startMainThread.
[[noreturn, gnu::used]] void zapStart(long *Stack) {
  int Argc = int(Stack[0]);
  char **Argv = reinterpret_cast<char **>(Stack + 1);
  char **Environment = Argv + Argc + 1;
  environ = Environment;
  char **Variable = Environment;
  while (*Variable)
    ++Variable;
  llvm::linux::AuxiliaryVector =
      reinterpret_cast<const unsigned long *>(Variable + 1);
  llvm::linux::startMainThread(llvm::linux::AuxiliaryVector);
  for (Initializer *I = __preinit_array_start; I != __preinit_array_end; ++I)
    (*I)(Argc, Argv, Environment);
  for (Initializer *I = __init_array_start; I != __init_array_end; ++I)
    (*I)(Argc, Argv, Environment);
  exit(programMain(Argc, Argv));
}

} // extern "C"

// The outermost frame (rbp 0), the stack aligned for the call.
__asm__(".text\n"
        ".globl _start\n"
        ".type _start,@function\n"
        "_start:\n"
        "  xor %ebp, %ebp\n"
        "  mov %rsp, %rdi\n"
        "  and $-16, %rsp\n"
        "  call zapStart\n"
        "  ud2\n"
        ".size _start, .-_start\n");
