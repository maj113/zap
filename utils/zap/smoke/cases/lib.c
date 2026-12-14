/* A library: exported functions and data, used by libmain.c from a shared
   library (DLL, .so, .dylib) or a static archive. */
#if defined(_WIN32) && defined(SMOKE_SHARED)
#define EXPORT __declspec(dllexport)
#else
#define EXPORT __attribute__((visibility("default")))
#endif

EXPORT int lib_counter = 100;

EXPORT int lib_scale(int v) { return v * 7 + lib_counter++; }

static int helper(int v) { return v ^ 0x55; }

EXPORT int lib_twist(int v) { return helper(v) + lib_scale(v); }
