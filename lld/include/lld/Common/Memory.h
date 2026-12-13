//===- Memory.h -------------------------------------------------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// This file defines arena allocators.
//
// Almost all large objects, such as files, sections or symbols, are
// used for the entire lifetime of the linker once they are created.
// This usage characteristic makes arena allocator an attractive choice
// where the entire linker is one arena. With an arena, newly created
// objects belong to the arena and freed all at once when everything is done.
// Arena allocators are efficient and easy to understand.
// Most objects are allocated using the arena allocators defined by this file.
//
//===----------------------------------------------------------------------===//

#ifndef LLD_COMMON_MEMORY_H
#define LLD_COMMON_MEMORY_H

#include "llvm/Support/Allocator.h"

namespace lld {
// The link's arena (CommonLinkerContext::bAlloc).
llvm::BumpPtrAllocator &linkAllocator();

// Creates an instance of T in the link's arena. Nothing frees it or runs its
// destructor: the arena lives as long as the process.
template <typename T, typename... U> T *make(U &&... args) {
  return new (linkAllocator().Allocate(sizeof(T), alignof(T)))
      T(std::forward<U>(args)...);
}

// The arena of the calling thread, for code like parallel input section
// initialization. Its allocations outlive the parallelForEach that makes
// them: the threads allocating them are not destroyed before the process
// exits.
inline llvm::BumpPtrAllocator &threadLocalAlloc() {
  thread_local llvm::BumpPtrAllocator alloc;
  return alloc;
}

template <typename T, typename... U> T *makeThreadLocal(U &&...args) {
  return new (threadLocalAlloc().Allocate(sizeof(T), alignof(T)))
      T(std::forward<U>(args)...);
}

template <typename T> T *makeThreadLocalN(size_t n) {
  return new (threadLocalAlloc().Allocate(n * sizeof(T), alignof(T))) T[n];
}

} // namespace lld

#endif
