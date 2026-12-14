// C++: static initialization, virtual dispatch, templates, lambdas, and
// (where the target runs it) exceptions with unwinding through destructors.
#include "smoke.h"

static int constructed;
struct Global {
  int v;
  Global(int x) : v(x * 3) { ++constructed; }
};
static Global g1(7), g2(11);

struct Shape {
  virtual ~Shape() {}
  virtual long area() const = 0;
};
struct Rect : Shape {
  long w, h;
  Rect(long a, long b) : w(a), h(b) {}
  long area() const override { return w * h; }
};
struct Square : Rect {
  explicit Square(long s) : Rect(s, s) {}
  long area() const override { return Rect::area() + 1; }
};

template <typename T, int N> struct Ring {
  T data[N] = {};
  int head = 0;
  void push(T v) { data[head++ % N] = v; }
  template <typename F> T reduce(F f, T init) const {
    for (int i = 0; i < N; ++i)
      init = f(init, data[i]);
    return init;
  }
};

#if defined(SMOKE_EXCEPTIONS)
static int destroyed;
struct Guard {
  ~Guard() { ++destroyed; }
};
struct Error {
  int code;
};
__attribute__((noinline)) static int dive(int n) {
  Guard g;
  if (n == 0)
    throw Error{42};
  return dive(n - 1) + 1;
}
#endif

extern "C" SMOKE_MAIN() {
  smoke_line("ctors", constructed * 100 + g1.v + g2.v);
  Rect r(3, 4);
  Square s(5);
  Shape *shapes[] = {&r, &s};
  long total = 0;
  for (Shape *p : shapes)
    total += p->area();
  smoke_line("areas", total);
  Ring<long long, 5> ring;
  for (int i = 1; i <= 12; ++i)
    ring.push(i * i);
  smoke_line("ring", ring.reduce([](long long a, long long b) { return a + b; },
                                 0LL));
#if defined(SMOKE_EXCEPTIONS)
  int caught = 0;
  try {
    dive(6);
  } catch (const Error &e) {
    caught = e.code;
  }
  smoke_line("caught", caught);
  smoke_line("destroyed", destroyed);
#endif
  return 0;
}
SMOKE_ENTRY

#if !defined(SMOKE_HOSTED)
// What the C++ runtime would provide: virtual destructors name operator
// delete, abstract classes name __cxa_pure_virtual.
void operator delete(void *) noexcept {}
void operator delete(void *, __SIZE_TYPE__) noexcept {}
extern "C" void __cxa_pure_virtual() {
  for (;;) {
  }
}
#endif
