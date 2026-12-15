#ifndef CONFIG_H
#define CONFIG_H

// Include this header only under the llvm source tree.
// This is a private header.

/* Exported configuration */
#include "llvm/Config/llvm-config.h"

/* Bug report URL. */
#define BUG_REPORT_URL "https://github.com/maj113/zap/issues/"

/* Define to 1 to prefer forward slashes on Windows, and to 0 prefer
   backslashes. */
#define LLVM_WINDOWS_PREFER_FORWARD_SLASH 0

/* llvm-pe: define to 1 if LLVM is built without unwind tables, and to 0
   otherwise (the rules' --option debuginfo defines it 0). */
#ifndef LLVM_PE_NO_UNWIND_TABLES
#define LLVM_PE_NO_UNWIND_TABLES 1
#endif

/* Define to 1 if you have the declaration of `strerror_s', and to 0 if you
   don't. */
#define HAVE_DECL_STRERROR_S 1

/* Define to 1 if you have the `strerror_r' function. */
/* #undef HAVE_STRERROR_R */

/* Define to 1 if you have the <unistd.h> header file. */
/* #undef HAVE_UNISTD_H */

/* Define to the full name of this package. */
#define PACKAGE_NAME "LLVM"

/* Define to the version of this package. */
#define PACKAGE_VERSION "24.0.0git"

#endif
