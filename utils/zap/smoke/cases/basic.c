/* Integer and floating-point arithmetic, loops, switches, function pointers,
   structs passed and returned by value. */
#include "smoke.h"

struct Pair {
  long long a, b;
  double d;
};

static struct Pair mix(struct Pair p, int k) {
  struct Pair r = {p.a * k + p.b, p.b - k, p.d * 1.5 + k};
  return r;
}

static int classify(int v) {
  switch (v % 7) {
  case 0: return 10;
  case 1: return 3;
  case 2: case 3: return -4;
  case 5: return 99;
  default: return v;
  }
}

static long long fold(long long (*f)(long long, long long), const int *v,
                      int n) {
  long long acc = 1;
  for (int i = 0; i < n; ++i)
    acc = f(acc, v[i]);
  return acc;
}
static long long add(long long x, long long y) { return x + y; }
static long long poly(long long x, long long y) { return x * 31 + y; }

SMOKE_MAIN() {
  int v[64];
  for (int i = 0; i < 64; ++i)
    v[i] = classify(i * 13 + 5) ^ (i << 3);
  smoke_line("sum", fold(add, v, 64));
  smoke_line("poly", fold(poly, v, 20));
  struct Pair p = {3, 4, 2.0};
  for (int k = 1; k < 6; ++k)
    p = mix(p, k);
  smoke_line("pair.a", p.a);
  smoke_line("pair.b", p.b);
  smoke_line("pair.d*1000", (long long)(p.d * 1000));
  unsigned long long h = 1469598103934665603ull;
  for (int i = 0; i < 1000; ++i)
    h = (h ^ (unsigned)i) * 1099511628211ull;
  smoke_line("fnv%1000003", (long long)(h % 1000003));
  smoke_line("div", (-7LL / 2) * 100 + (-7LL % 2));
  return 0;
}
SMOKE_ENTRY
