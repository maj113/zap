//===- Arena.cpp - Bump arena on reserved pages ---------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "llvm/Support/Arena.h"
#include "llvm/Support/ErrorHandling.h"
#include "llvm/Support/Pages.h"

using namespace llvm;

static size_t alignUp(size_t Value, size_t Alignment) {
  return (Value + Alignment - 1) & ~(Alignment - 1);
}

void *Arena::commitAndPlace(char *StartAddress, size_t Bytes) {
  if (!Base) {
    // Nothing was allocated (StartAddress is null): the page-aligned base
    // meets every alignment up to a page.
    Reserved = alignUp(Reserved, pages::PageSize);
    Cur = Limit = Base = static_cast<char *>(pages::reserve(Reserved));
  }
  size_t Start = StartAddress ? StartAddress - Base : 0;
  size_t Committed = Limit - Base;
  size_t End = Start + Bytes;
  if (End > Reserved)
    report_bad_alloc_error("Arena reservation exhausted");
  // A quarter more than committed, at least a step: a growing arena makes
  // few commit calls; the pages are charged only when touched.
  size_t Target = alignUp(End > Committed + Committed / 4 ? End
                                                          : Committed + Committed / 4,
                          CommitStep);
  if (Target > Reserved)
    Target = Reserved;
  pages::commit(Limit, Target - Committed);
  Limit = Base + Target;
  Cur = Base + End;
  return Base + Start;
}

void Arena::trim(size_t Mark) {
  rewind(Mark);
  char *Keep = Base + alignUp(Mark, pages::PageSize);
  if (Keep < Limit) {
    pages::decommit(Keep, Limit - Keep);
    Limit = Keep;
  }
}

void Arena::release() {
  if (Base)
    pages::release(Base, Reserved);
  Cur = Limit = Base = nullptr;
}
