//===- Runtime.cpp - What the C runtime gave Zap --------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// Zap's own definitions of the C runtime functions it uses, so its images link
// no C runtime (ZAP.md): the global operator new and delete, the memory and
// string functions the compiler and the code call, and on Windows __chkstk,
// _fltused and _purecall. The C runtime's definitions sit in their own
// archive members, which the linker no longer pulls in once these resolve the
// names first.
//
// operator new and delete are the fallback for code not yet in arenas, on the
// allocator of Zap's malloc and free (rpmalloc on Windows).
//
// The string functions are plain loops; their bodies must not become calls to
// themselves, so the file is compiled without the builtins of the names it
// defines (no_builtin below).
//
//===----------------------------------------------------------------------===//

#include "llvm/Support/ErrorHandling.h"
#include <cstddef>
#include <cstdint>
#include <new>

// The allocator Zap's malloc and free already are: rpmalloc on reserved pages
// on Windows (LLVM_ENABLE_RPMALLOC), the C library's on Linux until Zap's own
// replaces it.
extern "C" void *malloc(size_t);
extern "C" void free(void *);
#ifdef _WIN32
extern "C" void *rpaligned_alloc(size_t Alignment, size_t Bytes);
#else
extern "C" void *aligned_alloc(size_t Alignment, size_t Bytes);
#endif

static void *heapAllocate(size_t Bytes) { return malloc(Bytes ? Bytes : 1); }
static void *heapAllocateAligned(size_t Bytes, size_t Alignment) {
#ifdef _WIN32
  return rpaligned_alloc(Alignment, Bytes ? Bytes : 1);
#else
  return aligned_alloc(Alignment, (Bytes + Alignment - 1) & ~(Alignment - 1));
#endif
}
static void heapFree(void *Block) { free(Block); }

static void *allocateOrDie(size_t Bytes) {
  void *Block = heapAllocate(Bytes);
  if (!Block)
    llvm::report_bad_alloc_error("Allocation failed");
  return Block;
}

void *operator new(size_t Bytes) { return allocateOrDie(Bytes); }
void *operator new[](size_t Bytes) { return allocateOrDie(Bytes); }
void *operator new(size_t Bytes, const std::nothrow_t &) noexcept {
  return heapAllocate(Bytes);
}
void *operator new[](size_t Bytes, const std::nothrow_t &) noexcept {
  return heapAllocate(Bytes);
}
void *operator new(size_t Bytes, std::align_val_t Alignment) {
  void *Block = heapAllocateAligned(Bytes, size_t(Alignment));
  if (!Block)
    llvm::report_bad_alloc_error("Allocation failed");
  return Block;
}
void *operator new(size_t Bytes, std::align_val_t Alignment,
                   const std::nothrow_t &) noexcept {
  return heapAllocateAligned(Bytes, size_t(Alignment));
}
void operator delete(void *Block) noexcept { heapFree(Block); }
void operator delete[](void *Block) noexcept { heapFree(Block); }
void operator delete(void *Block, size_t) noexcept { heapFree(Block); }
void operator delete[](void *Block, size_t) noexcept { heapFree(Block); }
void operator delete(void *Block, std::align_val_t) noexcept {
  heapFree(Block);
}
void operator delete(void *Block, size_t, std::align_val_t) noexcept {
  heapFree(Block);
}

#define NO_BUILTIN(...) __attribute__((no_builtin(__VA_ARGS__)))

extern "C" {

NO_BUILTIN("memcpy") void *memcpy(void *To, const void *From, size_t Bytes) {
  void *Result = To;
  __asm__ volatile("rep movsb"
                   : "+D"(To), "+S"(From), "+c"(Bytes)
                   :
                   : "memory");
  return Result;
}

NO_BUILTIN("memmove") void *memmove(void *To, const void *From, size_t Bytes) {
  // Forward unless the destination starts inside the source.
  if (reinterpret_cast<uintptr_t>(To) - reinterpret_cast<uintptr_t>(From) >=
      Bytes)
    return memcpy(To, From, Bytes);
  unsigned char *D = static_cast<unsigned char *>(To) + Bytes;
  const unsigned char *S = static_cast<const unsigned char *>(From) + Bytes;
  while (Bytes--)
    *--D = *--S;
  return To;
}

NO_BUILTIN("memset") void *memset(void *To, int Value, size_t Bytes) {
  void *Result = To;
  __asm__ volatile("rep stosb"
                   : "+D"(To), "+c"(Bytes)
                   : "a"(Value)
                   : "memory");
  return Result;
}

NO_BUILTIN("memcmp") int memcmp(const void *L, const void *R, size_t Bytes) {
  const unsigned char *A = static_cast<const unsigned char *>(L);
  const unsigned char *B = static_cast<const unsigned char *>(R);
  for (; Bytes; --Bytes, ++A, ++B)
    if (*A != *B)
      return *A < *B ? -1 : 1;
  return 0;
}

NO_BUILTIN("memchr") void *memchr(const void *Data, int C, size_t Bytes) {
  const unsigned char *P = static_cast<const unsigned char *>(Data);
  for (; Bytes; --Bytes, ++P)
    if (*P == static_cast<unsigned char>(C))
      return const_cast<unsigned char *>(P);
  return nullptr;
}

NO_BUILTIN("strlen") size_t strlen(const char *S) {
  const char *P = S;
  while (*P)
    ++P;
  return P - S;
}

NO_BUILTIN("strcmp") int strcmp(const char *L, const char *R) {
  const unsigned char *A = reinterpret_cast<const unsigned char *>(L);
  const unsigned char *B = reinterpret_cast<const unsigned char *>(R);
  while (*A && *A == *B)
    ++A, ++B;
  return *A < *B ? -1 : *A > *B;
}

NO_BUILTIN("strncmp") int strncmp(const char *L, const char *R, size_t Max) {
  const unsigned char *A = reinterpret_cast<const unsigned char *>(L);
  const unsigned char *B = reinterpret_cast<const unsigned char *>(R);
  for (; Max; --Max, ++A, ++B) {
    if (*A != *B)
      return *A < *B ? -1 : 1;
    if (!*A)
      return 0;
  }
  return 0;
}

NO_BUILTIN("strchr") char *strchr(const char *S, int C) {
  for (;; ++S) {
    if (*S == static_cast<char>(C))
      return const_cast<char *>(S);
    if (!*S)
      return nullptr;
  }
}

NO_BUILTIN("strrchr") char *strrchr(const char *S, int C) {
  const char *Last = nullptr;
  for (;; ++S) {
    if (*S == static_cast<char>(C))
      Last = S;
    if (!*S)
      return const_cast<char *>(Last);
  }
}

NO_BUILTIN("strstr") char *strstr(const char *Text, const char *Word) {
  if (!*Word)
    return const_cast<char *>(Text);
  for (; *Text; ++Text) {
    const char *T = Text, *W = Word;
    while (*W && *T == *W)
      ++T, ++W;
    if (!*W)
      return const_cast<char *>(Text);
  }
  return nullptr;
}

NO_BUILTIN("strpbrk") char *strpbrk(const char *S, const char *Accept) {
  for (; *S; ++S)
    for (const char *A = Accept; *A; ++A)
      if (*S == *A)
        return const_cast<char *>(S);
  return nullptr;
}

NO_BUILTIN("strcspn") size_t strcspn(const char *S, const char *Reject) {
  size_t N = 0;
  for (; S[N]; ++N)
    for (const char *R = Reject; *R; ++R)
      if (S[N] == *R)
        return N;
  return N;
}

NO_BUILTIN("strncpy") char *strncpy(char *To, const char *From, size_t Max) {
  size_t N = 0;
  for (; N < Max && From[N]; ++N)
    To[N] = From[N];
  for (; N < Max; ++N)
    To[N] = '\0';
  return To;
}

#ifdef _WIN32
// The compiler's reference to the floating-point marker: a symbol of no
// storage.
__asm__(".globl _fltused\n.set _fltused, 0\n");

// Touches each stack page of a frame the compiler is about to allocate, from
// the top down, so the guard page commits them in order. RAX holds the frame
// size; every register but the flags is preserved
// (X86FrameLowering::emitStackProbeCall).
__attribute__((naked)) void __chkstk() {
  __asm__ volatile("push %%rcx\n"
                   "lea 16(%%rsp), %%rcx\n"
                   "sub %%rax, %%rcx\n"
                   "sub $0x1000, %%rax\n"
                   "jbe 2f\n"
                   "1:\n"
                   "testb $0, (%%rcx,%%rax)\n"
                   "sub $0x1000, %%rax\n"
                   "ja 1b\n"
                   "2:\n"
                   "testb $0, (%%rcx)\n"
                   "lea 16(%%rsp), %%rax\n"
                   "sub %%rcx, %%rax\n"
                   "pop %%rcx\n"
                   "ret\n" ::
                       : "cc", "memory");
}

/// A call of a pure virtual function: a bug.
int _purecall() { llvm::report_fatal_error("pure virtual function called"); }
#endif

} // extern "C"
