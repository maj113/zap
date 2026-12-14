// A C++ user of a precompiled header: pch.h, built into a PCH and read with
// -include-pch, must read back as it was written.
#include "pch.h"

extern "C" SMOKE_MAIN() {
  smoke_line("twice", twice(21));
  smoke_line("pair", Pair{4, 5}.sum());
  smoke_pch::Holder<int> h{7, 8};
  smoke_pch::Holder<long long, int> g{9, 10};
  smoke_line("holder", h.first() * 100 + g.first());
  smoke_line("add", add(40, 2));
  Derived d(13);
  smoke_line("derived", d.get());
  smoke_line("enum", smoke_pch::Red + smoke_pch::Green);
  smoke_line("header", in_header());
  return 0;
}
SMOKE_ENTRY
