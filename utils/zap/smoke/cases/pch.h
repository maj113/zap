// The precompiled header of the pch case (built with -x c++-header, read with
// -include-pch): declarations in the forms a precompiled header writes
// abbreviated, which a user must read back whole.
#ifndef SMOKE_PCH_H
#define SMOKE_PCH_H
#include "smoke.h"

namespace smoke_pch {
inline int twice(int x) { return 2 * x; }
struct Pair {
  int a, b;
  int sum() const { return a + b; }
};
template <typename T, typename U = T> struct Holder {
  T t;
  U u;
  T first() const { return t; }
};
template <typename T> T add(T a, T b) { return a + b; }
enum Color { Red = 3, Green = 5 };
typedef long long Wide;
} // namespace smoke_pch

// Using-declarations at namespace scope and in a class.
using smoke_pch::add;
using smoke_pch::Pair;
using smoke_pch::twice;

struct Base {
  int v;
  explicit Base(int x) : v(x) {}
  int get() const { return v; }
};
struct Derived : Base {
  using Base::Base;
  using Base::get;
};

inline smoke_pch::Wide in_header() { return add(twice(4), Pair{1, 2}.sum()); }
#endif
