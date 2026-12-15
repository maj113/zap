//===- llvm/Support/ZapAlloc.h - Zap's heap ---------------------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
///
/// \file
/// ZapAlloc, the heap of Zap's images: malloc, calloc, realloc, aligned_alloc
/// and free (ZapAlloc.cpp), which the global operator new and delete use
/// (Runtime.cpp). An instrumented Linux build keeps the C library's.
///
//===----------------------------------------------------------------------===//

#ifndef LLVM_SUPPORT_ZAPALLOC_H
#define LLVM_SUPPORT_ZAPALLOC_H

namespace llvm {
namespace zapalloc {

/// The calling thread is ending: its heap, with the blocks it still holds,
/// goes to the next thread that starts to allocate. Windows calls it from the
/// image's TLS callback (Startup.cpp), Linux from the thread's end
/// (LinuxThreads.cpp), after the thread_local destructors.
void threadExit();

} // namespace zapalloc
} // namespace llvm

#endif // LLVM_SUPPORT_ZAPALLOC_H
