/* This generated file is for internal use. Do not include it from headers. */

#ifdef CLANG_CONFIG_H
#error config.h can only be included once
#else
#define CLANG_CONFIG_H

/* Bug report URL. */
#define BUG_REPORT_URL "https://github.com/maj113/zap/issues/"

/* Define if we have sys/resource.h (rlimits) */
/* #undef CLANG_HAVE_RLIMITS */

/* Define if we have dlfcn.h */
/* #undef CLANG_HAVE_DLFCN_H */

/* Define if dladdr() is available on this platform. */
/* #undef CLANG_HAVE_DLADDR */

/* Linker version detected at compile time. */
/* #undef HOST_LINK_VERSION */

/* pass --build-id to ld */
/* #undef ENABLE_LINKER_BUILD_ID */

/* enable x86 relax relocations by default */
#define ENABLE_X86_RELAX_RELOCATIONS 1

/* Spawn a new process clang.exe for the CC1 tool invocation, when necessary */
#define CLANG_SPAWN_CC1 0

/* Whether to use xcselect to find the macOS SDK */
/* #undef CLANG_USE_XCSELECT */

/* Policy to use for xcselect */
/* #undef CLANG_XCSELECT_HOST_SDK_POLICY */

/* Define if __emutls_get_address is available in the compiler runtime */
#define CLANG_HAVE_EMUTLS_GET_ADDRESS 0

#endif
