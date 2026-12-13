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
#include "llvm/IR/Function.h"
#include "llvm/IR/InlineAsm.h"
#include "llvm/IR/Instruction.h"
#include "llvm/IR/Metadata.h"
#include "llvm/IR/Module.h"
#include "llvm/IR/Use.h"
#include "llvm/IR/User.h"
#include "llvm/IR/Value.h"
#include "llvm/IR/ValueSymbolTable.h"
#include "llvm/Support/ErrorHandling.h"
#include <cstdint>
#include <mutex>
#include <optional>
#include <vector>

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

struct ConcurrentIRPhase::Impl {
  Module &M;
  std::function<void(unsigned)> WaitForPrefix;
  /// Guards the use lists of shared values and the records below.
  std::mutex UseLock;
  /// Guards the module's symbol table and global lists.
  std::recursive_mutex ModuleLock;

  struct Event {
    uint64_t Key;
    const User *Usr;
    const Use *U;
    bool Add;
  };
  /// A shared value the phase changed or asked about: its uses and users
  /// when first seen, and its use list's changes since.
  struct ValueState {
    unsigned BaseUses = 0;
    SmallDenseMap<const User *, unsigned, 4> BaseUsers;
    std::vector<Event> Events;
    /// The users seen that are constants, noted while they were in the list:
    /// a later question must not look at a user another thread may have
    /// deleted since.
    SmallPtrSet<const User *, 4> ConstUsers;

    void push(const Event &E) {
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
  std::vector<Function *> CreatedOrder;
  /// The global variables the phase created (some may have been erased since:
  /// those are no longer in Created), and the name each asked for.
  std::vector<GlobalVariable *> CreatedVars;
  DenseMap<const GlobalVariable *, std::string> VarNames;
  /// The module symbol table's unique-name counter when the phase began.
  uint32_t StartLastUnique = 0;
  /// The latest key at which a function looked up each name that the module
  /// did not have when the phase began.
  StringMap<uint64_t> LookedUp;
  /// The attributes each created declaration other than an intrinsic was
  /// created with.
  DenseMap<const Function *, AttributeList> CreatedAttrs;

  Impl(Module &M, std::function<void(unsigned)> WaitForPrefix)
      : M(M), WaitForPrefix(std::move(WaitForPrefix)) {}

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

ConcurrentIRPhase::Impl::ValueState &
ConcurrentIRPhase::Impl::state(const Value &V) {
  auto [It, New] = Values.try_emplace(&V);
  if (New) {
    // The first change or question: what the list holds now is what it held
    // when the phase began.
    for (const Use *U = ConcurrentIRAccess::firstUse(V); U;
         U = ConcurrentIRAccess::nextUse(*U)) {
      ++It->second.BaseUses;
      ++It->second.BaseUsers[U->getUser()];
      if (isa<Constant>(U->getUser()))
        It->second.ConstUsers.insert(U->getUser());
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

ConcurrentIRPhase::ConcurrentIRPhase(Module &M,
                                     std::function<void(unsigned)> WaitForPrefix)
    : P(std::make_unique<Impl>(M, std::move(WaitForPrefix))) {
  P->StartLastUnique = M.getValueSymbolTable().LastUnique;
}

ConcurrentIRPhase::~ConcurrentIRPhase() = default;

void ConcurrentIRPhase::setFunction(unsigned Index, const Function *F) {
  ActiveIRPhase = Index == ~0u ? nullptr : this;
  CurFn = Index;
  CurFunction = F;
  CurSeq = 0;
}

void ConcurrentIRPhase::end() {
  assert(!ActiveIRPhase && "a thread still runs passes in the phase");
  Impl &I = *P;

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

static ConcurrentIRPhase::Impl &impl() { return ActiveIRPhase->impl(); }

//===----------------------------------------------------------------------===//
// Use lists
//===----------------------------------------------------------------------===//

void ConcurrentIRAccess::addUse(Value &V, Use &U) {
  ConcurrentIRPhase::Impl &I = impl();
  if (!I.isShared(V))
    return U.addToList(&V.UseList);
  std::lock_guard<std::mutex> Lock(I.UseLock);
  ConcurrentIRPhase::Impl::ValueState &S = I.state(V);
  uint64_t Key = nextKey();
  S.push({Key, U.getUser(), &U, true});
  I.UseKeys[&U] = Key;
  U.addToList(&V.UseList);
}

void ConcurrentIRAccess::removeUse(Use &U) {
  ConcurrentIRPhase::Impl &I = impl();
  Value &V = *U.Val;
  if (!I.isShared(V))
    return U.unlinkFromList();
  std::lock_guard<std::mutex> Lock(I.UseLock);
  ConcurrentIRPhase::Impl::ValueState &S = I.state(V);
  S.push({nextKey(), U.getUser(), &U, false});
  I.UseKeys.erase(&U);
  U.unlinkFromList();
}

void ConcurrentIRAccess::swapUses(Use &A, Use &B) {
  ConcurrentIRPhase::Impl &I = impl();
  bool SharedA = A.Val && I.isShared(*A.Val);
  bool SharedB = B.Val && I.isShared(*B.Val);
  if (!SharedA && !SharedB)
    return;
  std::lock_guard<std::mutex> Lock(I.UseLock);
  // The caller swaps the uses' places in their lists: each use takes the key
  // of the place it moves to.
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
    auto &S = I.state(*A.Val);
    S.push({nextKey(), A.getUser(), &A, false});
    S.push({nextKey(), B.getUser(), &B, true});
  }
  if (SharedB) {
    auto &S = I.state(*B.Val);
    S.push({nextKey(), B.getUser(), &B, false});
    S.push({nextKey(), A.getUser(), &A, true});
  }
}

void ConcurrentIRPhase::Impl::serialUsers(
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

void ConcurrentIRPhase::Impl::serialView(const Value &V, unsigned &Uses,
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

bool ConcurrentIRAccess::hasNLiveUses(const Value &V, unsigned N,
                                      bool &Result) {
  ConcurrentIRPhase::Impl &I = impl();
  if (!I.isShared(V))
    return false;
  uint64_t Now = currentKey();
  I.WaitForPrefix(unsigned(Now >> 32));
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
  ConcurrentIRPhase::Impl &I = impl();
  if (!I.isShared(V))
    return false;
  I.WaitForPrefix(unsigned(currentKey() >> 32));
  I.serialView(V, Uses, Users);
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
  // A user another thread deletes keeps its memory and its use in the list
  // until that use is unlinked, which waits for the lock held below; its
  // parent is null once it left its block, and a block outlives the uses of
  // its instructions.
  auto IsInF = [&F](const Use &U) {
    auto *I = dyn_cast<Instruction>(U.getUser());
    if (!I)
      return false;
    const BasicBlock *BB = I->getParent();
    return BB && BB->getParent() == &F;
  };
  ConcurrentIRPhase *Phase = ActiveIRPhase;
  if (!Phase || !Phase->impl().isShared(V)) {
    for (const Use *U = ConcurrentIRAccess::firstUse(V); U;
         U = ConcurrentIRAccess::nextUse(*U))
      if (IsInF(*U) && !Fn(*U))
        return;
    return;
  }
  std::lock_guard<std::mutex> Lock(Phase->impl().UseLock);
  for (const Use *U = ConcurrentIRAccess::firstUse(V); U;
       U = ConcurrentIRAccess::nextUse(*U))
    if (IsInF(*U) && !Fn(*U))
      return;
}

void ConcurrentIRAccess::valueDestroyed(const Value &V) {
  ConcurrentIRPhase::Impl &I = impl();
  if (!I.covers(V))
    return;
  std::lock_guard<std::mutex> Lock(I.UseLock);
  I.Values.erase(&V);
  I.CreatedConstants.erase(&V);
}

void ConcurrentIRAccess::constantRequested(Value &C, bool Created) {
  ConcurrentIRPhase::Impl &I = impl();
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
  ConcurrentIRPhase::Impl &I = impl();
  if (&M != &I.M)
    return false;
  std::lock_guard<std::recursive_mutex> Lock(I.ModuleLock);
  Result = cast_or_null<GlobalValue>(M.getValueSymbolTable().lookup(Name));
  if (InModuleInsert)
    return true;
  auto It = Result ? I.Created.find(Result) : I.Created.end();
  if (Result && It == I.Created.end())
    return true;
  // None, or a global the phase created: the serial run's answer is the same
  // unless a function before this one creates the global, which end()
  // rejects.
  uint64_t Now = currentKey();
  uint64_t &Latest = I.LookedUp[Name];
  Latest = std::max(Latest, Now);
  if (Result && It->second >= Now)
    Result = nullptr;
  return true;
}

bool ConcurrentIRAccess::getOrInsertFunction(Module &M, StringRef Name,
                                             FunctionType *Ty,
                                             AttributeList Attrs,
                                             FunctionCallee &Result) {
  ConcurrentIRPhase::Impl &I = impl();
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
  ConcurrentIRPhase::Impl &I = impl();
  if (&M == &I.M && !InModuleInsert)
    report_fatal_error("parallel IR phase: a pass changes the module's globals "
                       "other than by Module::getOrInsertFunction or by "
                       "creating global variables; it cannot run on several "
                       "threads");
}

ConcurrentIRAccess::GlobalListChange::GlobalListChange(const Module &M,
                                                       GlobalVariable &GV,
                                                       Kind Op) {
  ConcurrentIRPhase::Impl &I = impl();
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
