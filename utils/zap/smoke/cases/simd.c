/* Vector intrinsics: SSE2 on x86-64, NEON on AArch64, and generic vectors. */
#include "smoke.h"
#if defined(__x86_64__)
#include <emmintrin.h>
#elif defined(__aarch64__)
#include <arm_neon.h>
#endif

typedef int v4i __attribute__((vector_size(16)));

static int dot(const int *a, const int *b, int n) {
#if defined(__x86_64__)
  __m128i acc = _mm_setzero_si128();
  for (int i = 0; i < n; i += 4) {
    __m128i x = _mm_loadu_si128((const __m128i *)(a + i));
    __m128i y = _mm_loadu_si128((const __m128i *)(b + i));
    __m128i lo = _mm_mul_epu32(x, y);
    __m128i hi = _mm_mul_epu32(_mm_srli_epi64(x, 32), _mm_srli_epi64(y, 32));
    acc = _mm_add_epi32(acc, _mm_unpacklo_epi32(_mm_shuffle_epi32(lo, 8),
                                                _mm_shuffle_epi32(hi, 8)));
  }
  int t[4];
  _mm_storeu_si128((__m128i *)t, acc);
  return t[0] + t[1] + t[2] + t[3];
#else
  int32x4_t acc = vdupq_n_s32(0);
  for (int i = 0; i < n; i += 4)
    acc = vmlaq_s32(acc, vld1q_s32(a + i), vld1q_s32(b + i));
  return vaddvq_s32(acc);
#endif
}

SMOKE_MAIN() {
  int a[32], b[32];
  for (int i = 0; i < 32; ++i) {
    a[i] = i * 3 - 7;
    b[i] = 11 - i;
  }
  smoke_line("dot", dot(a, b, 32));
  v4i x = {1, 2, 3, 4}, y = {10, 20, 30, 40};
  v4i z = x * y + (y >> 1);
  smoke_line("vec", z[0] + z[1] * 10 + z[2] * 100 + z[3] * 1000);
  return 0;
}
SMOKE_ENTRY
