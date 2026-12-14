/* Uses lib.c's exported functions and data. */
#include "smoke.h"
#if defined(_WIN32) && defined(SMOKE_SHARED)
#define IMPORT __declspec(dllimport)
#else
#define IMPORT
#endif

IMPORT extern int lib_counter;
IMPORT int lib_scale(int v);
IMPORT int lib_twist(int v);

SMOKE_MAIN() {
  int a = lib_scale(3);
  int b = lib_twist(9);
  smoke_line("scale", a);
  smoke_line("twist", b);
  smoke_line("counter", lib_counter);
  return 0;
}
SMOKE_ENTRY
