/* Variadic functions: integers, long longs, doubles and pointers. */
#include "smoke.h"
#include <stdarg.h>

static long long sum(int n, ...) {
  va_list ap;
  va_start(ap, n);
  long long s = 0;
  for (int i = 0; i < n; ++i) {
    switch (i % 3) {
    case 0: s += va_arg(ap, int); break;
    case 1: s += va_arg(ap, long long) * 2; break;
    default: s += (long long)(va_arg(ap, double) * 10); break;
    }
  }
  va_end(ap);
  return s;
}

static int count(const char *first, ...) {
  va_list ap, copy;
  va_start(ap, first);
  va_copy(copy, ap);
  int n = 1;
  while (va_arg(copy, const char *))
    ++n;
  va_end(copy);
  va_end(ap);
  return n;
}

SMOKE_MAIN() {
  smoke_line("sum", sum(7, 1, 2LL, 3.5, 4, 5LL, 6.25, 7));
  smoke_line("count", count("a", "b", "c", "d", (const char *)0));
  return 0;
}
SMOKE_ENTRY
