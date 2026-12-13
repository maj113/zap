//===--- Printable.h - Print function helpers -------------------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
//  This file defines the Printable struct.
//
//===----------------------------------------------------------------------===//

#ifndef LLVM_SUPPORT_PRINTABLE_H
#define LLVM_SUPPORT_PRINTABLE_H

#include "llvm/Support/type_traits.h"

namespace llvm {

class raw_ostream;

/// A copyable callable taking a raw_ostream &, as std::function<void(raw_ostream&)>.
/// This class is useful to construct print helpers for raw_ostream.
///
/// Example:
///     Printable printRegister(unsigned Register) {
///       return Printable([Register](raw_ostream &OS) {
///         OS << getRegisterName(Register);
///       });
///     }
///     ... OS << printRegister(Register); ...
///
/// Implementation note: Ideally this would just be a typedef, but doing so
/// leads to operator << being ambiguous as function has matching constructors
/// in some STL versions. I have seen the problem on gcc 4.6 libstdc++ and
/// microsoft STL.
class Printable {
  struct Callable {
    virtual ~Callable() = default;
    virtual Callable *clone() const = 0;
    virtual void call(raw_ostream &OS) const = 0;
  };
  template <typename F> struct CallableOf final : Callable {
    mutable F Fn;
    explicit CallableOf(const F &Fn) : Fn(Fn) {}
    explicit CallableOf(F &&Fn) : Fn(static_cast<F &&>(Fn)) {}
    Callable *clone() const override { return new CallableOf(Fn); }
    void call(raw_ostream &OS) const override { Fn(OS); }
  };

  Callable *Impl;

public:
  template <typename F, typename Fn = remove_cvref_t<F>,
            typename = enable_if_t<!is_same_v<Fn, Printable>>,
            typename = decltype(declval<Fn &>()(declval<raw_ostream &>()))>
  Printable(F &&Print) : Impl(new CallableOf<Fn>(static_cast<F &&>(Print))) {}
  Printable(const Printable &Other)
      : Impl(Other.Impl ? Other.Impl->clone() : nullptr) {}
  Printable(Printable &&Other) : Impl(Other.Impl) { Other.Impl = nullptr; }
  Printable &operator=(const Printable &Other) {
    if (this != &Other) {
      Callable *Copy = Other.Impl ? Other.Impl->clone() : nullptr;
      delete Impl;
      Impl = Copy;
    }
    return *this;
  }
  Printable &operator=(Printable &&Other) {
    if (this != &Other) {
      delete Impl;
      Impl = Other.Impl;
      Other.Impl = nullptr;
    }
    return *this;
  }
  ~Printable() { delete Impl; }

  void Print(raw_ostream &OS) const { Impl->call(OS); }
};

inline raw_ostream &operator<<(raw_ostream &OS, const Printable &P) {
  P.Print(OS);
  return OS;
}

} // namespace llvm

#endif
