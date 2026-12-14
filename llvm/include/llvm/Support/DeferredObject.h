//===- llvm/Support/DeferredObject.h - Object built on demand ---*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
///
/// \file
/// DeferredObject<T>: in-place storage for a T that only some paths construct,
/// typically a scope guard entered under a condition. emplace() constructs it,
/// reset() destroys it early, and the destructor destroys it if it is still
/// alive. Nothing is allocated.
///
//===----------------------------------------------------------------------===//

#ifndef LLVM_SUPPORT_DEFERREDOBJECT_H
#define LLVM_SUPPORT_DEFERREDOBJECT_H

#include "llvm/Support/Freestanding.h"

namespace llvm {

template <typename T> class DeferredObject {
  alignas(T) unsigned char Storage[sizeof(T)];
  bool Alive = false;

public:
  DeferredObject() = default;
  DeferredObject(const DeferredObject &) = delete;
  DeferredObject &operator=(const DeferredObject &) = delete;
  ~DeferredObject() { reset(); }

  /// Constructs the object, destroying the previous one first.
  template <typename... Args> T &emplace(Args &&...A) {
    reset();
    T *Object = ::new ((void *)Storage, PlacementNew)
        T(static_cast<Args &&>(A)...);
    Alive = true;
    return *Object;
  }

  /// Destroys the object if it is alive.
  void reset() {
    if (Alive) {
      get().~T();
      Alive = false;
    }
  }

  explicit operator bool() const { return Alive; }

  T &get() {
    assert(Alive && "no object");
    return *reinterpret_cast<T *>(Storage);
  }
  const T &get() const {
    assert(Alive && "no object");
    return *reinterpret_cast<const T *>(Storage);
  }
  T &operator*() { return get(); }
  const T &operator*() const { return get(); }
  T *operator->() { return &get(); }
  const T *operator->() const { return &get(); }
};

} // namespace llvm

#endif // LLVM_SUPPORT_DEFERREDOBJECT_H
