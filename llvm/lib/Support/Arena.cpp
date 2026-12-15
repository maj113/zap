//===- Arena.cpp - Bump arena on reserved pages ---------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "llvm/Support/Arena.h"
#include "llvm/Support/ErrorHandling.h"
#include "llvm/Support/Job.h"
#include "llvm/Support/Pages.h"

using namespace llvm;

static size_t alignUp(size_t Value, size_t Alignment) {
  return (Value + Alignment - 1) & ~(Alignment - 1);
}

// The reservations of arenas released during a job, decommitted, for the next
// arenas of the same size. A process that runs many jobs makes and drops the
// same arenas in each, and releasing tens of gigabytes of address space costs
// ten times what decommitting the pages in use does. A parked reservation
// holds no memory, and its pages read as zeros once committed again, as a new
// reservation's do. A process that runs one job (no job context) releases.
namespace {
struct SpareReservation {
  char *Base;
  size_t Bytes;
};
constexpr unsigned MaxSpares = 32;
SpareReservation Spares[MaxSpares];
unsigned NumSpares;
bool SparesLocked; // The jobs' threads take and park concurrently.

void lockSpares() {
  while (__atomic_test_and_set(&SparesLocked, __ATOMIC_ACQUIRE))
    while (__atomic_load_n(&SparesLocked, __ATOMIC_RELAXED))
      ;
}
void unlockSpares() { __atomic_clear(&SparesLocked, __ATOMIC_RELEASE); }

// A parked reservation of Bytes, or null.
char *takeSpare(size_t Bytes) {
  if (!__atomic_load_n(&NumSpares, __ATOMIC_RELAXED))
    return nullptr;
  char *Base = nullptr;
  lockSpares();
  unsigned N = NumSpares;
  for (unsigned I = N; I--;)
    if (Spares[I].Bytes == Bytes) {
      Base = Spares[I].Base;
      Spares[I] = Spares[N - 1];
      __atomic_store_n(&NumSpares, N - 1, __ATOMIC_RELAXED);
      break;
    }
  unlockSpares();
  return Base;
}

// Parks the decommitted reservation at Base, unless MaxSpares are parked.
bool parkSpare(char *Base, size_t Bytes) {
  lockSpares();
  unsigned N = NumSpares;
  bool Parked = N < MaxSpares;
  if (Parked) {
    Spares[N] = {Base, Bytes};
    __atomic_store_n(&NumSpares, N + 1, __ATOMIC_RELAXED);
  }
  unlockSpares();
  return Parked;
}
} // namespace

void *Arena::commitAndPlace(char *StartAddress, size_t Bytes) {
  if (!Base) {
    // Nothing was allocated (StartAddress is null): the page-aligned base
    // meets every alignment up to a page.
    Reserved = alignUp(Reserved, pages::PageSize);
    Base = takeSpare(Reserved);
    // Under an address-space limit (ulimit -v) a sixteenth of it at most, so
    // that the heap and the other arenas fit too, and less while the system
    // refuses, down to what the first allocation needs.
    size_t Least = alignUp(Bytes, pages::PageSize);
    size_t Share = pages::addressSpaceLimit() / 16;
    if (!Base && Reserved > Share)
      Reserved = alignUp(Share > Least ? Share : Least, pages::PageSize);
    while (!Base && !(Base = static_cast<char *>(pages::tryReserve(Reserved))))
      if (Reserved / 2 < Least)
        report_bad_alloc_error("Cannot reserve address space");
      else
        Reserved = alignUp(Reserved / 2, pages::PageSize);
    Cur = Limit = Base;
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
  if (!Base)
    return;
  bool Parked = false;
  if (sys::currentJob() &&
      __atomic_load_n(&NumSpares, __ATOMIC_RELAXED) < MaxSpares) {
    if (Limit != Base)
      pages::decommit(Base, Limit - Base);
    Parked = parkSpare(Base, Reserved);
  }
  if (!Parked)
    pages::release(Base, Reserved);
  Cur = Limit = Base = nullptr;
}
