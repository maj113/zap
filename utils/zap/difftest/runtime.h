/* The difference tests' runtime: one line of output (the checksum) without a
   C library where there is none here.

   DIFFTEST_HOSTED: Windows with the MSVC C runtime; main() is the entry.
   Otherwise difftest_start() is the entry and makes raw Linux system calls
   (x86-64, AArch64). */
#ifndef DIFFTEST_RUNTIME_H
#define DIFFTEST_RUNTIME_H

typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;
typedef unsigned long long u64;
typedef int i32;
typedef long long i64;

static char dt_buf[64];
static unsigned dt_len;

static void dt_hex(u64 v) {
  for (int i = 60; i >= 0; i -= 4)
    dt_buf[dt_len++] = "0123456789abcdef"[(v >> i) & 15];
  dt_buf[dt_len++] = '\n';
}

/* A double's bits, without type punning through a pointer. */
static u64 dt_bits(double d) {
  union {
    double d;
    u64 u;
  } x;
  x.d = d;
  return x.u;
}

u64 dt_main(void);

#if defined(DIFFTEST_HOSTED)
#include <stdio.h>
int main(void) {
  dt_hex(dt_main());
  fwrite(dt_buf, 1, dt_len, stdout);
  return 0;
}
#else
static long long dt_syscall3(long long n, long long a, long long b, long long c) {
#if defined(__x86_64__)
  long long r;
  __asm__ volatile("syscall" : "=a"(r) : "a"(n), "D"(a), "S"(b), "d"(c) : "rcx", "r11", "memory");
  return r;
#elif defined(__aarch64__)
  register long long x8 __asm__("x8") = n;
  register long long x0 __asm__("x0") = a;
  register long long x1 __asm__("x1") = b;
  register long long x2 __asm__("x2") = c;
  __asm__ volatile("svc 0" : "+r"(x0) : "r"(x8), "r"(x1), "r"(x2) : "memory");
  return x0;
#else
#error "runtime.h: no system calls for this target"
#endif
}

#if defined(__x86_64__)
enum { DT_SYS_WRITE = 1, DT_SYS_EXIT = 60 };
/* The entry is jumped to, not called: realign the stack for SSE spills. */
__attribute__((used, force_align_arg_pointer))
#else
enum { DT_SYS_WRITE = 64, DT_SYS_EXIT = 93 };
__attribute__((used))
#endif
void difftest_start(void) {
  dt_hex(dt_main());
  dt_syscall3(DT_SYS_WRITE, 1, (long long)(__INTPTR_TYPE__)dt_buf, dt_len);
  dt_syscall3(DT_SYS_EXIT, 0, 0, 0);
  for (;;) {
  }
}

/* Freestanding code generation may call these. */
void *memcpy(void *d, const void *s, __SIZE_TYPE__ n) {
  char *dp = (char *)d;
  const char *sp = (const char *)s;
  while (n--)
    *dp++ = *sp++;
  return d;
}
void *memset(void *d, int c, __SIZE_TYPE__ n) {
  char *dp = (char *)d;
  while (n--)
    *dp++ = (char)c;
  return d;
}
void *memmove(void *d, const void *s, __SIZE_TYPE__ n) {
  char *dp = (char *)d;
  const char *sp = (const char *)s;
  if (dp < sp)
    while (n--)
      *dp++ = *sp++;
  else
    while (n--)
      dp[n] = sp[n];
  return d;
}
int memcmp(const void *a, const void *b, __SIZE_TYPE__ n) {
  const unsigned char *x = (const unsigned char *)a, *y = (const unsigned char *)b;
  for (; n--; ++x, ++y)
    if (*x != *y)
      return *x < *y ? -1 : 1;
  return 0;
}
#endif

#endif
