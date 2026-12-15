//===- Unix/Entry.inc - How a Zap process starts on Linux -------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// The entry point of the shipped programs on Linux, which link no C runtime
// start files and no C++, math or compiler support library (only libc.so.6).
// glibc's dynamic loader has loaded libc, relocated the image, set up libc
// and the main thread's thread-local storage and run .preinit_array before it
// jumps to _start, so libc's functions work although __libc_start_main never
// runs. _start does what that function does for a program: it registers the
// loader's finalizer (which runs .fini_array), runs .init_array, calls main
// and leaves through libc's exit (the __cxa_atexit functions, the
// finalizers, stdio's buffers).
//
//===----------------------------------------------------------------------===//

#include "../LinuxSyscalls.h"
#include <cstdlib>

const unsigned long *llvm::linux::AuxiliaryVector = nullptr;

extern "C" {

/// The environment, the one the kernel passed (libc.so.6 keeps its own
/// pointer to the same array).
char **environ = nullptr;

/// The program's main, by another name: C++ code cannot refer to main.
int programMain(int, char **) __asm__("main");

int __cxa_atexit(void (*)(void *), void *, void *);

/// The image's handle for __cxa_atexit (crtbegin.o's in a C runtime link).
__attribute__((visibility("hidden"))) void *__dso_handle = &__dso_handle;

/// The bounds of .init_array, which the linker defines.
extern void (*__init_array_start[])(int, char **, char **)
    __attribute__((visibility("hidden")));
extern void (*__init_array_end[])(int, char **, char **)
    __attribute__((visibility("hidden")));

/// \p Stack is the stack pointer at _start: argc, argv's entries, a null,
/// the environment, a null, the auxiliary vector. \p Finalizer is the
/// loader's, from rdx.
[[noreturn, gnu::used]] void zapStart(long *Stack, void (*Finalizer)()) {
  int Argc = int(Stack[0]);
  char **Argv = reinterpret_cast<char **>(Stack + 1);
  char **Environment = Argv + Argc + 1;
  environ = Environment;
  char **Variable = Environment;
  while (*Variable)
    ++Variable;
  llvm::linux::AuxiliaryVector =
      reinterpret_cast<const unsigned long *>(Variable + 1);
  if (Finalizer)
    __cxa_atexit(reinterpret_cast<void (*)(void *)>(Finalizer), nullptr,
                 nullptr);
  for (auto *Initializer = __init_array_start;
       Initializer != __init_array_end; ++Initializer)
    (*Initializer)(Argc, Argv, Environment);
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
        "  mov %rdx, %rsi\n"
        "  and $-16, %rsp\n"
        "  call zapStart\n"
        "  ud2\n"
        ".size _start, .-_start\n");
