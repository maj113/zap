/* Thread-local storage: initialized and zero-initialized variables, their
   addresses, and (Windows) a second thread's copy. */
#include "smoke.h"
#if defined(SMOKE_HOSTED)
#include <windows.h>
#endif

static _Thread_local int counter = 5;
_Thread_local long long zeroed;
_Thread_local int arr[4] = {1, 2, 3, 4};

__attribute__((noinline)) int *counter_addr(void) { return &counter; }

#if defined(SMOKE_HOSTED)
static DWORD WINAPI worker(void *arg) {
  counter += (int)(size_t)arg;
  return (DWORD)(counter + arr[3]);
}
#endif

SMOKE_MAIN() {
  *counter_addr() += 2;
  zeroed += counter;
  arr[1] += 40;
  long long thread_value = -1;
#if defined(SMOKE_HOSTED)
  HANDLE h = CreateThread(0, 0, worker, (void *)10, 0, 0);
  WaitForSingleObject(h, INFINITE);
  DWORD code;
  GetExitCodeThread(h, &code);
  CloseHandle(h);
  thread_value = code;
#endif
  smoke_line("counter", counter);
  smoke_line("zeroed", zeroed);
  smoke_line("arr", arr[0] + arr[1] + arr[2] + arr[3]);
  smoke_line("thread", thread_value);
  return 0;
}
SMOKE_ENTRY
