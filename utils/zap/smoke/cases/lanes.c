/* A vector lane that starts undefined and gets defined bits: the compiler may
   pick any value for the undefined bits, but the bits the program sets must
   survive. x86 once turned such a lane into poison while splitting the
   vector, then folded the whole word to all ones (clang read its precompiled
   headers' language options this way). */
#include "smoke.h"

typedef unsigned long long v4u64 __attribute__((vector_size(32)));
typedef unsigned long long v2u64 __attribute__((vector_size(16)));

__attribute__((noinline)) void lanes_rebuild(v4u64 *out,
                                             const unsigned long long *rec,
                                             const v2u64 *src) {
  v4u64 u; /* lane 0 stays undefined */
  u[1] = ~0ull;
  v2u64 s = *src;
  v4u64 w = __builtin_shufflevector(
      u, __builtin_shufflevector(s, s, 0, 1, -1, -1), 0, 1, 4, 5);
  w = (w & (v4u64){0xFFFFFFFC00000000ull, 0, 0xFF800000ull,
                   0xFFFFFFFE00000000ull}) |
      (v4u64){0x340000000ull, 0x243010000000000ull, 0x247000ull, 0};
  *out = w;
  ((unsigned long long *)out)[0] = (w[0] & 0xFFFFFFFC00000000ull) | (rec[1] & 1);
}

SMOKE_MAIN() {
  static v4u64 out;
  unsigned long long rec[2] = {7, 0};
  v2u64 src = {0x123456789ull, 0xFEDCBA9876543210ull};
  lanes_rebuild(&out, rec, &src);
  smoke_line("defined bits, record 0", (long long)(out[0] & 0x3FFFFFFFFull));
  rec[1] = 1;
  lanes_rebuild(&out, rec, &src);
  smoke_line("defined bits, record 1", (long long)(out[0] & 0x3FFFFFFFFull));
  smoke_line("lane 1", out[1] == 0x243010000000000ull);
  smoke_line("lane 2", (long long)out[2]);
  smoke_line("lane 3", (long long)out[3]);
  return 0;
}
SMOKE_ENTRY
