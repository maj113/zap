//===- ThreadSafetyTraverse.h -----------------------------------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// This file defines comparison and printing for the Thread Safety TIL.
//
//===----------------------------------------------------------------------===//

#ifndef LLVM_CLANG_ANALYSIS_ANALYSES_THREADSAFETYTRAVERSE_H
#define LLVM_CLANG_ANALYSIS_ANALYSES_THREADSAFETYTRAVERSE_H

#include "clang/AST/Decl.h"
#include "clang/AST/Expr.h"
#include "clang/Analysis/Analyses/ThreadSafetyTIL.h"
#include "clang/Analysis/Analyses/ThreadSafetyUtil.h"
#include "clang/Basic/LLVM.h"
#include "llvm/ADT/StringRef.h"
#include "llvm/Support/Casting.h"
#include <cstdint>
#include <ostream>

namespace clang {
namespace threadSafety {
namespace til {

// Basic class for comparison operations over expressions.
template <typename Self>
class Comparator {
protected:
  Self *self() { return reinterpret_cast<Self *>(this); }

public:
  bool compare(const SExpr *E1, const SExpr *E2) {
    if (E1->opcode() != E2->opcode())
      return false;
    switch (E1->opcode()) {
#define TIL_OPCODE_DEF(X)                                                     \
    case COP_##X:                                                             \
      return cast<X>(E1)->compare(cast<X>(E2), *self());
#include "ThreadSafetyOps.def"
#undef TIL_OPCODE_DEF
    }
    return false;
  }
};

class EqualsComparator : public Comparator<EqualsComparator> {
public:
  // Result type for the comparison, e.g. bool for simple equality,
  // or int for lexigraphic comparison (-1, 0, 1).  Must have one value which
  // denotes "true".
  using CType = bool;

  CType trueResult() { return true; }
  bool notTrue(CType ct) { return !ct; }

  bool compareIntegers(uint64_t i, uint64_t j) { return i == j; }
  bool compareStrings (StringRef s, StringRef r) { return s == r; }
  bool comparePointers(const void* P, const void* Q) { return P == Q; }

  // TODO -- handle alpha-renaming of variables
  void enterScope(const Variable *V1, const Variable *V2) {}
  void leaveScope() {}

  bool compareVariableRefs(const Variable *V1, const Variable *V2) {
    return V1 == V2;
  }

  static bool compareExprs(const SExpr *E1, const SExpr* E2) {
    EqualsComparator Eq;
    return Eq.compare(E1, E2);
  }
};

class MatchComparator : public Comparator<MatchComparator> {
public:
  // Result type for the comparison, e.g. bool for simple equality,
  // or int for lexigraphic comparison (-1, 0, 1).  Must have one value which
  // denotes "true".
  using CType = bool;

  CType trueResult() { return true; }
  bool notTrue(CType ct) { return !ct; }

  bool compareIntegers(uint64_t i, uint64_t j) { return i == j; }
  bool compareStrings (StringRef s, StringRef r) { return s == r; }
  bool comparePointers(const void *P, const void *Q) { return P == Q; }

  bool compare(const SExpr *E1, const SExpr *E2) {
    // Wildcards match anything.
    if (E1->opcode() == COP_Wildcard || E2->opcode() == COP_Wildcard)
      return true;
    // otherwise normal equality.
    return Comparator::compare(E1, E2);
  }

  // TODO -- handle alpha-renaming of variables
  void enterScope(const Variable* V1, const Variable* V2) {}
  void leaveScope() {}

  bool compareVariableRefs(const Variable* V1, const Variable* V2) {
    return V1 == V2;
  }

  static bool compareExprs(const SExpr *E1, const SExpr* E2) {
    MatchComparator Matcher;
    return Matcher.compare(E1, E2);
  }
};

// Pretty printer for TIL expressions
template <typename Self, typename StreamType>
class PrettyPrinter {
public:
  static void print(const SExpr *E, StreamType &SS) {
    Self printer;
    printer.printSExpr(E, SS, Prec_MAX);
  }

protected:
  Self *self() { return reinterpret_cast<Self *>(this); }

  // TODO: further distinguish between binary operations.
  static const unsigned Prec_Atom = 0;
  static const unsigned Prec_Postfix = 1;
  static const unsigned Prec_Unary = 2;
  static const unsigned Prec_Binary = 3;
  static const unsigned Prec_Other = 4;
  static const unsigned Prec_Decl = 5;
  static const unsigned Prec_MAX = 6;

  // Return the precedence of a given node, for use in pretty printing.
  unsigned precedence(const SExpr *E) {
    switch (E->opcode()) {
      case COP_Undefined:  return Prec_Atom;
      case COP_Wildcard:   return Prec_Atom;

      case COP_Literal:    return Prec_Atom;
      case COP_LiteralPtr: return Prec_Atom;
      case COP_Variable:   return Prec_Atom;

      case COP_Apply:      return Prec_Postfix;
      case COP_SApply:     return Prec_Postfix;
      case COP_Project:    return Prec_Postfix;

      case COP_Call:       return Prec_Postfix;
      case COP_Load:       return Prec_Postfix;
      case COP_Store:      return Prec_Other;
      case COP_ArrayIndex: return Prec_Postfix;

      case COP_UnaryOp:    return Prec_Unary;
      case COP_BinaryOp:   return Prec_Binary;
      case COP_Cast:       return Prec_Atom;

      case COP_IfThenElse: return Prec_Other;
    }
    return Prec_MAX;
  }

  void printSExpr(const SExpr *E, StreamType &SS, unsigned P) {
    if (!E) {
      self()->printNull(SS);
      return;
    }
    if (self()->precedence(E) > P) {
      // Wrap expr in () if necessary.
      SS << "(";
      self()->printSExpr(E, SS, Prec_MAX);
      SS << ")";
      return;
    }

    switch (E->opcode()) {
#define TIL_OPCODE_DEF(X)                                                  \
    case COP_##X:                                                          \
      self()->print##X(cast<X>(E), SS);                                    \
      return;
#include "ThreadSafetyOps.def"
#undef TIL_OPCODE_DEF
    }
  }

  void printNull(StreamType &SS) {
    SS << "#null";
  }

  void printUndefined(const Undefined *E, StreamType &SS) {
    SS << "#undefined";
  }

  void printWildcard(const Wildcard *E, StreamType &SS) {
    SS << "*";
  }

  void printLiteral(const Literal *E, StreamType &SS) {
    ValueType VT = E->valueType();
    switch (VT.Base) {
    case ValueType::BT_Bool:
      if (E->as<bool>().value())
        SS << "true";
      else
        SS << "false";
      return;
    case ValueType::BT_Char:
      CharacterLiteral::print(E->as<char32_t>().value(),
                              CharacterLiteralKind::UTF32, SS);
      return;
    case ValueType::BT_SInt:
      SS << E->as<int64_t>().value();
      return;
    case ValueType::BT_UInt:
      SS << E->as<uint64_t>().value();
      return;
    case ValueType::BT_String:
      SS << '\"' << E->as<StringRef>().value() << '\"';
      return;
    case ValueType::BT_NullPointer:
      assert(E->as<std::nullptr_t>().value() == nullptr);
      SS << "nullptr";
      return;
    }
    llvm_unreachable("Invalid BaseType");
  }

  void printLiteralPtr(const LiteralPtr *E, StreamType &SS) {
    if (const NamedDecl *D = E->clangDecl())
      SS << D->getNameAsString();
    else
      SS << "<temporary>";
  }

  // The only variable is the self variable.
  void printVariable(const Variable *V, StreamType &SS) {
    assert(V->kind() == Variable::VK_SFun && "unexpected variable");
    SS << "this";
  }

  void printApply(const Apply *E, StreamType &SS, bool sugared = false) {
    const SExpr *F = E->fun();
    if (F->opcode() == COP_Apply) {
      printApply(cast<Apply>(F), SS, true);
      SS << ", ";
    } else {
      self()->printSExpr(F, SS, Prec_Postfix);
      SS << "(";
    }
    self()->printSExpr(E->arg(), SS, Prec_MAX);
    if (!sugared)
      SS << ")$";
  }

  void printSApply(const SApply *E, StreamType &SS) {
    self()->printSExpr(E->sfun(), SS, Prec_Postfix);
    if (E->isDelegation()) {
      SS << "@(";
      self()->printSExpr(E->arg(), SS, Prec_MAX);
      SS << ")";
    }
  }

  // An anonymous struct/union member has no name to print. This includes the
  // implicit member -fms-extensions adds for a tagged anonymous struct.
  static bool isAnonymousProjection(const Project *E) {
    return E->clangDecl()->getDeclName().isEmpty();
  }

  // Qualify with the nearest named record, skipping anonymous ones.
  static void printQualifiedSlotName(const Project *E, StreamType &SS) {
    const DeclContext *DC = E->clangDecl()->getDeclContext();
    while (const auto *RD = dyn_cast<RecordDecl>(DC)) {
      if (!RD->isAnonymousStructOrUnion())
        break;
      DC = RD->getParent();
    }
    if (const auto *ND = dyn_cast<NamedDecl>(DC)) {
      ND->printQualifiedName(SS);
      SS << "::";
    }
    SS << E->slotName();
  }

  static void printSlotName(const Project *E, StreamType &SS) {
    if (E->isQualified())
      printQualifiedSlotName(E, SS);
    else
      SS << E->slotName();
  }

  void printProject(const Project *E, StreamType &SS) {
    if (isAnonymousProjection(E)) {
      self()->printSExpr(E->record(), SS, Prec_Postfix);
      return;
    }
    // Skip anonymous members below this one too, keeping any arrow that
    // reached them, so that "s-><anon>.lock" prints as "s->lock".
    bool Arrow = E->isArrow();
    const SExpr *Rec = E->record();
    while (const auto *SAP = dyn_cast<SApply>(Rec)) {
      const auto *P = dyn_cast<Project>(SAP->sfun());
      if (!P || !isAnonymousProjection(P))
        break;
      Arrow |= P->isArrow();
      Rec = P->record();
    }
    // Print only the field when the record has no name: `this` in C style, or
    // the unnamed object of a namespace-scope anonymous union.
    if (const auto *SAP = dyn_cast<SApply>(Rec)) {
      const auto *V = dyn_cast<Variable>(SAP->sfun());
      const auto *L = dyn_cast<LiteralPtr>(SAP->sfun());
      if ((V && V->kind() == Variable::VK_SFun) ||
          (L && L->clangDecl() && L->clangDecl()->getDeclName().isEmpty())) {
        printSlotName(E, SS);
        return;
      }
    }
    if (isa<Wildcard>(Rec)) {
      // handle existentials
      SS << "&";
      printQualifiedSlotName(E, SS);
      return;
    }
    self()->printSExpr(Rec, SS, Prec_Postfix);
    if (Arrow)
      SS << "->";
    else
      SS << ".";
    printSlotName(E, SS);
  }

  void printCall(const Call *E, StreamType &SS) {
    const SExpr *T = E->target();
    if (T->opcode() == COP_Apply) {
      self()->printApply(cast<Apply>(T), SS, true);
      SS << ")";
    }
    else {
      self()->printSExpr(T, SS, Prec_Postfix);
      SS << "()";
    }
  }

  void printLoad(const Load *E, StreamType &SS) {
    self()->printSExpr(E->pointer(), SS, Prec_Postfix);
  }

  void printStore(const Store *E, StreamType &SS) {
    self()->printSExpr(E->destination(), SS, Prec_Other-1);
    SS << " := ";
    self()->printSExpr(E->source(), SS, Prec_Other-1);
  }

  void printArrayIndex(const ArrayIndex *E, StreamType &SS) {
    self()->printSExpr(E->array(), SS, Prec_Postfix);
    SS << "[";
    self()->printSExpr(E->index(), SS, Prec_MAX);
    SS << "]";
  }

  void printUnaryOp(const UnaryOp *E, StreamType &SS) {
    SS << getUnaryOpcodeString(E->unaryOpcode());
    self()->printSExpr(E->expr(), SS, Prec_Unary);
  }

  void printBinaryOp(const BinaryOp *E, StreamType &SS) {
    self()->printSExpr(E->expr0(), SS, Prec_Binary-1);
    SS << " " << getBinaryOpcodeString(E->binaryOpcode()) << " ";
    self()->printSExpr(E->expr1(), SS, Prec_Binary-1);
  }

  void printCast(const Cast *E, StreamType &SS) {
    self()->printSExpr(E->expr(), SS, Prec_Unary);
  }

  void printIfThenElse(const IfThenElse *E, StreamType &SS) {
    printSExpr(E->condition(), SS, Prec_Unary);
    SS << " ? ";
    printSExpr(E->thenExpr(), SS, Prec_Unary);
    SS << " : ";
    printSExpr(E->elseExpr(), SS, Prec_Unary);
  }
};

class StdPrinter : public PrettyPrinter<StdPrinter, llvm::raw_ostream> {};

} // namespace til
} // namespace threadSafety
} // namespace clang

#endif // LLVM_CLANG_ANALYSIS_ANALYSES_THREADSAFETYTRAVERSE_H
