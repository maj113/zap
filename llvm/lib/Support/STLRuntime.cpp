//===- STLRuntime.cpp - What the Microsoft STL's library gave Zap ---------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// Zap's own definitions of what the Microsoft STL's headers call into its
// library (msvcprt/libcpmt), so Zap's images link no C runtime (ZAP.md), as
// the STL's sources implement them (Apache-2.0 WITH LLVM-exception):
// std::nothrow, the raise handler and the errors (fatal with exceptions off).
//
//===----------------------------------------------------------------------===//

#include "llvm/Support/ErrorHandling.h"
#include <new>

const std::nothrow_t std::nothrow{};
std::_Prhand std::_Raise_handler = nullptr;

namespace std {
[[noreturn]] void __cdecl _Xbad_alloc() {
  llvm::report_bad_alloc_error("Allocation failed");
}
[[noreturn]] void __cdecl _Xbad_function_call() {
  llvm::report_fatal_error("bad function call");
}
[[noreturn]] void __cdecl _Xinvalid_argument(const char *Message) {
  llvm::report_fatal_error(Message);
}
[[noreturn]] void __cdecl _Xlength_error(const char *Message) {
  llvm::report_fatal_error(Message);
}
[[noreturn]] void __cdecl _Xout_of_range(const char *Message) {
  llvm::report_fatal_error(Message);
}
[[noreturn]] void __cdecl _Xruntime_error(const char *Message) {
  llvm::report_fatal_error(Message);
}
} // namespace std
