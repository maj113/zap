//===-- llvm/Support/DataTypes.h - Define fixed size types ------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// The fixed-width integer types (llvm/Support/Freestanding.h) and ssize_t,
// without the C library's headers. The C API has its own llvm-c/DataTypes.h.
//
//===----------------------------------------------------------------------===//

#ifndef LLVM_SUPPORT_DATATYPES_H
#define LLVM_SUPPORT_DATATYPES_H

#include "llvm/Support/Freestanding.h"

/// The signed size type that POSIX's <sys/types.h> declares, the same type.
typedef __PTRDIFF_TYPE__ ssize_t;

#endif // LLVM_SUPPORT_DATATYPES_H
