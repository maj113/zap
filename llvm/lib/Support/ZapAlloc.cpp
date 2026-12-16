//===- ZapAlloc.cpp - Zap's heap ------------------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// ZapAlloc: malloc, calloc, realloc, aligned_alloc and free of Zap's images.
// A compile or a link allocates many small blocks (most of 256 bytes or less)
// from one thread, frees most of them soon (half within 256 allocations) and
// the rest at the end of a phase or not at all, and runs a few threads (lld's
// parallel loops, LTO's code generation) that allocate for themselves and free
// some of each other's blocks (4% of the frees in a full-LTO link). So:
// - The heap is one reservation of 64 KiB units, committed in chunks as the
//   threads take them, with a table of the units (Span) beside it: a block's
//   unit is its address minus the base, shifted.
// - Blocks of up to 32 KiB come in 104 size classes: steps of 16 bytes up to
//   1 KiB, then eight per doubling, so a block is at most 12.5% larger than
//   asked. A span is a unit of one class with its own list of free blocks.
// - Each thread has a heap: per class, a list of free blocks, the span they
//   come from (its current span), the part of a new span not handed out yet
//   and its other spans with free blocks. malloc takes the first block of
//   the heap's list (two loads), else the next block of the new span's rest:
//   a page is first touched by the caller's use, and the rest of the span
//   stays untouched. When both run out, the current span is full and the
//   heap takes a span with free blocks, or a new one. free puts a block of a
//   current span back on its heap's list (the next malloc of the class gets
//   a block in the caches), any other block of the calling thread on its
//   span's list, and counts it, so that the span's last free finds it empty.
//   Another thread's free pushes the block on the owner's list of remote
//   frees (one atomic compare-exchange), which the owner takes back in its
//   slow path.
// - A span whose blocks are all free goes back to the heap's pool of empty
//   units, which every class takes from; beyond a few units it goes to the
//   process's pool, which decommits units beyond a limit, a batch at a time
//   and contiguous units together. A thread that ends leaves its heap, with
//   its blocks and spans, to the next thread.
// - A larger block of up to 4 MiB is a run of whole units of the region,
//   freed runs are kept for the next requests of their size up to a limit,
//   and beyond it their units go to the process's pool. Each map or unmap of
//   the address space stalls the page faults of the process's other threads
//   (a full-LTO link maps and unmaps thousands of such blocks), so these
//   blocks stay in the region.
// - A block above 4 MiB is a mapping of its own (pages::tryMap), found
//   through a table by its address; a few freed ones are kept for the next
//   requests of their size.
// The heap reserves its address space at the first allocation; nothing runs
// before main.
//
//===----------------------------------------------------------------------===//

#include "llvm/Support/ZapAlloc.h"
#include "llvm/Support/Compiler.h"
#include "llvm/Support/Pages.h"
#include <cstddef>
#include <cstdint>
#ifndef _WIN32
#include "LinuxSyscalls.h"
#endif

#ifdef _WIN32
extern "C" __declspec(dllimport) void __stdcall AcquireSRWLockExclusive(void **);
extern "C" __declspec(dllimport) void __stdcall ReleaseSRWLockExclusive(void **);
extern "C" __declspec(dllimport) int __stdcall QueryPerformanceCounter(
    int64_t *);
extern "C" __declspec(dllimport) unsigned long __stdcall GetCurrentProcessId();
#endif

namespace llvm {
namespace zapalloc {
namespace {

constexpr unsigned UnitShift = 16;
constexpr size_t UnitSize = size_t(1) << UnitShift;
constexpr size_t SmallLimit = 32768;
constexpr unsigned NumClasses = 104;
constexpr size_t PageSize = pages::PageSize;
// The alignment of a new mapping: Windows reserves in steps of 64 KiB.
#ifdef _WIN32
constexpr size_t MapAlignment = 65536;
#else
constexpr size_t MapAlignment = PageSize;
#endif

constexpr uint32_t sizeOfClass(unsigned Class) {
  if (Class < 64)
    return 16 * (Class + 1);
  unsigned Log = 10 + (Class - 64) / 8, Step = (Class - 64) % 8;
  return (1u << Log) + (Step + 1) * (1u << (Log - 3));
}

struct ClassTable {
  uint32_t Size[NumClasses];
  constexpr ClassTable() : Size() {
    for (unsigned Class = 0; Class < NumClasses; ++Class)
      Size[Class] = sizeOfClass(Class);
  }
};
constexpr ClassTable Classes;
static_assert(sizeOfClass(NumClasses - 1) == SmallLimit, "the last class");

/// The class of a block of 1 to SmallLimit bytes.
LLVM_ATTRIBUTE_ALWAYS_INLINE unsigned classOf(size_t Bytes) {
  size_t Last = Bytes - 1;
  if (Last < 1024)
    return unsigned(Last >> 4);
  unsigned Log = 63 - unsigned(__builtin_clzll(Last));
  return 64 + (Log - 10) * 8 + unsigned((Last >> (Log - 3)) & 7);
}

size_t alignUp(size_t Value, size_t Alignment) {
  return (Value + Alignment - 1) & ~(Alignment - 1);
}

/// The heap's locks guard its slow paths (a chunk, a pool, a run, a large
/// block) and are held briefly, but a full-LTO link's threads meet on them:
/// a waiter sleeps in the system (an SRW lock, a futex) instead of spinning.
struct Lock {
#ifdef _WIN32
  void *SRW;
  void lock() { AcquireSRWLockExclusive(&SRW); }
  void unlock() { ReleaseSRWLockExclusive(&SRW); }
#else
  // Drepper's futex word: 0 free, 1 held, 2 held with (possible) waiters.
  uint32_t Word;
  void lock() {
    uint32_t Seen = 0;
    if (__atomic_compare_exchange_n(&Word, &Seen, 1, false, __ATOMIC_ACQUIRE,
                                    __ATOMIC_RELAXED))
      return;
    if (Seen != 2)
      Seen = __atomic_exchange_n(&Word, 2, __ATOMIC_ACQUIRE);
    while (Seen) {
      linux::sysFutexWait(&Word, 2);
      Seen = __atomic_exchange_n(&Word, 2, __ATOMIC_ACQUIRE);
    }
  }
  void unlock() {
    if (__atomic_exchange_n(&Word, 0, __ATOMIC_RELEASE) == 2)
      linux::sysFutexWake(&Word, 1);
  }
#endif
};

struct Heap;

enum SpanState : uint8_t {
  SpanUnused,  // Never used, or in a pool.
  SpanCurrent, // The span its heap allocates its class from.
  SpanPartial, // On its heap's list of spans with free blocks.
  SpanFull,    // Every block handed out.
  SpanMeta,    // Holds heaps.
  SpanRun,     // The first unit of a large block; Carved holds its units.
};

/// One per unit of the heap's reservation, a cache line each.
struct alignas(64) Span {
  void *Free;         // Blocks the owner's thread freed, not taken back yet.
  Heap *Owner;        // Null for a unit in a pool.
  uint32_t FreeCount; // The blocks on Free.
  uint32_t Notify;    // The FreeCount at which a free calls spanFreed.
  uint32_t Carved;    // The blocks of a span; the units of a run.
  uint8_t State;      // SpanState.
  uint8_t Class;
  bool Decommitted;
  Span *Next;         // In the heap's partial list of the class, or a pool.
  Span *Prev;
};

/// A thread's heap.
struct Heap {
  void *Free[NumClasses];    // Free blocks of the current spans.
  char *Fresh[NumClasses];   // A new current span's blocks not handed out:
  char *FreshEnd[NumClasses]; // [Fresh, FreshEnd).
  Span *Current[NumClasses];
  Span *Partial[NumClasses];
  void *Remote;     // Blocks other threads freed, a stack.
  Span *Pool;       // Empty units, committed.
  unsigned PoolCount;
  unsigned Chunks;  // Chunks taken from the reservation.
  size_t ChunkNext; // Units taken, not used yet: [ChunkNext, ChunkEnd).
  size_t ChunkEnd;
  Heap *NextOrphan;
  constexpr explicit Heap(Span *Empty)
      : Free(), Fresh(), FreshEnd(), Current(), Partial(), Remote(), Pool(),
        PoolCount(), Chunks(), ChunkNext(), ChunkEnd(), NextOrphan() {
    for (Span *&S : Current)
      S = Empty;
  }
};

/// The current span of a heap's classes before their first block.
Span EmptySpan;
/// The heap of a thread that has not allocated: its first allocation finds
/// no block and starts the thread's own heap.
[[clang::require_constant_initialization]] Heap EmptyHeap(&EmptySpan);

#ifdef _WIN32
thread_local Heap *ThreadHeap = &EmptyHeap;
#else
thread_local Heap *ThreadHeap
    __attribute__((tls_model("initial-exec"))) = &EmptyHeap;
#endif

// The reservation, read by every free. Bytes is 0 until the first allocation.
struct {
  char *Base;
  size_t Bytes;
  Span *Spans;
} Region;

// The reservation sizes tried at the start, halving until the system grants
// one: under an address-space limit (ulimit -v) the heap is smaller.
constexpr size_t MaxRegion = size_t(256) << 30;
constexpr size_t MinRegion = size_t(256) << 20;
// Units committed at a time beyond the chunk a heap takes: on Linux a commit
// is an mprotect, which takes the process's mapping lock and stalls the other
// threads' page faults, and committed pages cost nothing until touched; on
// Windows they are charged, so the commits follow the chunks.
#ifdef _WIN32
constexpr size_t CommitStepUnits = 1;
#else
constexpr size_t CommitStepUnits = 1024;
#endif
// Empty units a heap keeps, and the process's pool keeps committed; beyond
// them, the pool decommits a batch of units at a time.
constexpr unsigned HeapPoolLimit = 16;
constexpr unsigned GlobalPoolLimit = 256;
constexpr unsigned DecommitBatch = 32;

Lock RegionLock; // Guards the rest of the reservation's state.
size_t NumUnits;
size_t FreshUnit;      // Units never taken: [FreshUnit, NumUnits).
size_t CommittedUnits; // [0, CommittedUnits) committed.
char *SpansCommitted;  // The end of the committed part of the table.
Span *GlobalPool;      // Empty units, committed.
unsigned GlobalPoolCount;
Span *DecommittedPool; // Empty units, decommitted.
Heap *Orphans;         // Heaps of ended threads.
char *HeapCursor;      // Room for new heaps: [HeapCursor, HeapEnd).
char *HeapEnd;

Span *spanOf(const void *Block) {
  return &Region.Spans[(uintptr_t(Block) - uintptr_t(Region.Base)) >>
                       UnitShift];
}
char *unitAddress(const Span *S) {
  return Region.Base + (size_t(S - Region.Spans) << UnitShift);
}

// Where the region goes: one of 768 places 64 GiB apart in [16 TiB, 64 TiB),
// far from what the system places itself (low on Windows, high on Linux), at
// random as the system would. Where the system puts the first reservation, it
// puts the next ones beside it; behind a large region, the arenas, mappings
// and stacks of a short process land in address space whose page tables it
// must make first (a clang -c of an empty file: 5% more cycles on Windows).
constexpr uintptr_t RegionLow = uintptr_t(16) << 40;
constexpr uintptr_t RegionSlot = uintptr_t(64) << 30;
constexpr uintptr_t RegionSlots =
    ((uintptr_t(64) << 40) - RegionLow) / RegionSlot;
constexpr unsigned RegionTries = 8;

/// A random number for the region's place: the kernel's on Linux; on Windows,
/// as Process::GetRandomNumber, the performance counter, the process id and a
/// stack address, mixed (the system's random numbers are in other DLLs).
uint64_t regionRandom() {
  uint64_t Seed = 0;
#ifdef _WIN32
  int64_t Counter = 0;
  QueryPerformanceCounter(&Counter);
  Seed = uint64_t(Counter) ^ (uint64_t(GetCurrentProcessId()) << 32) ^
         uint64_t(uintptr_t(&Counter));
#else
  if (linux::syscall6(318 /*getrandom*/, reinterpret_cast<long>(&Seed),
                      sizeof(Seed), 1 /*GRND_NONBLOCK*/, 0, 0, 0) != 8)
    Seed = uint64_t(uintptr_t(&Seed));
#endif
  // SplitMix64's finalizer.
  Seed = (Seed ^ (Seed >> 30)) * 0xBF58476D1CE4E5B9ull;
  Seed = (Seed ^ (Seed >> 27)) * 0x94D049BB133111EBull;
  return Seed ^ (Seed >> 31);
}

/// Reserves the region and its table. Under RegionLock.
bool reserveRegion() {
  // Under an address-space limit, half of it at most: the arenas, the large
  // blocks, the stacks and the mapped files need the rest.
  size_t First = MaxRegion, Limit = pages::addressSpaceLimit();
  while (First > MinRegion && First > Limit / 2)
    First /= 2;
  for (size_t Bytes = First; Bytes >= MinRegion; Bytes /= 2) {
    size_t Units = Bytes >> UnitShift;
    size_t TableBytes = alignUp(Units * sizeof(Span), UnitSize);
    // A unit more, to align the first unit to its size.
    size_t Reserve = TableBytes + Bytes + UnitSize;
    char *Base = nullptr;
    uint64_t Random = regionRandom();
    for (unsigned I = 0; !Base && I < RegionTries; ++I, Random >>= 10) {
      uintptr_t Place = RegionLow + Random % RegionSlots * RegionSlot;
      Base = static_cast<char *>(
          pages::tryReserveAt(reinterpret_cast<void *>(Place), Reserve));
    }
    if (!Base)
      Base = static_cast<char *>(pages::tryReserve(Reserve));
    if (!Base)
      continue;
    Region.Spans = reinterpret_cast<Span *>(Base);
    SpansCommitted = Base;
    Region.Base = reinterpret_cast<char *>(
        alignUp(uintptr_t(Base) + TableBytes, UnitSize));
    NumUnits = Units;
    __atomic_store_n(&Region.Bytes, Bytes, __ATOMIC_RELEASE);
    return true;
  }
  return false;
}

/// Commits the units below \p End and their part of the table. Under
/// RegionLock.
bool commitUnits(size_t End) {
  if (End <= CommittedUnits)
    return true;
  size_t Target = End;
  if (Target < CommittedUnits + CommitStepUnits)
    Target = CommittedUnits + CommitStepUnits;
  if (Target > NumUnits)
    Target = NumUnits;
  for (;;) {
    char *TableEnd = reinterpret_cast<char *>(
        alignUp(uintptr_t(Region.Spans + Target), PageSize));
    if ((TableEnd <= SpansCommitted ||
         pages::tryCommit(SpansCommitted, TableEnd - SpansCommitted)) &&
        pages::tryCommit(Region.Base + (CommittedUnits << UnitShift),
                         (Target - CommittedUnits) << UnitShift)) {
      if (TableEnd > SpansCommitted)
        SpansCommitted = TableEnd;
      CommittedUnits = Target;
      return true;
    }
    // Near a memory limit the step may not fit where the units asked do.
    if (Target == End)
      return false;
    Target = End;
  }
}

/// Takes the next chunk of fresh units for \p H: 256 KiB, after four chunks
/// 1 MiB (Windows charges what is committed: a thread that allocates little
/// commits little); 4 MiB on Linux.
bool takeChunk(Heap *H) {
#ifdef _WIN32
  size_t Units = H->Chunks < 4 ? 4 : 16;
#else
  size_t Units = 64;
#endif
  RegionLock.lock();
  if (Units > NumUnits - FreshUnit)
    Units = NumUnits - FreshUnit;
  bool Taken = Units && commitUnits(FreshUnit + Units);
  if (Taken) {
    H->ChunkNext = FreshUnit;
    H->ChunkEnd = FreshUnit += Units;
    ++H->Chunks;
  }
  RegionLock.unlock();
  return Taken;
}

/// Decommits the DecommitBatch units last put in the process's pool, a range
/// of contiguous units at a time, and moves them to the decommitted pool.
/// Takes RegionLock held and returns it held, but releases it meanwhile: a
/// decommit changes the address space, which holds up the other threads'
/// page faults.
void decommitBatch() {
  Span *Batch[DecommitBatch];
  for (Span *&S : Batch) {
    S = GlobalPool;
    GlobalPool = S->Next;
  }
  __atomic_store_n(&GlobalPoolCount, GlobalPoolCount - DecommitBatch,
                   __ATOMIC_RELAXED);
  RegionLock.unlock();
  for (unsigned I = 1; I < DecommitBatch; ++I)
    for (unsigned J = I; J && Batch[J] < Batch[J - 1]; --J) {
      Span *S = Batch[J];
      Batch[J] = Batch[J - 1];
      Batch[J - 1] = S;
    }
  for (unsigned I = 0; I < DecommitBatch;) {
    unsigned End = I + 1;
    while (End < DecommitBatch && Batch[End] == Batch[End - 1] + 1)
      ++End;
    pages::decommit(unitAddress(Batch[I]), size_t(End - I) << UnitShift);
    for (; I < End; ++I) {
      Batch[I]->Decommitted = !pages::DecommitKeepsAccess;
      Batch[I]->Next = I + 1 < DecommitBatch ? Batch[I + 1] : nullptr;
    }
  }
  RegionLock.lock();
  Batch[DecommitBatch - 1]->Next = DecommittedPool;
  DecommittedPool = Batch[0];
}

/// Moves the units of \p List (linked by Next) to the process's pool,
/// decommitting those beyond its limit.
void poolUnits(Span *List) {
  RegionLock.lock();
  while (List) {
    Span *S = List;
    List = S->Next;
    S->Next = GlobalPool;
    GlobalPool = S;
    __atomic_store_n(&GlobalPoolCount, GlobalPoolCount + 1, __ATOMIC_RELAXED);
  }
  while (GlobalPoolCount >= GlobalPoolLimit + DecommitBatch)
    decommitBatch();
  RegionLock.unlock();
}

/// An empty unit for \p H: from its pool, the process's committed pool, its
/// chunk, the decommitted pool, a new chunk.
Span *takeUnit(Heap *H) {
  if (Span *S = H->Pool) {
    H->Pool = S->Next;
    --H->PoolCount;
    return S;
  }
  if (__atomic_load_n(&GlobalPoolCount, __ATOMIC_RELAXED)) {
    RegionLock.lock();
    Span *S = GlobalPool;
    if (S) {
      GlobalPool = S->Next;
      __atomic_store_n(&GlobalPoolCount, GlobalPoolCount - 1,
                       __ATOMIC_RELAXED);
    }
    RegionLock.unlock();
    if (S)
      return S;
  }
  if (H->ChunkNext != H->ChunkEnd)
    return &Region.Spans[H->ChunkNext++];
  if (__atomic_load_n(&DecommittedPool, __ATOMIC_RELAXED)) {
    RegionLock.lock();
    Span *S = DecommittedPool;
    if (S)
      DecommittedPool = S->Next;
    RegionLock.unlock();
    if (S) {
      if (S->Decommitted && !pages::tryCommit(unitAddress(S), UnitSize)) {
        RegionLock.lock();
        S->Next = DecommittedPool;
        DecommittedPool = S;
        RegionLock.unlock();
        return nullptr;
      }
      S->Decommitted = false;
      return S;
    }
  }
  if (takeChunk(H))
    return &Region.Spans[H->ChunkNext++];
  return nullptr;
}

/// A new current span of class \p Class for \p H, its blocks in H's Fresh
/// range, or null when the system has no memory.
Span *newSpan(Heap *H, unsigned Class) {
  Span *S = takeUnit(H);
  if (!S)
    return nullptr;
  uint32_t Size = Classes.Size[Class];
  uint32_t Count = uint32_t(UnitSize / Size);
  char *Start = unitAddress(S);
  S->Free = nullptr;
  S->Owner = H;
  S->FreeCount = 0;
  S->Notify = UINT32_MAX;
  S->Carved = Count;
  S->State = SpanCurrent;
  S->Class = uint8_t(Class);
  S->Next = S->Prev = nullptr;
  H->Fresh[Class] = Start;
  H->FreshEnd[Class] = Start + size_t(Count) * Size;
  return S;
}

void unlinkPartial(Heap *H, Span *S) {
  if (S->Prev)
    S->Prev->Next = S->Next;
  else
    H->Partial[S->Class] = S->Next;
  if (S->Next)
    S->Next->Prev = S->Prev;
}

/// The block \p S just got back makes it no longer full, or empty. A heap
/// keeps its current spans, empty or not: their Notify is never reached.
LLVM_ATTRIBUTE_NOINLINE void spanFreed(Heap *H, Span *S) {
  if (S->State == SpanFull) {
    S->State = SpanPartial;
    S->Notify = S->Carved;
    S->Prev = nullptr;
    S->Next = H->Partial[S->Class];
    if (S->Next)
      S->Next->Prev = S;
    H->Partial[S->Class] = S;
    if (S->FreeCount != S->Carved)
      return;
  }
  unlinkPartial(H, S);
  S->State = SpanUnused;
  S->Owner = nullptr;
  S->Next = H->Pool;
  H->Pool = S;
  if (++H->PoolCount <= HeapPoolLimit)
    return;
  // Half of the pool to the process's.
  Span *Keep = H->Pool;
  for (unsigned I = 1; I < HeapPoolLimit / 2; ++I)
    Keep = Keep->Next;
  Span *Spill = Keep->Next;
  Keep->Next = nullptr;
  H->PoolCount = HeapPoolLimit / 2;
  poolUnits(Spill);
}

/// Puts \p Block back on its span, which \p H owns.
LLVM_ATTRIBUTE_ALWAYS_INLINE void freeOwned(Heap *H, Span *S, void *Block) {
  // A block of a current span goes back on the heap's list, for the next
  // malloc of its class: it is likely in the caches. (When the span stops
  // being current, the heap's list is empty: its blocks are in use or on the
  // span's list.)
  if (LLVM_LIKELY(S->State == SpanCurrent)) {
    *static_cast<void **>(Block) = H->Free[S->Class];
    H->Free[S->Class] = Block;
    return;
  }
  *static_cast<void **>(Block) = S->Free;
  S->Free = Block;
  if (LLVM_UNLIKELY(++S->FreeCount == S->Notify))
    spanFreed(H, S);
}

/// Takes back the blocks other threads freed.
void takeRemote(Heap *H) {
  void *List = __atomic_exchange_n(&H->Remote, nullptr, __ATOMIC_ACQUIRE);
  while (List) {
    void *Next = *static_cast<void **>(List);
    freeOwned(H, spanOf(List), List);
    List = Next;
  }
}

void freeRemote(Heap *Owner, void *Block) {
  void *Head = __atomic_load_n(&Owner->Remote, __ATOMIC_RELAXED);
  do
    *static_cast<void **>(Block) = Head;
  while (!__atomic_compare_exchange_n(&Owner->Remote, &Head, Block, true,
                                      __ATOMIC_RELEASE, __ATOMIC_RELAXED));
}

/// The calling thread's first allocation: the region at the process's first,
/// then an ended thread's heap or a new one.
Heap *startThread() {
  RegionLock.lock();
  Heap *H = nullptr;
  if (Region.Bytes || reserveRegion()) {
    H = Orphans;
    if (H) {
      Orphans = H->NextOrphan;
    } else {
      if (size_t(HeapEnd - HeapCursor) < sizeof(Heap) &&
          FreshUnit != NumUnits && commitUnits(FreshUnit + 1)) {
        Span *S = &Region.Spans[FreshUnit++];
        S->State = SpanMeta;
        HeapCursor = unitAddress(S);
        HeapEnd = HeapCursor + UnitSize;
      }
      if (size_t(HeapEnd - HeapCursor) >= sizeof(Heap)) {
        H = reinterpret_cast<Heap *>(HeapCursor);
        HeapCursor += alignUp(sizeof(Heap), 64);
        *H = Heap(&EmptySpan);
      }
    }
  }
  RegionLock.unlock();
  if (H)
    ThreadHeap = H;
  return H;
}

LLVM_ATTRIBUTE_NOINLINE void *allocateSlow(Heap *H, unsigned Class) {
  if (H == &EmptyHeap && !(H = startThread()))
    return nullptr;
  if (__atomic_load_n(&H->Remote, __ATOMIC_RELAXED)) {
    takeRemote(H);
    if (void *Block = H->Free[Class]) {
      H->Free[Class] = *static_cast<void **>(Block);
      return Block;
    }
  }
  // Every block of the current span is handed out: the heap's list and
  // Fresh range are empty, and its frees went to the heap's list (FreeCount
  // is 0), so the first free notifies.
  Span *S = H->Current[Class];
  if (S != &EmptySpan) {
    S->State = SpanFull;
    S->Notify = 1;
  }
  S = H->Partial[Class];
  void *Block;
  if (S) {
    unlinkPartial(H, S);
    S->State = SpanCurrent;
    S->Notify = UINT32_MAX;
    Block = S->Free;
    S->Free = nullptr;
    S->FreeCount = 0;
    H->Free[Class] = *static_cast<void **>(Block);
  } else if ((S = newSpan(H, Class))) {
    Block = H->Fresh[Class];
    H->Fresh[Class] += Classes.Size[Class];
  } else {
    H->Current[Class] = &EmptySpan;
    return nullptr;
  }
  H->Current[Class] = S;
  return Block;
}

LLVM_ATTRIBUTE_ALWAYS_INLINE void *allocateSmall(unsigned Class) {
  Heap *H = ThreadHeap;
  void *Block = H->Free[Class];
  if (LLVM_LIKELY(Block)) {
    H->Free[Class] = *static_cast<void **>(Block);
    return Block;
  }
  char *Next = H->Fresh[Class];
  if (LLVM_LIKELY(Next != H->FreshEnd[Class])) {
    H->Fresh[Class] = Next + Classes.Size[Class];
    return Next;
  }
  return allocateSlow(H, Class);
}

// Large blocks of up to RunUnits units: runs of the region's units. A freed
// run waits on the list of its size while the kept runs stay under an eighth
// of the units ever taken (from 8 to 64 MiB: a small process keeps little);
// beyond it, its units go to the process's pool.

constexpr size_t RunUnits = 64;
constexpr size_t RunCacheMin = size_t(8) << 20;
constexpr size_t RunCacheMax = size_t(64) << 20;
Span *RunCache[RunUnits + 1]; // Under RegionLock.
size_t RunCacheBytes;

/// A run of at least \p Units units (at most a quarter more), or null when
/// the region has none.
void *allocateRun(size_t Units) {
  Span *S = nullptr;
  RegionLock.lock();
  for (size_t N = Units; N <= Units + Units / 4 && N <= RunUnits; ++N)
    if ((S = RunCache[N])) {
      RunCache[N] = S->Next;
      RunCacheBytes -= N << UnitShift;
      break;
    }
  if (!S && Units == 1 && GlobalPool) {
    S = GlobalPool;
    GlobalPool = S->Next;
    __atomic_store_n(&GlobalPoolCount, GlobalPoolCount - 1, __ATOMIC_RELAXED);
    S->Carved = 1;
  }
  if (!S && Units <= NumUnits - FreshUnit && commitUnits(FreshUnit + Units)) {
    S = &Region.Spans[FreshUnit];
    FreshUnit += Units;
    S->Carved = uint32_t(Units);
  }
  RegionLock.unlock();
  if (!S)
    return nullptr;
  S->State = SpanRun;
  return unitAddress(S);
}

LLVM_ATTRIBUTE_NOINLINE void freeRun(Span *S) {
  size_t Units = S->Carved;
  RegionLock.lock();
  size_t Limit = (FreshUnit << UnitShift) / 8;
  Limit = Limit < RunCacheMin ? RunCacheMin
          : Limit > RunCacheMax ? RunCacheMax
                                : Limit;
  if (RunCacheBytes + (Units << UnitShift) <= Limit) {
    S->Next = RunCache[Units];
    RunCache[Units] = S;
    RunCacheBytes += Units << UnitShift;
    RegionLock.unlock();
    return;
  }
  RegionLock.unlock();
  for (size_t I = 0; I < Units; ++I) {
    S[I].State = SpanUnused;
    S[I].Next = I + 1 < Units ? &S[I + 1] : nullptr;
  }
  poolUnits(S);
}

/// A block of the region another thread owns, or a run.
LLVM_ATTRIBUTE_NOINLINE void freeOther(Span *S, void *Block) {
  if (S->State == SpanRun)
    return freeRun(S);
  freeRemote(S->Owner, Block);
}

// Larger blocks: mappings of their own, in an open-addressing table keyed by
// address (backward-shift deletion). The table's own storage is a mapping.

struct LargeBlock {
  uintptr_t Address; // 0: an empty slot.
  size_t Bytes;      // Committed, usable from Address.
  char *Map;         // The mapping and its size, for release.
  size_t MapBytes;
};

Lock LargeLock;
LargeBlock *LargeTable;
size_t LargeCapacity; // A power of two.
size_t LargeCount;

// Freed mappings kept for reuse (at their whole size).
constexpr unsigned CacheSlots = 16;
constexpr size_t CacheLimit = size_t(64) << 20;
struct CachedMap {
  char *Map;
  size_t MapBytes;
} Cache[CacheSlots];
unsigned CacheCount;
size_t CacheBytes;

size_t slotOf(uintptr_t Address) {
  return size_t((Address >> 12) * 0x9E3779B97F4A7C15ull >> 20) &
         (LargeCapacity - 1);
}

/// Under LargeLock.
bool growTable() {
  size_t Capacity = LargeCapacity ? LargeCapacity * 2 : 1024;
  auto *Table =
      static_cast<LargeBlock *>(pages::tryMap(Capacity * sizeof(LargeBlock)));
  if (!Table)
    return false;
  LargeBlock *Old = LargeTable;
  size_t OldCapacity = LargeCapacity;
  LargeTable = Table;
  LargeCapacity = Capacity;
  for (size_t I = 0; I < OldCapacity; ++I) {
    if (!Old[I].Address)
      continue;
    size_t Slot = slotOf(Old[I].Address);
    while (Table[Slot].Address)
      Slot = (Slot + 1) & (Capacity - 1);
    Table[Slot] = Old[I];
  }
  if (Old)
    pages::release(Old, OldCapacity * sizeof(LargeBlock));
  return true;
}

/// Under LargeLock.
LargeBlock *findLarge(const void *Block) {
  uintptr_t Address = uintptr_t(Block);
  for (size_t Slot = slotOf(Address);; Slot = (Slot + 1) & (LargeCapacity - 1))
    if (LargeTable[Slot].Address == Address)
      return &LargeTable[Slot];
}

/// Under LargeLock.
void eraseLarge(LargeBlock *Entry) {
  size_t Hole = size_t(Entry - LargeTable);
  for (size_t Slot = (Hole + 1) & (LargeCapacity - 1);
       LargeTable[Slot].Address; Slot = (Slot + 1) & (LargeCapacity - 1)) {
    size_t Home = slotOf(LargeTable[Slot].Address);
    // Move the entry into the hole unless its home lies in (Hole, Slot].
    if (((Slot - Home) & (LargeCapacity - 1)) >=
        ((Slot - Hole) & (LargeCapacity - 1))) {
      LargeTable[Hole] = LargeTable[Slot];
      Hole = Slot;
    }
  }
  LargeTable[Hole].Address = 0;
  --LargeCount;
}

/// A block of \p Bytes at a multiple of \p Alignment: a run, or else its own
/// mapping. A \p Zeroed block (calloc's) is a new mapping, which reads as
/// zeros: zeroing a kept run or mapping would touch every page, and a large
/// zeroed block is often a sparse table, most of whose pages stay untouched.
LLVM_ATTRIBUTE_NOINLINE void *allocateLarge(size_t Bytes, size_t Alignment,
                                            bool Zeroed) {
  if (Bytes > (size_t(1) << 47))
    return nullptr;
  if (!Zeroed && Bytes <= (RunUnits << UnitShift) && Alignment <= UnitSize)
    if (void *Block = allocateRun((Bytes + UnitSize - 1) >> UnitShift))
      return Block;
  size_t Need = alignUp(Bytes, PageSize);
  char *Map = nullptr;
  size_t MapBytes = 0;
  LargeLock.lock();
  if (!Zeroed && Alignment <= MapAlignment) {
    // The smallest kept mapping that fits without wasting a quarter.
    unsigned Best = CacheSlots;
    for (unsigned I = 0; I < CacheCount; ++I)
      if (Cache[I].MapBytes >= Need && Cache[I].MapBytes - Need <= Need / 4 &&
          (Best == CacheSlots || Cache[I].MapBytes < Cache[Best].MapBytes))
        Best = I;
    if (Best != CacheSlots) {
      Map = Cache[Best].Map;
      MapBytes = Cache[Best].MapBytes;
      CacheBytes -= MapBytes;
      Cache[Best] = Cache[--CacheCount];
    }
  }
  LargeLock.unlock();
  if (!Map) {
    MapBytes = Need + (Alignment > MapAlignment ? Alignment : 0);
    Map = static_cast<char *>(pages::tryMap(MapBytes));
    if (!Map)
      return nullptr;
  }
  char *Block = reinterpret_cast<char *>(alignUp(uintptr_t(Map), Alignment));
  LargeLock.lock();
  if ((LargeCount + 1) * 2 > LargeCapacity && !growTable()) {
    LargeLock.unlock();
    pages::release(Map, MapBytes);
    return nullptr;
  }
  size_t Slot = slotOf(uintptr_t(Block));
  while (LargeTable[Slot].Address)
    Slot = (Slot + 1) & (LargeCapacity - 1);
  LargeTable[Slot] = {uintptr_t(Block), MapBytes - size_t(Block - Map), Map,
                      MapBytes};
  ++LargeCount;
  LargeLock.unlock();
  return Block;
}

LLVM_ATTRIBUTE_NOINLINE void freeLarge(void *Block) {
  LargeLock.lock();
  LargeBlock *Entry = findLarge(Block);
  char *Map = Entry->Map;
  size_t MapBytes = Entry->MapBytes;
  bool Keep = Block == Map && CacheCount < CacheSlots &&
              CacheBytes + MapBytes <= CacheLimit;
  eraseLarge(Entry);
  if (Keep) {
    Cache[CacheCount++] = {Map, MapBytes};
    CacheBytes += MapBytes;
  }
  LargeLock.unlock();
  if (!Keep)
    pages::release(Map, MapBytes);
}

size_t largeSize(void *Block) {
  LargeLock.lock();
  size_t Bytes = findLarge(Block)->Bytes;
  LargeLock.unlock();
  return Bytes;
}

bool inRegion(const void *Block) {
  return uintptr_t(Block) - uintptr_t(Region.Base) < Region.Bytes;
}

LLVM_ATTRIBUTE_ALWAYS_INLINE void *allocate(size_t Bytes) {
  if (LLVM_LIKELY(Bytes - 1 < SmallLimit))
    return allocateSmall(classOf(Bytes));
  if (!Bytes)
    return allocateSmall(0);
  return allocateLarge(Bytes, PageSize, false);
}

LLVM_ATTRIBUTE_ALWAYS_INLINE void deallocate(void *Block) {
  if (LLVM_LIKELY(inRegion(Block))) {
    Span *S = spanOf(Block);
    Heap *H = ThreadHeap;
    if (LLVM_LIKELY(S->Owner == H))
      return freeOwned(H, S, Block);
    return freeOther(S, Block);
  }
  if (Block)
    freeLarge(Block);
}

size_t usableSize(void *Block) {
  if (!inRegion(Block))
    return largeSize(Block);
  Span *S = spanOf(Block);
  return S->State == SpanRun ? size_t(S->Carved) << UnitShift
                             : Classes.Size[S->Class];
}

void *reallocate(void *Block, size_t Bytes) {
  if (!Block)
    return allocate(Bytes);
  size_t Old = usableSize(Block);
  // In place while it fits and the block is not twice too large (or small).
  if (Bytes <= Old && (Bytes >= Old / 2 || Old <= 64))
    return Block;
  void *New = allocate(Bytes);
  if (!New)
    return nullptr;
  __builtin_memcpy(New, Block, Old < Bytes ? Old : Bytes);
  deallocate(Block);
  return New;
}

void *allocateZeroed(size_t Count, size_t Size) {
  size_t Bytes;
  if (__builtin_mul_overflow(Count, Size, &Bytes))
    return nullptr;
  if (Bytes - 1 < SmallLimit || !Bytes) {
    void *Block = allocate(Bytes);
    if (Block)
      __builtin_memset(Block, 0, Bytes);
    return Block;
  }
  return allocateLarge(Bytes, PageSize, /*Zeroed=*/true);
}

void *allocateAligned(size_t Alignment, size_t Bytes) {
  if (Alignment <= 16)
    return allocate(Bytes);
  if (Alignment & (Alignment - 1))
    return nullptr;
  // A class whose size is a multiple of the alignment: its blocks lie at such
  // multiples from the start of a unit. The power of two at or above the size
  // is a class.
  size_t Need = Bytes < Alignment ? Alignment : Bytes;
  if (Need <= SmallLimit) {
    unsigned Class = classOf(Need);
    while (Classes.Size[Class] & (Alignment - 1))
      ++Class;
    return allocateSmall(Class);
  }
  return allocateLarge(Bytes, Alignment < PageSize ? PageSize : Alignment,
                       false);
}

} // namespace

void threadExit() {
  Heap *H = ThreadHeap;
  if (H == &EmptyHeap)
    return;
  ThreadHeap = &EmptyHeap;
  poolUnits(H->Pool);
  H->Pool = nullptr;
  H->PoolCount = 0;
  RegionLock.lock();
  H->NextOrphan = Orphans;
  Orphans = H;
  RegionLock.unlock();
}

} // namespace zapalloc
} // namespace llvm

using namespace llvm::zapalloc;

#ifdef _WIN32
#define ZAP_RESTRICT __declspec(restrict)
#else
#define ZAP_RESTRICT
#endif

extern "C" {

ZAP_RESTRICT void *malloc(size_t Bytes) { return allocate(Bytes); }
void free(void *Block) { deallocate(Block); }
ZAP_RESTRICT void *calloc(size_t Count, size_t Size) {
  return allocateZeroed(Count, Size);
}
ZAP_RESTRICT void *realloc(void *Block, size_t Bytes) {
  return reallocate(Block, Bytes);
}
void *aligned_alloc(size_t Alignment, size_t Bytes) {
  return allocateAligned(Alignment, Bytes);
}

#ifdef _WIN32
// The C runtime's own names of the same functions: an instrumented build
// links the C runtime (profile.txt), whose start-up calls these; they must
// not pull in its heap.
ZAP_RESTRICT void *_malloc_base(size_t Bytes) { return allocate(Bytes); }
void _free_base(void *Block) { deallocate(Block); }
ZAP_RESTRICT void *_calloc_base(size_t Count, size_t Size) {
  return allocateZeroed(Count, Size);
}
ZAP_RESTRICT void *_realloc_base(void *Block, size_t Bytes) {
  return reallocate(Block, Bytes);
}
size_t _msize(void *Block) { return usableSize(Block); }
size_t _msize_base(void *Block) { return usableSize(Block); }
#endif

} // extern "C"
