/* C11 atomics and the __atomic builtins, with explicit memory orders. */
#include "smoke.h"
#include <stdatomic.h>

static _Atomic long long counter;
static _Atomic int flag;
static long long plain;

SMOKE_MAIN() {
  for (int i = 0; i < 100; ++i)
    atomic_fetch_add_explicit(&counter, i, memory_order_relaxed);
  long long expected = 4950;
  int ok = atomic_compare_exchange_strong(&counter, &expected, 1);
  atomic_store_explicit(&flag, 7, memory_order_release);
  int f = atomic_load_explicit(&flag, memory_order_acquire);
  atomic_thread_fence(memory_order_seq_cst);
  __atomic_fetch_or(&plain, 0x50, __ATOMIC_SEQ_CST);
  long long old = __atomic_exchange_n(&plain, 3, __ATOMIC_ACQ_REL);
  smoke_line("cas", ok);
  smoke_line("counter", atomic_load(&counter));
  smoke_line("flag", f);
  smoke_line("old", old);
  smoke_line("plain", __atomic_load_n(&plain, __ATOMIC_RELAXED));
  return 0;
}
SMOKE_ENTRY
