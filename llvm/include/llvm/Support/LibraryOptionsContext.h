//===----------------------------------------------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef LLVM_SUPPORT_LIBRARYOPTIONSCONTEXT_H
#define LLVM_SUPPORT_LIBRARYOPTIONSCONTEXT_H

namespace llvm {
namespace cl {

// The library options of one compilation context, such as an LLVMContext.
// Nothing sets library options: an options struct's members are constants of
// their defaults (see llvm/Option/LibraryOptions.td).
class LibraryOptionsContext {
public:
  // T's values.
  template <typename T> const T &get() const { return get<T>(nullptr); }

  // T's values, whatever context C is.
  template <typename T> static const T &get(const LibraryOptionsContext *) {
    static constexpr T Values{};
    return Values;
  }
};

} // namespace cl
} // namespace llvm

#endif // LLVM_SUPPORT_LIBRARYOPTIONSCONTEXT_H
