#pragma once

// The build tool compiles with -nostdinc, without any SDK or compiler header:
// the headers in zap/sys (C library names in sys/libc) and core/win32_*.hpp
// declare the Windows SDK and compiler symbols it uses, exactly as those
// headers declare them, so the generated code is the same.
//
// ZAP_SDK_INCLUDES (a unit that checks them against the SDK): each of these
// headers first includes the SDK headers it mirrors. Its functions, typedefs
// and macros then redeclare the SDK's, which the compiler checks, and its type
// definitions move into zap_sdk_mirror, where static_asserts can compare them
// with the SDK's.
//
// Type blocks hold nameless unions and structs, as the SDK headers do.
#if defined(ZAP_SDK_INCLUDES)
#define ZAP_SYS_TYPES_BEGIN namespace zap_sdk_mirror {
#define ZAP_SYS_TYPES_END }
#else
#define ZAP_SYS_TYPES_BEGIN
#define ZAP_SYS_TYPES_END
#endif

// A COM vtable slot the tool never calls; the conformance asserts check that it
// sits where the SDK's method of that name does.
#define ZAP_COM_UNUSED(name) virtual void __stdcall unused_##name() = 0
