/* The smoke tests' runtime: text output and the exit status, without a C
   library on the targets that have none here.

   SMOKE_HOSTED: Windows with the MSVC C runtime; main() is the entry.
   Otherwise the program defines smoke_main(), and smoke_start() is the entry:
   raw system calls on Linux (x86-64, AArch64); on Darwin the calls are only
   linked, not run; on Windows without a runtime (SMOKE_BARE) the entry
   returns the status and the output is dropped. */
#ifndef SMOKE_H
#define SMOKE_H

#ifdef __cplusplus
extern "C" {
#endif

static char smoke_buf[4096];
static unsigned smoke_len;

static void smoke_put(const char *s) {
  while (*s && smoke_len < sizeof smoke_buf)
    smoke_buf[smoke_len++] = *s++;
}

static void smoke_int(long long v) {
  char tmp[24];
  int n = 0;
  unsigned long long u = v < 0 ? 0ull - (unsigned long long)v : (unsigned long long)v;
  do
    tmp[n++] = (char)('0' + u % 10);
  while ((u /= 10) != 0);
  if (v < 0)
    tmp[n++] = '-';
  while (n && smoke_len < sizeof smoke_buf)
    smoke_buf[smoke_len++] = tmp[--n];
}

static void smoke_line(const char *label, long long v) {
  smoke_put(label);
  smoke_put(" ");
  smoke_int(v);
  smoke_put("\n");
}

#if defined(SMOKE_HOSTED)
#include <stdio.h>
static int smoke_finish(int status) {
  fwrite(smoke_buf, 1, smoke_len, stdout);
  return status;
}
#else
static long long smoke_syscall3(long long n, long long a, long long b,
                                long long c) {
#if defined(SMOKE_BARE)
  (void)n, (void)a, (void)b, (void)c;
  return 0;
#elif defined(__linux__) && defined(__x86_64__)
  long long r;
  __asm__ volatile("syscall"
                   : "=a"(r)
                   : "a"(n), "D"(a), "S"(b), "d"(c)
                   : "rcx", "r11", "memory");
  return r;
#elif defined(__linux__) && defined(__aarch64__)
  register long long x8 __asm__("x8") = n;
  register long long x0 __asm__("x0") = a;
  register long long x1 __asm__("x1") = b;
  register long long x2 __asm__("x2") = c;
  __asm__ volatile("svc 0" : "+r"(x0) : "r"(x8), "r"(x1), "r"(x2) : "memory");
  return x0;
#elif defined(__APPLE__) && defined(__aarch64__)
  register long long x16 __asm__("x16") = n;
  register long long x0 __asm__("x0") = a;
  register long long x1 __asm__("x1") = b;
  register long long x2 __asm__("x2") = c;
  __asm__ volatile("svc 0x80" : "+r"(x0) : "r"(x16), "r"(x1), "r"(x2) : "memory");
  return x0;
#elif defined(__APPLE__) && defined(__x86_64__)
  long long r;
  __asm__ volatile("syscall"
                   : "=a"(r)
                   : "a"(0x2000000 + n), "D"(a), "S"(b), "d"(c)
                   : "rcx", "r11", "memory");
  return r;
#else
#error "smoke.h: no system calls for this target"
#endif
}

#if defined(__linux__)
#if defined(__x86_64__)
enum { SMOKE_SYS_WRITE = 1, SMOKE_SYS_EXIT = 60 };
#else
enum { SMOKE_SYS_WRITE = 64, SMOKE_SYS_EXIT = 93 };
#endif
#else
enum { SMOKE_SYS_WRITE = 4, SMOKE_SYS_EXIT = 1 };
#endif

int smoke_main(void);

typedef void (*smoke_ctor)(void);
#if defined(__linux__)
extern smoke_ctor __init_array_start[] __attribute__((weak));
extern smoke_ctor __init_array_end[] __attribute__((weak));
#endif

#if defined(__x86_64__)
/* The entry is jumped to, not called: realign the stack for SSE spills. */
__attribute__((used, force_align_arg_pointer))
#else
__attribute__((used))
#endif
int smoke_start(void) {
#if defined(__linux__)
  /* A static program without a C library runs its constructors itself. */
  for (smoke_ctor *c = __init_array_start; c != __init_array_end; ++c)
    (*c)();
#endif
  int status = smoke_main();
  smoke_syscall3(SMOKE_SYS_WRITE, 1, (long long)(__INTPTR_TYPE__)smoke_buf,
                 smoke_len);
  smoke_syscall3(SMOKE_SYS_EXIT, status, 0, 0);
#if defined(SMOKE_BARE)
  return status;
#else
  for (;;) {
  }
#endif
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
#endif

#if defined(SMOKE_HOSTED)
#define SMOKE_MAIN() int smoke_main(void)
#define SMOKE_ENTRY                                                            \
  int main(void) { return smoke_finish(smoke_main()); }
#else
#define SMOKE_MAIN() int smoke_main(void)
#define SMOKE_ENTRY
#endif

#ifdef __cplusplus
}
#endif

#endif
