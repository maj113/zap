//===- llvm/Support/TextInterner.h - Interned strings -----------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
///
/// \file
/// TextInterner: a string table. Each distinct string is copied once into an
/// arena and gets a dense 32-bit id in first-seen order; equal strings get
/// the same id and the same view. Ids index side arrays and compare in one
/// instruction. (For strings that only need to outlive their source, without
/// deduplication, Arena::copy is enough.)
///
//===----------------------------------------------------------------------===//

#ifndef LLVM_SUPPORT_TEXTINTERNER_H
#define LLVM_SUPPORT_TEXTINTERNER_H

#include "llvm/ADT/DenseMap.h"
#include "llvm/ADT/StringRef.h"
#include "llvm/Support/Arena.h"
#include "llvm/Support/StableArray.h"
#include <cstdint>

namespace llvm {

class TextInterner {
  Arena Text;
  StableArray<StringRef> Views;
  DenseMap<StringRef, uint32_t> Ids;

public:
  /// The id of \p S, which is copied in when it is new (ids count from 0 in
  /// first-seen order).
  uint32_t intern(StringRef S) {
    auto Found = Ids.find(S);
    if (Found != Ids.end())
      return Found->second;
    uint32_t Id = Views.size();
    Ids.try_emplace(Views.push_back(Text.copy(S)), Id);
    return Id;
  }

  /// The id of \p S if it was interned.
  const uint32_t *lookup(StringRef S) const {
    auto Found = Ids.find(S);
    return Found == Ids.end() ? nullptr : &Found->second;
  }

  /// The interned string of \p Id, null-terminated.
  StringRef text(uint32_t Id) const { return Views[Id]; }

  /// The number of distinct strings.
  uint32_t size() const { return Views.size(); }
};

} // namespace llvm

#endif // LLVM_SUPPORT_TEXTINTERNER_H
