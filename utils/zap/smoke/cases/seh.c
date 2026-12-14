/* Windows structured exception handling: __try/__except with a filter,
   __finally, and an exception raised in a callee. */
#include "smoke.h"
#include <windows.h>

static int finally_ran;

__attribute__((noinline)) static void raise_it(DWORD code) {
  RaiseException(code, 0, 0, 0);
}

static int filter(DWORD code) {
  return code == 0xE0001234 ? EXCEPTION_EXECUTE_HANDLER
                            : EXCEPTION_CONTINUE_SEARCH;
}

__attribute__((noinline)) static int guarded(void) {
  int r = 1;
  __try {
    __try {
      raise_it(0xE0001234);
      r = 2;
    } __finally {
      finally_ran = 1;
    }
  } __except (filter(GetExceptionCode())) {
    r = 3;
  }
  return r;
}

SMOKE_MAIN() {
  smoke_line("result", guarded());
  smoke_line("finally", finally_ran);
  return 0;
}
SMOKE_ENTRY
