//===- llvm/Use.h - Definition of the Use class -----------------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
/// \file
///
/// This defines the Use class.  The Use class represents the operand of an
/// instruction or some other User instance which refers to a Value.  The Use
/// class keeps the "use list" of the referenced value up to date.
///
//===----------------------------------------------------------------------===//

#ifndef LLVM_IR_USE_H
#define LLVM_IR_USE_H

#include "llvm/Support/Compiler.h"

namespace llvm {

template <typename> struct simplify_type;
class AttributeList;
class ConcurrentIRPhase;
class FunctionCallee;
class Function;
class FunctionType;
class GlobalValue;
class GlobalVariable;
class Module;
class StringRef;
class Use;
class User;
class Value;

/// The ConcurrentIRPhase (llvm/IR/ConcurrentIRPhase.h) whose function this
/// thread runs passes on, or null.
inline LLVM_THREAD_LOCAL ConcurrentIRPhase *ActiveIRPhase = nullptr;

/// The hooks through which the IR keeps module-level state in the serial
/// order while a ConcurrentIRPhase runs (see llvm/IR/ConcurrentIRPhase.h).
struct ConcurrentIRAccess {
  LLVM_ABI static void addUse(Value &V, Use &U);
  LLVM_ABI static void removeUse(Use &U);
  LLVM_ABI static void swapUses(Use &A, Use &B);
  /// Whether the functions of the phase share \p V's use list; then \p Uses
  /// and \p Users are its uses and distinct users in the serial order.
  LLVM_ABI static bool countUses(const Value &V, unsigned &Uses,
                                 unsigned &Users);
  /// Whether the functions of the phase share \p V's use list; then
  /// \p Result is whether V has exactly \p N uses (at least \p N uses) in the
  /// serial order.
  LLVM_ABI static bool hasNUses(const Value &V, unsigned N, bool &Result);
  LLVM_ABI static bool hasNUsesOrMore(const Value &V, unsigned N,
                                      bool &Result);
  /// A fatal error if the functions of the phase share \p V's use list.
  LLVM_ABI static void walkUses(const Value &V);
  LLVM_ABI static void valueDestroyed(const Value &V);
  /// Module::getNamedValue; false if the phase does not cover \p M.
  LLVM_ABI static bool lookup(const Module &M, StringRef Name,
                              GlobalValue *&Result);
  /// Module::getOrInsertFunction; false if the phase does not cover \p M.
  LLVM_ABI static bool getOrInsertFunction(Module &M, StringRef Name,
                                           FunctionType *Ty,
                                           AttributeList Attrs,
                                           FunctionCallee &Result);
  /// A fatal error for any other change to \p M's global lists or tables.
  LLVM_ABI static void moduleListChanged(const Module &M);
  /// Held while a pass adds a global variable to a module's list (\p Op:
  /// Insert at the end, InsertBefore another) or takes one off (Remove,
  /// Erase): the list and the symbol table change under the phase's module
  /// lock, and the phase notes a variable it creates so that end() can give
  /// it the serial run's place and name. Variables the phase did not create
  /// stay where they are (a fatal error).
  struct GlobalListChange {
    enum Kind { Insert, InsertBefore, Remove, Erase };
    LLVM_ABI GlobalListChange(const Module &M, GlobalVariable &GV, Kind Op);
    LLVM_ABI ~GlobalListChange();
    GlobalListChange(const GlobalListChange &) = delete;
    GlobalListChange &operator=(const GlobalListChange &) = delete;

  private:
    void *Lock = nullptr;
    bool OuterInsert = false;
  };
  /// A fatal error if \p V is a global value of the phase's module: its name
  /// is in the module's symbol table, which other threads read.
  LLVM_ABI static void globalRenamed(const Value &V);
  /// A uniqued constant (or inline asm) was asked for (\p Created: and
  /// created).
  LLVM_ABI static void constantRequested(Value &C, bool Created);
  /// Constant::hasNLiveUses(N) for \p V; false if the phase does not share
  /// V's use list.
  LLVM_ABI static bool hasNLiveUses(const Value &V, unsigned N,
                                    bool &Result);
  /// The function the calling thread runs passes on in a phase, or null.
  LLVM_ABI static const Function *currentFunction();
  /// The phase's raw access to use lists.
  LLVM_ABI static Use *firstUse(const Value &V);
  LLVM_ABI static Use *nextUse(const Use &U);
  LLVM_ABI static void relinkUses(Value &V, Use *const *Order, unsigned N);
};

/// A Use represents the edge between a Value definition and its users.
///
/// This is notionally a two-dimensional linked list. It supports traversing
/// all of the uses for a particular value definition. It also supports jumping
/// directly to the used value when we arrive from the User's operands, and
/// jumping directly to the User when we arrive from the Value's uses.
class Use {
public:
  Use(const Use &U) = delete;

  /// Provide a fast substitute to std::swap<Use>
  /// that also works with less standard-compliant compilers
  LLVM_ABI void swap(Use &RHS);

private:
  /// Destructor - Only for zap()
  ~Use() { removeFromList(); }

  /// Constructor
  Use(User *Parent) : Parent(Parent) {}

public:
  friend class Value;
  friend class User;
  friend struct ConcurrentIRAccess;

  operator Value *() const { return Val; }
  Value *get() const { return Val; }

  /// Returns the User that contains this Use.
  ///
  /// For an instruction operand, for example, this will return the
  /// instruction.
  User *getUser() const { return Parent; }

  LLVM_ABI inline void set(Value *Val);

  LLVM_ABI inline Value *operator=(Value *RHS);
  LLVM_ABI inline const Use &operator=(const Use &RHS);

  Value *operator->() { return Val; }
  const Value *operator->() const { return Val; }

  Use *getNext() const { return Next; }

  /// Return the operand # of this use in its User.
  LLVM_ABI unsigned getOperandNo() const;

  /// Destroys Use operands when the number of operands of
  /// a User changes.
  LLVM_ABI static void zap(Use *Start, const Use *Stop, bool del = false);

private:

  Value *Val = nullptr;
  Use *Next = nullptr;
  Use **Prev = nullptr;
  User *Parent = nullptr;

  void addToList(Use **List) {
    Next = *List;
    if (Next)
      Next->Prev = &Next;
    Prev = List;
    *Prev = this;
  }

  void removeFromList() {
    // In a concurrent phase another thread may relink this use while it is in
    // a shared value's list, so Prev is read only under that list's lock. A
    // use is in a list only while it has a value.
    if (LLVM_UNLIKELY(ActiveIRPhase)) {
      if (Val)
        ConcurrentIRAccess::removeUse(*this);
      return;
    }
    if (Prev)
      unlinkFromList();
  }

  /// Exchanges the places of this use and \p RHS in their use lists.
  LLVM_ABI void swapLinks(Use &RHS);

  void unlinkFromList() {
    *Prev = Next;
    if (Next) {
      Next->Prev = Prev;
      Next = nullptr;
    }

    Prev = nullptr;
  }
};

/// Allow clients to treat uses just like values when using
/// casting operators.
template <> struct simplify_type<Use> {
  using SimpleType = Value *;

  static SimpleType getSimplifiedValue(Use &Val) { return Val.get(); }
};
template <> struct simplify_type<const Use> {
  using SimpleType = /*const*/ Value *;

  static SimpleType getSimplifiedValue(const Use &Val) { return Val.get(); }
};

template <> struct simplify_type<Use *> {
  using SimpleType = Value *;

  static SimpleType getSimplifiedValue(Use *Val) {
    return Val ? Val->get() : nullptr;
  }
};
template <> struct simplify_type<const Use *> {
  using SimpleType = /*const*/ Value *;

  static SimpleType getSimplifiedValue(const Use *Val) {
    return Val ? Val->get() : nullptr;
  }
};

} // end namespace llvm

#endif // LLVM_IR_USE_H
