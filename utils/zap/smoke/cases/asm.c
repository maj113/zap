/* Inline assembly with register, memory and immediate operands. */
#include "smoke.h"

static long long scaled(long long base, long long index) {
  long long r;
#if defined(__x86_64__)
  __asm__("leaq 8(%1,%2,4), %0" : "=r"(r) : "r"(base), "r"(index));
#else
  __asm__("add %0, %1, %2, lsl #2\n\tadd %0, %0, #8"
          : "=&r"(r)
          : "r"(base), "r"(index));
#endif
  return r;
}

static int bump(int *p) {
#if defined(__x86_64__)
  __asm__ volatile("addl $5, %0" : "+m"(*p));
#else
  int t;
  __asm__ volatile("ldr %w0, %1\n\tadd %w0, %w0, #5\n\tstr %w0, %1"
                   : "=&r"(t), "+m"(*p));
#endif
  return *p;
}

SMOKE_MAIN() {
  int v = 10;
  smoke_line("scaled", scaled(100, 7));
  smoke_line("bump", bump(&v) + bump(&v));
  return 0;
}
SMOKE_ENTRY
