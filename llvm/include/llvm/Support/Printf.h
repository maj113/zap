//===- Printf.h - Zap's own printf formatting -------------------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef LLVM_SUPPORT_PRINTF_H
#define LLVM_SUPPORT_PRINTF_H

#include <cstdarg>
#include <cstddef>

namespace llvm {

/// Formats \p Format with \p Args as the Universal C runtime's printf does,
/// storing up to \p Size characters of the text in \p Buffer (without a
/// terminator). Returns the text's full length, or -1 for a wide character
/// the C locale has no byte for.
int formatPrintf(char *Buffer, size_t Size, const char *Format, va_list Args);

/// As the C library's vsnprintf and snprintf: at most \p Size - 1 characters
/// and a terminator (if \p Size isn't 0); returns the full length, or -1.
int formatToBufferV(char *Buffer, size_t Size, const char *Format,
                    va_list Args);
__attribute__((format(printf, 3, 4))) int
formatToBuffer(char *Buffer, size_t Size, const char *Format, ...);

} // namespace llvm

#endif
