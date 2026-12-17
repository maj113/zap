/*===---- x86intrin.h - Zap's own build on Windows -------------------------===
 *
 * The Windows SDK's <wchar.h> includes <intrin.h>, which in clang includes
 * <x86intrin.h> and with it every x86 intrinsic header (about 1.8 MB, a third
 * of each precompiled header). This header replaces <x86intrin.h> in Zap's own
 * Windows compiles (rules/build.txt) with the part the SDK's and the STL's
 * inline functions call: the IA-32 helpers, SSE2 and AVX2. A source that calls
 * another intrinsic includes its header (<immintrin.h>, <nmmintrin.h>...).
 *
 *===-----------------------------------------------------------------------===
 */

#ifndef __X86INTRIN_H
#define __X86INTRIN_H

#include <ia32intrin.h>

#include <emmintrin.h>

/* avxintrin.h and avx2intrin.h refuse to be included except from
   <immintrin.h>; a later <immintrin.h> skips them by their own guards. */
#ifndef __IMMINTRIN_H
#define __IMMINTRIN_H
#define ZAP_X86INTRIN_IMMINTRIN
#endif
#include <avxintrin.h>
#include <avx2intrin.h>
#ifdef ZAP_X86INTRIN_IMMINTRIN
#undef __IMMINTRIN_H
#undef ZAP_X86INTRIN_IMMINTRIN
#endif

#endif /* __X86INTRIN_H */
