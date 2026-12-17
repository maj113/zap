//===- ConcurrentIRPhase.cpp - Function passes on several threads ---------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// See llvm/IR/ConcurrentIRPhase.h. A change is stamped with a key: the index
// of the function in the serial order in the high half and the change's
// sequence number in that function's run in the low half, so keys order the
// changes as the serial run makes them.
//
//===----------------------------------------------------------------------===//

#include "llvm/IR/ConcurrentIRPhase.h"
#include "llvm/ADT/BitVector.h"
#include "llvm/ADT/DenseMap.h"
#include "llvm/ADT/STLExtras.h"
#include "llvm/ADT/SmallPtrSet.h"
#include "llvm/ADT/SmallVector.h"
#include "llvm/ADT/Twine.h"
#include "llvm/IR/Argument.h"
#include "llvm/IR/BasicBlock.h"
#include "llvm/IR/Constant.h"
#include "llvm/IR/DataLayout.h"
#include "llvm/IR/DerivedTypes.h"
#include "llvm/IR/DiagnosticInfo.h"
#include "llvm/IR/DiagnosticPrinter.h"
#include "llvm/IR/Function.h"
#include "llvm/IR/InlineAsm.h"
#include "llvm/IR/InstrTypes.h"
#include "llvm/IR/Instruction.h"
#include "llvm/IR/LLVMContext.h"
#include "llvm/IR/Metadata.h"
#include "llvm/IR/Module.h"
#include "llvm/IR/Use.h"
#include "llvm/IR/User.h"
#include "llvm/IR/Value.h"
#include "llvm/IR/ValueSymbolTable.h"
#include "llvm/Support/Allocator.h"
#include "llvm/Support/ErrorHandling.h"
#include "llvm/Support/raw_ostream.h"
#include "llvm/Support/thread.h"
#include <algorithm>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <optional>

using namespace llvm;

namespace {

/// The function this thread runs passes on, and its run's next change.
thread_local unsigned CurFn = ~0u;
thread_local const Function *CurFunction = nullptr;
thread_local uint32_t CurSeq = 0;
/// Set while getOrInsertFunction adds a declaration to the module.
thread_local bool InModuleInsert = false;

uint64_t currentKey() {
  if (CurFn == ~0u)
    report_fatal_error("parallel IR phase: shared IR changed outside a "
                       "function's passes");
  return (uint64_t(CurFn) << 32) | CurSeq;
}

uint64_t nextKey() {
  uint64_t K = currentKey();
  ++CurSeq;
  return K;
}

} // end anonymous namespace

namespace {

/// Hands the functions of a phase to its threads (see the file comment of
/// llvm/IR/ConcurrentIRPhase.h).
struct Schedule {
  std::mutex Lock;
  /// Threads waiting in take() for a function that can start. A thread
  /// finishes a function in the take() that gives it the next one, so
  /// finishing wakes no taker: a taker that starts a function wakes the next
  /// one when another can start too.
  std::condition_variable TakeCV;
  unsigned TakeWaiters = 0;
  /// A thread in waitFor(): the functions it waits for (Indices, or with no
  /// Indices the functions below Size) and the position of the first of them
  /// that is not done. Only the end of that function moves the position, so
  /// the thread is woken once, when all of them are done.
  struct Waiter {
    ArrayRef<unsigned> Indices;
    unsigned Size;
    unsigned Pos = 0;
    bool Woken = false;
    std::condition_variable CV;

    Waiter(ArrayRef<unsigned> Indices, unsigned Size)
        : Indices(Indices), Size(Size) {}
    unsigned at(unsigned K) const { return Indices.empty() ? K : Indices[K]; }
    /// Moves past the functions that are done; whether all are done.
    bool advance(const BitVector &Done) {
      while (Pos != Size && Done[at(Pos)])
        ++Pos;
      return Pos == Size;
    }
  };
  SmallVector<Waiter *, 0> DoneWaiters;
  unsigned Size;
  /// The most functions that run ahead of one that has not started.
  unsigned MaxAhead;
  BitVector Done;
  /// The functions that run ahead.
  BitVector Ahead;
  unsigned AheadRunning = 0;
  /// For each function, how many of the functions it starts after are not
  /// done, and the functions that start after it: those of function I are
  /// Blocked[BlockedBegin[I]] up to Blocked[BlockedBegin[I + 1]].
  SmallVector<unsigned, 0> Blockers;
  SmallVector<unsigned, 0> BlockedBegin;
  SmallVector<unsigned, 0> Blocked;
  /// The functions from here on have not been looked at.
  unsigned NextNew = 0;
  /// The functions looked at that have not started, ascending.
  SmallVector<unsigned, 0> Skipped;

  /// The functions looked at ahead of the lowest that has not started.
  static constexpr unsigned MaxSkipped = 64;
  /// The returns of tryStart when no function can start now.
  static constexpr unsigned Wait = ~0u - 1;

  Schedule(unsigned Size, unsigned Threads)
      : Size(Size), MaxAhead(Threads - 1), Done(Size), Ahead(Size),
        Blockers(Size) {}

  /// Orders the functions after the direct callers and callees before them:
  /// \p Calls holds, for each call between two functions, the lower and the
  /// higher index.
  void setCalls(ArrayRef<std::pair<unsigned, unsigned>> Calls) {
    BlockedBegin.assign(Size + 1, 0);
    for (auto [Lo, Hi] : Calls) {
      ++Blockers[Hi];
      ++BlockedBegin[Lo + 1];
    }
    for (unsigned I = 0; I != Size; ++I)
      BlockedBegin[I + 1] += BlockedBegin[I];
    Blocked.resize_for_overwrite(Calls.size());
    SmallVector<unsigned, 0> Fill(BlockedBegin.begin(),
                                  BlockedBegin.end() - 1);
    for (auto [Lo, Hi] : Calls)
      Blocked[Fill[Lo]++] = Hi;
  }

  unsigned start(unsigned I, bool IsAhead) {
    if (IsAhead) {
      Ahead.set(I);
      ++AheadRunning;
    }
    return I;
  }

  /// The function to start: the lowest skipped function that can start (one
  /// after the first of them runs ahead of it), else the next new one; ~0u
  /// once every function has been handed out, Wait when none can start now.
  unsigned tryStart() {
    for (unsigned K = 0, E = Skipped.size(); K != E; ++K) {
      unsigned I = Skipped[K];
      if (Blockers[I])
        continue;
      if (K && AheadRunning == MaxAhead)
        break;
      Skipped.erase(Skipped.begin() + K);
      return start(I, K != 0);
    }
    while (NextNew != Size && Skipped.size() < MaxSkipped) {
      unsigned I = NextNew++;
      bool IsAhead = !Skipped.empty();
      if (Blockers[I] || (IsAhead && AheadRunning == MaxAhead)) {
        Skipped.push_back(I);
        if (!Blockers[I])
          break;
        continue;
      }
      return start(I, IsAhead);
    }
    return NextNew == Size && Skipped.empty() ? ~0u : Wait;
  }

  /// Whether tryStart may find a function to start (never false when it
  /// would).
  bool mayStart() const {
    for (unsigned K = 0, E = Skipped.size(); K != E; ++K) {
      if (Blockers[Skipped[K]])
        continue;
      return !K || AheadRunning != MaxAhead;
    }
    return NextNew != Size && Skipped.size() < MaxSkipped &&
           (Skipped.empty() || AheadRunning != MaxAhead);
  }

  /// Marks the function at index \p I done and wakes the threads that wait
  /// for it last. The caller holds Lock.
  void finish(unsigned I) {
    Done.set(I);
    for (unsigned K = BlockedBegin[I], E = BlockedBegin[I + 1]; K != E; ++K)
      --Blockers[Blocked[K]];
    if (Ahead.test(I))
      --AheadRunning;
    for (unsigned K = 0; K != DoneWaiters.size();) {
      Waiter &W = *DoneWaiters[K];
      if (W.at(W.Pos) != I || !W.advance(Done)) {
        ++K;
        continue;
      }
      // Under the lock: the waiter returns, and its CV ends, once it sees
      // Woken.
      W.Woken = true;
      W.CV.notify_one();
      DoneWaiters[K] = DoneWaiters.back();
      DoneWaiters.pop_back();
    }
  }

  /// Finishes the function at index \p Finished, which take() returned (~0u:
  /// none, at the thread's first call), and returns the index of the
  /// function the calling thread runs passes on next, or ~0u once every
  /// function has been handed out.
  unsigned take(unsigned Finished) {
    std::unique_lock<std::mutex> L(Lock);
    if (Finished != ~0u)
      finish(Finished);
    for (;;) {
      unsigned I = tryStart();
      if (I == Wait) {
        ++TakeWaiters;
        TakeCV.wait(L);
        --TakeWaiters;
        continue;
      }
      if (I == ~0u)
        TakeCV.notify_all();
      else if (TakeWaiters && mayStart())
        TakeCV.notify_one();
      return I;
    }
  }

  /// Returns once the functions at \p Indices (ascending) are done, or with
  /// no \p Indices, the functions below \p Size.
  void waitFor(ArrayRef<unsigned> Indices, unsigned Size) {
    Waiter W(Indices, Size);
    std::unique_lock<std::mutex> L(Lock);
    if (W.advance(Done))
      return;
    DoneWaiters.push_back(&W);
    W.CV.wait(L, [&] { return W.Woken; });
  }
};

} // end anonymous namespace

namespace llvm {

/// The state of a phase; ActiveIRPhase points to it on the threads that run
/// its functions' passes.
class ConcurrentIRPhase {
public:
  Module &M;
  Schedule Sched;
  ArrayRef<Function *> Order;
  /// Each function's index in the serial order.
  DenseMap<const Function *, unsigned> Index;
  /// The two records below are split by pointer into one shard per thread:
  /// the threads read their parts of the functions and fill the shards in
  /// parallel when the phase begins.
  unsigned NumShards;
  unsigned shardOf(const void *P) const {
    uint64_t H = uint64_t(uintptr_t(P)) * 0x9E3779B97F4A7C15ull;
    return unsigned(((H >> 32) * NumShards) >> 32);
  }
  /// For each shared value, the functions (indices in the order, ascending)
  /// whose instructions used it when the phase began, and how many uses each
  /// had.
  struct FnUses {
    unsigned Fn, Uses;
  };
  SmallVector<DenseMap<const Value *, SmallVector<FnUses, 2>>, 0> InstUserFns;
  const SmallVector<FnUses, 2> *instUserFns(const Value &V) const {
    const auto &Shard = InstUserFns[shardOf(&V)];
    auto It = Shard.find(&V);
    return It == Shard.end() ? nullptr : &It->second;
  }
  /// The function (index in the order) of each instruction in a shared
  /// value's use list: an instruction's block is its own thread's to change,
  /// so other threads must not read it. Noted when the phase begins and when
  /// the phase adds a use; under UseLock from then on.
  SmallVector<DenseMap<const User *, unsigned>, 0> InstFns;
  DenseMap<const User *, unsigned> &instFns(const User *U) {
    return InstFns[shardOf(U)];
  }
  /// What each thread read from its part of the functions when the phase
  /// began: the calls between two functions (the lower and the higher index),
  /// and by shard, the instructions with shared operands and each function's
  /// uses of each shared value.
  struct ScanPart {
    SmallVector<std::pair<unsigned, unsigned>, 0> Calls;
    SmallVector<SmallVector<std::pair<const User *, unsigned>, 0>, 0> Insts;
    SmallVector<SmallVector<std::pair<const Value *, FnUses>, 0>, 0> Uses;
  };
  SmallVector<ScanPart, 0> Parts;
  /// Guards the use lists of shared values and the records below.
  std::mutex UseLock;
  /// Guards the module's symbol table and global lists.
  std::recursive_mutex ModuleLock;

  struct Event {
    uint64_t Key;
    const User *Usr;
    const Use *U;
    bool Add;
    /// Whether the user is an instruction (noted at the change).
    bool Inst = false;
  };
  /// A shared value the phase changed or asked about: its uses and users
  /// when first seen, and its use list's changes since.
  struct ValueState {
    unsigned BaseUses = 0;
    SmallDenseMap<const User *, unsigned, 4> BaseUsers;
    SmallVector<Event, 0> Events;
    /// The users seen that are constants, noted while they were in the list:
    /// a later question must not look at a user another thread may have
    /// deleted since.
    SmallPtrSet<const User *, 4> ConstUsers;

    void push(Event E) {
      E.Inst = isa<Instruction>(E.Usr);
      Events.push_back(E);
      if (isa<Constant>(E.Usr))
        ConstUsers.insert(E.Usr);
    }
  };
  DenseMap<const Value *, ValueState> Values;
  /// The key of each use the phase added that is still in a use list.
  DenseMap<const Use *, uint64_t> UseKeys;
  /// The uniqued constants the phase created, by the key of their creation
  /// in the serial order.
  DenseMap<const Value *, uint64_t> CreatedConstants;
  /// The declarations and global variables the phase created, by the same
  /// key.
  DenseMap<const GlobalValue *, uint64_t> Created;
  SmallVector<Function *, 0> CreatedOrder;
  /// The global variables the phase created (some may have been erased since:
  /// those are no longer in Created), and the name each asked for.
  SmallVector<GlobalVariable *, 0> CreatedVars;
  DenseMap<const GlobalVariable *, std::string> VarNames;
  /// The module symbol table's unique-name counter when the phase began.
  uint32_t StartLastUnique = 0;
  /// The latest key at which a function looked up each name that the module
  /// did not have when the phase began.
  StringMap<uint64_t> LookedUp;
  /// The attributes each created declaration other than an intrinsic was
  /// created with.
  DenseMap<const Function *, AttributeList> CreatedAttrs;

  /// For a shared value a question was asked about: the functions (indices,
  /// sorted) that reached it through their operands when the phase began,
  /// and the constants on the way (its users that are constants, and theirs).
  struct Holders {
    SmallVector<unsigned, 0> Fns;
    SmallVector<const Value *, 0> Consts;
    /// No global value under the value: any function can build it from
    /// plain data (inttoptr of an integer, a vector of them) and use it.
    bool Anyone = true;
  };
  /// The sets live as long as the phase: the answers keep pointers to them.
  SpecificBumpPtrAllocator<Holders> HolderAlloc;
  DenseMap<const Value *, Holders *> HolderSets;
  /// The answers that relied on a holder set: the value whose list was read,
  /// the set, and the index of the function that asked (the latest).
  struct Reliance {
    const Holders *Set;
    unsigned Asker;
  };
  DenseMap<const Value *, SmallVector<Reliance, 1>> Relied;

  /// A phase on \p Threads threads; each runs scan(), then fill(), then
  /// thread 0 runs orderCalls(), before any function's passes run.
  ConcurrentIRPhase(Module &M, ArrayRef<Function *> Order, unsigned Threads)
      : M(M), Sched(Order.size(), Threads), Order(Order), NumShards(Threads),
        InstUserFns(Threads), InstFns(Threads), Parts(Threads),
        StartLastUnique(M.getValueSymbolTable().LastUnique) {
    unsigned N = Order.size();
    Index.reserve(N);
    for (unsigned I = 0; I != N; ++I)
      Index[Order[I]] = I;
    for (ScanPart &P : Parts) {
      P.Insts.resize(Threads);
      P.Uses.resize(Threads);
    }
  }

  /// Reads part \p Part of the functions, in order, now that no thread
  /// changes them: once the phase runs, an instruction's block and function
  /// are its own thread's to change. Passes read the bodies and attributes of
  /// direct callees: a call orders its two functions.
  void scan(unsigned Part) {
    ScanPart &P = Parts[Part];
    unsigned N = Order.size();
    SmallDenseMap<const Value *, unsigned, 16> FnValues;
    for (unsigned I = uint64_t(N) * Part / NumShards,
                  E = uint64_t(N) * (Part + 1) / NumShards;
         I != E; ++I) {
      for (const BasicBlock &BB : *Order[I])
        for (const Instruction &Inst : BB) {
          if (const auto *CB = dyn_cast<CallBase>(&Inst)) {
            auto It = Index.find(dyn_cast<Function>(
                CB->getCalledOperand()->stripPointerCasts()));
            if (It != Index.end() && It->second != I)
              P.Calls.push_back(
                  {std::min(I, It->second), std::max(I, It->second)});
          }
          bool Noted = false;
          for (const Use &Op : Inst.operands())
            if (isShared(*Op.get())) {
              ++FnValues[Op.get()];
              if (!Noted)
                P.Insts[shardOf(&Inst)].push_back({&Inst, I});
              Noted = true;
            }
        }
      for (auto [V, Uses] : FnValues)
        P.Uses[shardOf(V)].push_back({V, {I, Uses}});
      FnValues.clear();
    }
  }

  /// Fills shard \p Shard of the records from every part.
  void fill(unsigned Shard) {
    size_t NumInsts = 0;
    for (const ScanPart &P : Parts)
      NumInsts += P.Insts[Shard].size();
    DenseMap<const User *, unsigned> &Fns = InstFns[Shard];
    Fns.reserve(NumInsts);
    DenseMap<const Value *, SmallVector<FnUses, 2>> &Users =
        InstUserFns[Shard];
    // Part by part: each value's functions stay ascending.
    for (const ScanPart &P : Parts) {
      for (auto [Inst, Fn] : P.Insts[Shard])
        Fns[Inst] = Fn;
      for (auto [V, FU] : P.Uses[Shard])
        Users[V].push_back(FU);
    }
  }

  /// Orders the functions after the calls that scan() found.
  void orderCalls() {
    SmallVector<std::pair<unsigned, unsigned>, 0> Calls;
    for (const ScanPart &P : Parts)
      Calls.append(P.Calls.begin(), P.Calls.end());
    Sched.setCalls(Calls);
  }

  /// Ends the phase once the threads are done: the use lists and the
  /// declarations the phase created get their serial order.
  void end();

  /// The calling thread runs passes on \p F, the function at index \p Index
  /// of the serial order, from now on (~0u: on none, outside the phase).
  void setFunction(unsigned Index, const Function *F);

  /// Lower bounds on V's uses and users in the serial order at this point,
  /// without waiting: the uses by instructions of the functions after the
  /// calling one, which the serial run has not changed yet, and of the
  /// calling function now. Other functions change only their own uses.
  void lowerBound(const Value &V, unsigned &Uses, unsigned &Users);
  /// V's holder set. The caller holds UseLock.
  const Holders &holders(const Value &V);
  /// Waits for the functions before the calling one that can change V's use
  /// list, and notes that the answer relies on V's holders (\p Lists: and on
  /// its constant users' lists).
  void waitForHolders(const Value &V, bool Lists);

  bool covers(const Value &V) const {
    return &V.getContext() == &M.getContext();
  }

  /// Whether the functions of the phase share V's use list: constants with a
  /// use list (globals included), metadata as values and inline asm. Values
  /// local to a function (instructions, arguments, blocks, MemorySSA
  /// accesses) are not.
  bool isShared(const Value &V) const {
    return V.hasUseList() &&
           (isa<Constant>(V) || isa<MetadataAsValue>(V) ||
            isa<InlineAsm>(V)) &&
           covers(V);
  }

  ValueState &state(const Value &V);
  /// V's users and how many uses each has in the serial order before \p Now.
  /// The caller holds UseLock.
  void serialUsers(const Value &V, uint64_t Now,
                   SmallDenseMap<const User *, unsigned, 4> &UserUses);
  void serialView(const Value &V, unsigned &Uses, unsigned &Users);
};

} // end namespace llvm

ConcurrentIRPhase::ValueState &ConcurrentIRPhase::state(const Value &V) {
  auto [It, New] = Values.try_emplace(&V);
  if (New) {
    // The first change or question: what the list holds now is what it held
    // when the phase began.
    for (const Use *U = ConcurrentIRAccess::firstUse(V); U;
         U = ConcurrentIRAccess::nextUse(*U)) {
      const User *Usr = U->getUser();
      ++It->second.BaseUses;
      ++It->second.BaseUsers[Usr];
      if (isa<Constant>(Usr))
        It->second.ConstUsers.insert(Usr);
    }
  }
  return It->second;
}

Use *ConcurrentIRAccess::firstUse(const Value &V) { return V.UseList; }

Use *ConcurrentIRAccess::nextUse(const Use &U) { return U.Next; }

void ConcurrentIRAccess::relinkUses(Value &V, Use *const *Order, unsigned N) {
  Use **Link = &V.UseList;
  for (unsigned I = 0; I != N; ++I) {
    Use *U = Order[I];
    *Link = U;
    U->Prev = Link;
    Link = &U->Next;
  }
  *Link = nullptr;
}

//===----------------------------------------------------------------------===//
// ConcurrentIRPhase
//===----------------------------------------------------------------------===//

void ConcurrentIRPhase::setFunction(unsigned Index, const Function *F) {
  ActiveIRPhase = Index == ~0u ? nullptr : this;
  CurFn = Index;
  CurFunction = F;
  CurSeq = 0;
}

void ConcurrentIRPhase::end() {
  assert(!ActiveIRPhase && "a thread still runs passes in the phase");
  ConcurrentIRPhase &I = *this;

  // An answer about a use list waited only for the functions that reached
  // the value through their operands; a change by another function before
  // the asker means the answer may differ from the serial run's.
  for (const auto &[X, Rs] : I.Relied)
    for (const Event &E : I.state(*X).Events) {
      unsigned Fn = unsigned(E.Key >> 32);
      for (const Reliance &R : Rs)
        if (Fn < R.Asker && !std::binary_search(R.Set->Fns.begin(),
                                                R.Set->Fns.end(), Fn))
          report_fatal_error(
              Twine("parallel IR phase: a pass changes the uses of '") +
              X->getName() +
              "' without reaching it through its operands, before another "
              "function's question about them; it cannot run on several "
              "threads");
    }

  // Each shared use list in the serial order: the serial run puts every use
  // it adds at the front, so the uses the phase added come first, the latest
  // first, and the uses from before the phase follow in their order.
  SmallVector<std::pair<uint64_t, Use *>, 16> Added;
  SmallVector<Use *, 16> Order;
  for (auto &Entry : I.Values) {
    Value &V = const_cast<Value &>(*Entry.first);
    Added.clear();
    Order.clear();
    for (Use *U = ConcurrentIRAccess::firstUse(V); U;
         U = ConcurrentIRAccess::nextUse(*U)) {
      auto It = I.UseKeys.find(U);
      if (It != I.UseKeys.end())
        Added.push_back({It->second, U});
    }
    if (Added.empty())
      continue;
    llvm::sort(Added, [](const auto &L, const auto &R) {
      return L.first > R.first;
    });
    for (auto &[Key, U] : Added)
      Order.push_back(U);
    for (Use *U = ConcurrentIRAccess::firstUse(V); U;
         U = ConcurrentIRAccess::nextUse(*U))
      if (!I.UseKeys.count(U))
        Order.push_back(U);
    ConcurrentIRAccess::relinkUses(V, Order.data(), Order.size());
  }

  // A function's lookup answers what the serial run answers unless a function
  // the serial order runs earlier created the declaration: then the answer
  // depended on the threads' timing.
  SmallVector<GlobalVariable *, 0> Vars;
  SmallPtrSet<const GlobalVariable *, 8> Seen;
  for (GlobalVariable *GV : I.CreatedVars)
    if (I.Created.count(GV) && Seen.insert(GV).second)
      Vars.push_back(GV);
  auto CheckLookups = [&](const GlobalValue &GV) {
    auto It = I.LookedUp.find(GV.getName());
    if (It != I.LookedUp.end() && It->second > I.Created.lookup(&GV))
      report_fatal_error(Twine("parallel IR phase: a pass looks up '") +
                         GV.getName() +
                         "', which a pass creates for an earlier function; "
                         "the passes cannot run on several threads");
  };
  for (Function *F : I.CreatedOrder)
    CheckLookups(*F);
  for (GlobalVariable *GV : Vars)
    CheckLookups(*GV);

  // The declarations the phase created, at the end of the module in the
  // order the serial run creates them.
  auto ByKey = [&](const GlobalValue *L, const GlobalValue *R) {
    return I.Created.lookup(L) < I.Created.lookup(R);
  };
  llvm::stable_sort(I.CreatedOrder, ByKey);
  Module::FunctionListType &Functions = I.M.getFunctionList();
  for (Function *F : I.CreatedOrder)
    Functions.splice(Functions.end(), Functions, F->getIterator());

  // The global variables likewise, named as the serial run names them: each
  // gets the name it asked for, made unique against the names the serial run
  // has at its creation, with the symbol table's counter where it was.
  if (!Vars.empty()) {
    llvm::stable_sort(Vars, ByKey);
    for (GlobalVariable *GV : Vars)
      I.M.removeGlobalVariable(GV);
    I.M.getValueSymbolTable().LastUnique = I.StartLastUnique;
    for (GlobalVariable *GV : Vars) {
      GV->setName(I.VarNames.lookup(GV));
      I.M.insertGlobalVariable(GV);
    }
  }
}

static ConcurrentIRPhase &impl() { return *ActiveIRPhase; }

//===----------------------------------------------------------------------===//
// Use lists
//===----------------------------------------------------------------------===//

void ConcurrentIRAccess::addUse(Value &V, Use &U) {
  ConcurrentIRPhase &I = impl();
  if (!I.isShared(V))
    return U.addToList(&V.UseList);
  std::lock_guard<std::mutex> Lock(I.UseLock);
  ConcurrentIRPhase::ValueState &S = I.state(V);
  uint64_t Key = nextKey();
  S.push({Key, U.getUser(), &U, true});
  I.UseKeys[&U] = Key;
  // The thread that adds an instruction's use runs its function's passes; an
  // instruction at the address of a deleted one gets its own function here.
  if (isa<Instruction>(U.getUser()))
    I.instFns(U.getUser())[U.getUser()] = CurFn;
  U.addToList(&V.UseList);
}

void ConcurrentIRAccess::removeUse(Use &U) {
  ConcurrentIRPhase &I = impl();
  Value &V = *U.Val;
  if (!I.isShared(V)) {
    if (U.Prev)
      U.unlinkFromList();
    return;
  }
  std::lock_guard<std::mutex> Lock(I.UseLock);
  if (!U.Prev)
    return;
  ConcurrentIRPhase::ValueState &S = I.state(V);
  S.push({nextKey(), U.getUser(), &U, false});
  I.UseKeys.erase(&U);
  U.unlinkFromList();
}

void ConcurrentIRAccess::swapUses(Use &A, Use &B) {
  ConcurrentIRPhase &I = impl();
  bool SharedA = A.Val && I.isShared(*A.Val);
  bool SharedB = B.Val && I.isShared(*B.Val);
  if (!SharedA && !SharedB)
    return A.swapLinks(B);
  // The swap relinks the neighbours in a shared value's list, so it happens
  // under the lock like every other change of that list. Each use takes the
  // key of the place it moves to.
  std::lock_guard<std::mutex> Lock(I.UseLock);
  Value *ValA = A.Val, *ValB = B.Val;
  A.swapLinks(B);
  // Each user moves into the other's list.
  if (SharedA && isa<Instruction>(B.getUser()))
    I.instFns(B.getUser())[B.getUser()] = CurFn;
  if (SharedB && isa<Instruction>(A.getUser()))
    I.instFns(A.getUser())[A.getUser()] = CurFn;
  auto KA = I.UseKeys.find(&A), KB = I.UseKeys.find(&B);
  std::optional<uint64_t> KeyA, KeyB;
  if (KA != I.UseKeys.end())
    KeyA = KA->second;
  if (KB != I.UseKeys.end())
    KeyB = KB->second;
  I.UseKeys.erase(&A);
  I.UseKeys.erase(&B);
  if (KeyB)
    I.UseKeys[&A] = *KeyB;
  if (KeyA)
    I.UseKeys[&B] = *KeyA;
  // Each value's users change unless both uses belong to one user.
  if (A.getUser() == B.getUser())
    return;
  if (SharedA) {
    auto &S = I.state(*ValA);
    S.push({nextKey(), A.getUser(), &A, false});
    S.push({nextKey(), B.getUser(), &B, true});
  }
  if (SharedB) {
    auto &S = I.state(*ValB);
    S.push({nextKey(), B.getUser(), &B, false});
    S.push({nextKey(), A.getUser(), &A, true});
  }
}

void ConcurrentIRPhase::serialUsers(
    const Value &V, uint64_t Now,
    SmallDenseMap<const User *, unsigned, 4> &UserUses) {
  ValueState &S = state(V);
  UserUses = S.BaseUsers;
  for (const Event &E : S.Events)
    if (E.Key < Now) {
      if (E.Add)
        ++UserUses[E.Usr];
      else
        --UserUses[E.Usr];
    }
}

void ConcurrentIRPhase::serialView(const Value &V, unsigned &Uses,
                                   unsigned &Users) {
  // Every change before this point of the serial order is made: the
  // functions before this one are done.
  uint64_t Now = currentKey();
  std::lock_guard<std::mutex> Lock(UseLock);
  SmallDenseMap<const User *, unsigned, 4> UserUses;
  serialUsers(V, Now, UserUses);
  Uses = 0;
  Users = 0;
  for (const auto &[Usr, N] : UserUses) {
    Uses += N;
    Users += N != 0;
  }
}

void ConcurrentIRPhase::lowerBound(const Value &V, unsigned &Uses,
                                   unsigned &Users) {
  unsigned Asker = unsigned(currentKey() >> 32);
  Uses = 0;
  Users = 0;
  int Own = 0;
  if (const SmallVector<FnUses, 2> *Fns = instUserFns(V))
    for (FnUses FU : *Fns) {
      if (FU.Fn > Asker) {
        Uses += FU.Uses;
        ++Users;
      } else if (FU.Fn == Asker) {
        Own = int(FU.Uses);
      }
    }
  {
    std::lock_guard<std::mutex> Lock(UseLock);
    if (auto It = Values.find(&V); It != Values.end())
      for (const Event &E : It->second.Events)
        if (E.Inst && unsigned(E.Key >> 32) == Asker)
          Own += E.Add ? 1 : -1;
  }
  if (Own > 0) {
    Uses += unsigned(Own);
    ++Users;
  }
}

const ConcurrentIRPhase::Holders &
ConcurrentIRPhase::holders(const Value &V) {
  auto Found = HolderSets.find(&V);
  if (Found != HolderSets.end())
    return *Found->second;
  Holders *H = new (HolderAlloc.Allocate()) Holders;
  // A function that reaches a constant expression's (or aggregate's) operands
  // can build it again (uniqued: the same value) and use it: start from V and
  // the constants under it, down to the global values.
  SmallPtrSet<const Value *, 16> Seen;
  SmallVector<const Value *, 16> Work{&V};
  Seen.insert(&V);
  for (unsigned K = 0; K != Work.size(); ++K) {
    const auto *C = dyn_cast<Constant>(Work[K]);
    if (C && isa<GlobalValue>(C))
      H->Anyone = false;
    if (!C || isa<GlobalValue>(C))
      continue;
    for (const Use &Op : C->operands())
      if (isShared(*Op.get()) && Seen.insert(Op.get()).second)
        Work.push_back(Op.get());
  }
  // Then the users when the phase began (state() keeps them from the first
  // change or question on), up through constant users: a global variable's
  // initializer, a function's personality and a constant expression are all
  // reached by whatever reaches their user.
  // The users are those noted when each value was first seen: a user another
  // thread deleted since must not be looked at.
  while (!Work.empty()) {
    const Value *X = Work.pop_back_val();
    const ValueState &S = state(*X);
    if (const SmallVector<FnUses, 2> *Fns = instUserFns(*X))
      for (FnUses FU : *Fns)
        H->Fns.push_back(FU.Fn);
    for (const User *Usr : S.ConstUsers)
      if (Seen.insert(Usr).second) {
        H->Consts.push_back(Usr);
        Work.push_back(Usr);
      }
  }
  llvm::sort(H->Fns);
  H->Fns.erase(std::unique(H->Fns.begin(), H->Fns.end()), H->Fns.end());
  return *(HolderSets[&V] = H);
}

void ConcurrentIRPhase::waitForHolders(const Value &V, bool Lists) {
  unsigned Asker = unsigned(currentKey() >> 32);
  SmallVector<unsigned, 16> Before;
  auto WaitForAll = [&] { Sched.waitFor({}, Asker); };
  // A declaration (a library function, an intrinsic) is what passes reach by
  // name to add calls to it: any function before may change its uses.
  if (const auto *F = dyn_cast<Function>(&V); F && F->isDeclaration())
    return WaitForAll();
  bool Anyone;
  {
    std::lock_guard<std::mutex> Lock(UseLock);
    const Holders &H = holders(V);
    // A value with no global value under it: any function can build it from
    // plain data and use it, as with a declaration.
    Anyone = H.Anyone;
    auto Note = [&](const Value &X) {
      SmallVector<Reliance, 1> &R = Relied[&X];
      for (Reliance &E : R)
        if (E.Set == &H) {
          E.Asker = std::max(E.Asker, Asker);
          return;
        }
      R.push_back({&H, Asker});
    };
    if (!Anyone) {
      for (unsigned J : H.Fns) {
        if (J >= Asker)
          break;
        Before.push_back(J);
      }
      Note(V);
      if (Lists)
        for (const Value *C : H.Consts)
          Note(*C);
    }
  }
  if (Anyone)
    return WaitForAll();
  Sched.waitFor(Before, Before.size());
}

bool ConcurrentIRAccess::hasNLiveUses(const Value &V, unsigned N,
                                      bool &Result) {
  ConcurrentIRPhase &I = impl();
  if (!I.isShared(V))
    return false;
  // Uses by instructions are live.
  unsigned AtLeast, AtLeastUsers;
  I.lowerBound(V, AtLeast, AtLeastUsers);
  if (AtLeast > N) {
    Result = false;
    return true;
  }
  uint64_t Now = currentKey();
  I.waitForHolders(V, /*Lists=*/true);
  std::lock_guard<std::mutex> Lock(I.UseLock);
  // Constant::hasNLiveUses in the serial view: a use is live unless its user
  // is a constant other than a global whose users are all dead constants.
  // Constants stay alive through the phase; a user that is not a constant is
  // never looked at.
  auto IsDead = [&I, Now](auto &Self, const Value &C) -> bool {
    if (isa<GlobalValue>(C))
      return false;
    SmallDenseMap<const User *, unsigned, 4> Users;
    I.serialUsers(C, Now, Users);
    const auto &Consts = I.state(C).ConstUsers;
    for (const auto &[Usr, Uses] : Users)
      if (Uses && (!Consts.count(Usr) || !Self(Self, *Usr)))
        return false;
    return true;
  };
  SmallDenseMap<const User *, unsigned, 4> Users;
  I.serialUsers(V, Now, Users);
  const auto &Consts = I.state(V).ConstUsers;
  unsigned Live = 0;
  for (const auto &[Usr, Uses] : Users)
    if (Uses && (!Consts.count(Usr) || !IsDead(IsDead, *Usr)))
      Live += Uses;
  Result = Live == N;
  return true;
}

const Function *ConcurrentIRAccess::currentFunction() {
  return ActiveIRPhase ? CurFunction : nullptr;
}

bool ConcurrentIRAccess::countUses(const Value &V, unsigned &Uses,
                                   unsigned &Users) {
  ConcurrentIRPhase &I = impl();
  if (!I.isShared(V))
    return false;
  I.waitForHolders(V, /*Lists=*/false);
  I.serialView(V, Uses, Users);
  return true;
}

bool ConcurrentIRAccess::hasNUses(const Value &V, unsigned N, bool &Result) {
  ConcurrentIRPhase &I = impl();
  if (!I.isShared(V))
    return false;
  unsigned Uses, Users;
  I.lowerBound(V, Uses, Users);
  if (Uses <= N) {
    I.waitForHolders(V, /*Lists=*/false);
    I.serialView(V, Uses, Users);
  }
  Result = Uses == N;
  return true;
}

bool ConcurrentIRAccess::hasNUsesOrMore(const Value &V, unsigned N,
                                        bool &Result) {
  ConcurrentIRPhase &I = impl();
  if (!I.isShared(V))
    return false;
  unsigned Uses, Users;
  I.lowerBound(V, Uses, Users);
  if (Uses < N) {
    I.waitForHolders(V, /*Lists=*/false);
    I.serialView(V, Uses, Users);
  }
  Result = Uses >= N;
  return true;
}

void ConcurrentIRAccess::walkUses(const Value &V) {
  if (impl().isShared(V))
    report_fatal_error(Twine("parallel IR phase: a pass walks the uses of '") +
                       V.getName() +
                       "', which other functions use too; it cannot run on "
                       "several threads");
}

void llvm::forEachUseIn(const Value &V, const Function &F,
                        function_ref<bool(const Use &)> Fn) {
  ConcurrentIRPhase *Phase = ActiveIRPhase;
  if (!Phase || !Phase->isShared(V)) {
    // Outside a phase, or a value of the calling thread's own function.
    for (const Use *U = ConcurrentIRAccess::firstUse(V); U;
         U = ConcurrentIRAccess::nextUse(*U)) {
      auto *I = dyn_cast<Instruction>(U->getUser());
      if (I && I->getParent() && I->getParent()->getParent() == &F && !Fn(*U))
        return;
    }
    return;
  }
  // Other threads' instructions in the list change blocks (and blocks are
  // deleted) under their own passes, so their blocks are not read: the
  // phase notes the function of each instruction in a shared list, and only
  // this function's own instructions are looked at (one out of its blocks
  // does not count, as outside a phase). A user another thread deletes keeps
  // its memory and its use in the list until that use is unlinked, which
  // waits for the lock held below.
  ConcurrentIRPhase &I = *Phase;
  auto FI = I.Index.find(&F);
  if (FI == I.Index.end())
    return;
  unsigned FnIdx = FI->second;
  std::lock_guard<std::mutex> Lock(I.UseLock);
  for (const Use *U = ConcurrentIRAccess::firstUse(V); U;
       U = ConcurrentIRAccess::nextUse(*U)) {
    DenseMap<const User *, unsigned> &Fns = I.instFns(U->getUser());
    auto It = Fns.find(U->getUser());
    if (It == Fns.end() || It->second != FnIdx)
      continue;
    auto *Inst = cast<Instruction>(U->getUser());
    if (Inst->getParent() && Inst->getParent()->getParent() == &F && !Fn(*U))
      return;
  }
}

void ConcurrentIRAccess::valueDestroyed(const Value &V) {
  ConcurrentIRPhase &I = impl();
  if (!I.covers(V))
    return;
  std::lock_guard<std::mutex> Lock(I.UseLock);
  I.Values.erase(&V);
  I.CreatedConstants.erase(&V);
}

void ConcurrentIRAccess::constantRequested(Value &C, bool Created) {
  ConcurrentIRPhase &I = impl();
  if (!I.covers(C))
    return;
  std::lock_guard<std::mutex> Lock(I.UseLock);
  uint64_t Key = nextKey();
  if (Created) {
    I.CreatedConstants[&C] = Key;
    return;
  }
  auto It = I.CreatedConstants.find(&C);
  if (It == I.CreatedConstants.end() || It->second <= Key)
    return;
  // A function the serial order runs earlier asks for a constant that a later
  // one created: the serial run creates it now, and adds its operands' uses
  // now, in operand order.
  It->second = Key;
  auto *U = dyn_cast<User>(&C);
  if (!U)
    return;
  for (Use &Op : U->operands()) {
    if (!Op.get() || !I.isShared(*Op.get()))
      continue;
    auto KI = I.UseKeys.find(&Op);
    if (KI == I.UseKeys.end())
      continue;
    uint64_t Old = KI->second;
    KI->second = Key;
    for (auto &E : I.state(*Op.get()).Events)
      if (E.U == &Op && E.Add && E.Key == Old) {
        E.Key = Key;
        break;
      }
    Key = nextKey();
  }
}

//===----------------------------------------------------------------------===//
// The module
//===----------------------------------------------------------------------===//

bool ConcurrentIRAccess::lookup(const Module &M, StringRef Name,
                                GlobalValue *&Result) {
  ConcurrentIRPhase &I = impl();
  if (&M != &I.M)
    return false;
  std::lock_guard<std::recursive_mutex> Lock(I.ModuleLock);
  Result = cast_or_null<GlobalValue>(M.getValueSymbolTable().lookup(Name));
  if (InModuleInsert)
    return true;
  auto It = Result ? I.Created.find(Result) : I.Created.end();
  if (Result && It == I.Created.end())
    return true;
  // A global the phase created for this function or one before it: the
  // serial run sees it too (creation keys only move earlier). Else the answer
  // is none, which is the serial run's unless a function before this one
  // creates the global, which end() rejects.
  uint64_t Now = currentKey();
  if (Result && It->second < Now)
    return true;
  uint64_t &Latest = I.LookedUp[Name];
  Latest = std::max(Latest, Now);
  Result = nullptr;
  return true;
}

GlobalValue *llvm::getNamedValueNow(const Module &M, StringRef Name,
                                    bool &CreatedInPhase) {
  CreatedInPhase = false;
  ConcurrentIRPhase *Phase = ActiveIRPhase;
  if (!Phase || &M != &Phase->M)
    return M.getNamedValue(Name);
  std::lock_guard<std::recursive_mutex> Lock(Phase->ModuleLock);
  auto *GV = cast_or_null<GlobalValue>(M.getValueSymbolTable().lookup(Name));
  CreatedInPhase = GV && Phase->Created.count(GV);
  return GV;
}

bool ConcurrentIRAccess::getOrInsertFunction(Module &M, StringRef Name,
                                             FunctionType *Ty,
                                             AttributeList Attrs,
                                             FunctionCallee &Result) {
  ConcurrentIRPhase &I = impl();
  if (&M != &I.M)
    return false;
  std::lock_guard<std::recursive_mutex> Lock(I.ModuleLock);
  uint64_t Key = nextKey();
  if (auto *GV =
          cast_or_null<GlobalValue>(M.getValueSymbolTable().lookup(Name))) {
    if (auto *F = dyn_cast<Function>(GV)) {
      auto It = I.Created.find(F);
      if (It != I.Created.end()) {
        // The serial run creates it with the attributes of the function that
        // runs first.
        if (!F->isIntrinsic() && I.CreatedAttrs.lookup(F) != Attrs)
          report_fatal_error(Twine("parallel IR phase: passes declare '") +
                             Name +
                             "' with different attributes; they cannot run on "
                             "several threads");
        It->second = std::min(It->second, Key);
      }
    }
    Result = {Ty, GV};
    return true;
  }
  InModuleInsert = true;
  Function *New = Function::Create(Ty, GlobalValue::ExternalLinkage,
                                   M.getDataLayout().getProgramAddressSpace(),
                                   Name, &M);
  InModuleInsert = false;
  if (!New->isIntrinsic()) { // Intrinsics get attrs set on construction
    New->setAttributes(Attrs);
    I.CreatedAttrs[New] = Attrs;
  }
  // Arguments are built on first use; build them before other threads look.
  (void)New->arg_begin();
  I.Created[New] = Key;
  I.CreatedOrder.push_back(New);
  Result = {Ty, New};
  return true;
}

void ConcurrentIRAccess::moduleListChanged(const Module &M) {
  ConcurrentIRPhase &I = impl();
  if (&M == &I.M && !InModuleInsert)
    report_fatal_error("parallel IR phase: a pass changes the module's globals "
                       "other than by Module::getOrInsertFunction or by "
                       "creating global variables; it cannot run on several "
                       "threads");
}

ConcurrentIRAccess::GlobalListChange::GlobalListChange(const Module &M,
                                                       GlobalVariable &GV,
                                                       Kind Op) {
  ConcurrentIRPhase &I = impl();
  if (&M != &I.M)
    return;
  I.ModuleLock.lock();
  Lock = &I.ModuleLock;
  OuterInsert = InModuleInsert;
  InModuleInsert = true;
  switch (Op) {
  case Insert:
    I.Created[&GV] = nextKey();
    I.CreatedVars.push_back(&GV);
    I.VarNames[&GV] = GV.getName().str();
    return;
  case InsertBefore:
    report_fatal_error("parallel IR phase: a pass inserts a global variable "
                       "before another; it cannot run on several threads");
  case Remove:
  case Erase: {
    // Only the function that created it can see it before the phase ends.
    auto It = I.Created.find(&GV);
    if (It == I.Created.end() || (It->second >> 32) != CurFn)
      report_fatal_error("parallel IR phase: a pass removes a global variable "
                         "that its function did not create; it cannot run on "
                         "several threads");
    I.Created.erase(It);
    I.VarNames.erase(&GV);
    return;
  }
  }
}

ConcurrentIRAccess::GlobalListChange::~GlobalListChange() {
  if (!Lock)
    return;
  InModuleInsert = OuterInsert;
  static_cast<std::recursive_mutex *>(Lock)->unlock();
}

void ConcurrentIRAccess::globalRenamed(const Value &V) {
  const auto *GV = dyn_cast<GlobalValue>(&V);
  if (!GV || InModuleInsert || GV->getParent() != &impl().M)
    return;
  report_fatal_error(Twine("parallel IR phase: a pass renames '") +
                     GV->getName() +
                     "'; the module's symbol table is shared, so it cannot "
                     "run on several threads");
}

//===----------------------------------------------------------------------===//
// Running a phase
//===----------------------------------------------------------------------===//

/// Each function's diagnostics (severity and text), given to the context's
/// handler after a phase in the serial order.
using PhaseDiagnostics =
    SmallVector<SmallVector<std::pair<DiagnosticSeverity, std::string>, 0>, 0>;

static void keepDiagnostic(void *Diags, const DiagnosticInfo &DI) {
  std::string Text;
  raw_string_ostream OS(Text);
  DiagnosticPrinterRawOStream DP(OS);
  DI.print(DP);
  assert(CurFn != ~0u && "diagnostic outside a function's passes");
  (*static_cast<PhaseDiagnostics *>(Diags))[CurFn].emplace_back(
      DI.getSeverity(), std::move(Text));
}

namespace {
/// Holds each of a fixed number of threads until all of them arrive.
struct Barrier {
  std::mutex Lock;
  std::condition_variable Arrived;
  unsigned Threads, Waiting = 0, Round = 0;

  explicit Barrier(unsigned Threads) : Threads(Threads) {}

  void wait() {
    std::unique_lock<std::mutex> L(Lock);
    if (++Waiting == Threads) {
      Waiting = 0;
      ++Round;
      Arrived.notify_all();
      return;
    }
    unsigned R = Round;
    Arrived.wait(L, [&] { return Round != R; });
  }
};
} // end anonymous namespace

void llvm::runConcurrentIRPhase(
    Module &M, ArrayRef<Function *> Order, unsigned Threads,
    function_ref<void(unsigned Worker, unsigned Index)> Run) {
  ConcurrentIRPhase Phase(M, Order, Threads);
  PhaseDiagnostics Diags(Order.size());
  LLVMContext &Ctx = M.getContext();
  Ctx.setConcurrent(true, keepDiagnostic, &Diags);
  Barrier Ready(Threads);
  auto Work = [&](unsigned W) {
    // The threads read the functions before any of them changes one.
    Phase.scan(W);
    Ready.wait();
    Phase.fill(W);
    if (W == 0)
      Phase.orderCalls();
    Ready.wait();
    if (W == 0)
      Phase.Parts.clear();
    for (unsigned I = Phase.Sched.take(~0u); I != ~0u;
         I = Phase.Sched.take(I)) {
      Phase.setFunction(I, Order[I]);
      Run(W, I);
      Phase.setFunction(~0u, nullptr);
    }
  };
  SmallVector<llvm::thread, 0> Pool;
  for (unsigned W = 1; W != Threads; ++W)
    Pool.emplace_back(std::optional<unsigned>(16u << 20), Work, W);
  Work(0);
  for (llvm::thread &T : Pool)
    T.join();
  Phase.end();
  Ctx.setConcurrent(false);
  for (auto &FnDiags : Diags)
    for (auto &[Severity, Text] : FnDiags)
      Ctx.diagnose(DiagnosticInfoGeneric(Text, Severity));
}
