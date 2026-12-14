//===- DAGISelEmitter.cpp - Generate an instruction selector --------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// This tablegen backend emits a DAG instruction selector.
//
//===----------------------------------------------------------------------===//

#include "Common/CodeGenDAGPatterns.h"
#include "Common/CodeGenInstruction.h"
#include "Common/CodeGenTarget.h"
#include "DAGISelMatcher.h"
#include "llvm/Support/Debug.h"
#include "llvm/TableGen/Record.h"
#include "llvm/TableGen/TableGenBackend.h"
using namespace llvm;

#define DEBUG_TYPE "dag-isel-emitter"

namespace {
/// DAGISelEmitter - The top-level class which coordinates construction
/// and emission of the instruction selector.
class DAGISelEmitter {
  const CodeGenDAGPatterns CGP;

public:
  explicit DAGISelEmitter(const RecordKeeper &R) : CGP(R) {}
  void run(raw_ostream &OS);
};
} // End anonymous namespace

//===----------------------------------------------------------------------===//
// DAGISelEmitter Helper methods
//

/// Compute the number of instructions for this pattern.
/// This is a temporary hack.  We should really include the instruction
/// latencies in this calculation.
static unsigned getResultPatternCost(const TreePatternNode &P,
                                     const CodeGenDAGPatterns &CGP) {
  if (P.isLeaf())
    return 0;

  unsigned Cost = 0;
  const Record *Op = P.getOperator();
  if (Op->isSubClassOf("Instruction")) {
    Cost++;
    const CodeGenInstruction &II = CGP.getTargetInfo().getInstruction(Op);
    if (II.usesCustomInserter)
      Cost += 10;
  }
  for (const TreePatternNode &Child : P.children())
    Cost += getResultPatternCost(Child, CGP);
  return Cost;
}

/// getResultPatternCodeSize - Compute the code size of instructions for this
/// pattern.
static unsigned getResultPatternSize(const TreePatternNode &P,
                                     const CodeGenDAGPatterns &CGP) {
  if (P.isLeaf())
    return 0;

  unsigned Cost = 0;
  const Record *Op = P.getOperator();
  if (Op->isSubClassOf("Instruction")) {
    Cost += Op->getValueAsInt("CodeSize");
  }
  for (const TreePatternNode &Child : P.children())
    Cost += getResultPatternSize(Child, CGP);
  return Cost;
}

namespace {
// The sort key of a pattern, computed once per pattern (the comparison used to
// recompute the pattern sizes and costs, recursively, in every comparison).
struct PatternSortKey {
  const PatternToMatch *Pattern;
  bool IsVector;
  bool IsFP;
  int Complexity;
  unsigned Cost;
  unsigned Size;
};

PatternSortKey makeSortKey(const PatternToMatch &P,
                           const CodeGenDAGPatterns &CGP) {
  PatternSortKey K = {&P, false, false, P.getPatternComplexity(CGP),
                      getResultPatternCost(P.getDstPattern(), CGP),
                      getResultPatternSize(P.getDstPattern(), CGP)};
  const TreePatternNode &T = P.getSrcPattern();
  if (T.getNumTypes() != 0) {
    for (auto [_, VT] : T.getType(0)) {
      K.IsVector |= VT.isVector();
      K.IsFP |= VT.isFloatingPoint();
    }
  }
  return K;
}

// Return true if we prefer to match LHS before RHS: scalar integer before
// floating point before vector patterns, then maximal patterns first and the
// lowest cost within a complexity first.
bool preferPattern(const PatternSortKey &LHS, const PatternSortKey &RHS) {
  if (LHS.IsVector != RHS.IsVector)
    return RHS.IsVector;
  if (LHS.IsFP != RHS.IsFP)
    return RHS.IsFP;
  // Prefer patterns that cover more nodes in the input.
  if (LHS.Complexity != RHS.Complexity)
    return LHS.Complexity > RHS.Complexity;
  // Then the cheaper and the smaller generated instructions.
  if (LHS.Cost != RHS.Cost)
    return LHS.Cost < RHS.Cost;
  if (LHS.Size != RHS.Size)
    return LHS.Size < RHS.Size;
  // Then the UID of the pattern, to reflect source order. It is not unique (a
  // source pattern can resolve into several match patterns through alternative
  // fragments), so the sort must be stable for deterministic output.
  return LHS.Pattern->getID() < RHS.Pattern->getID();
}
} // End anonymous namespace

void DAGISelEmitter::run(raw_ostream &OS) {
  emitSourceFileHeader("DAG Instruction Selector for the " +
                           CGP.getTargetInfo().getName().str() + " target",
                       OS);

  OS << "// *** NOTE: This file is #included into the middle of the target\n"
     << "// *** instruction selector class.  These functions are really "
     << "methods.\n\n";

  OS << "// If GET_DAGISEL_DECL is #defined with any value, only function\n"
        "// declarations will be included when this file is included.\n"
        "// If GET_DAGISEL_BODY is #defined, its value should be the name of\n"
        "// the instruction selector class. Function bodies will be emitted\n"
        "// and each function's name will be qualified with the name of the\n"
        "// class.\n"
        "//\n"
        "// When neither of the GET_DAGISEL* macros is defined, the functions\n"
        "// are emitted inline.\n\n";

  LLVM_DEBUG(dbgs() << "\n\nALL PATTERNS TO MATCH:\n\n";
             for (CodeGenDAGPatterns::ptm_iterator I = CGP.ptm_begin(),
                  E = CGP.ptm_end();
                  I != E; ++I) {
               dbgs() << "PATTERN: ";
               I->getSrcPattern().dump();
               dbgs() << "\nRESULT:  ";
               I->getDstPattern().dump();
               dbgs() << "\n";
             });

  // We want to process the matches in order of minimal cost.  Sort the patterns
  // so the least cost one is at the start.
  SmallVector<PatternSortKey, 0> Patterns;
  Patterns.reserve(llvm::size(CGP.ptms()));
  for (const PatternToMatch &PTM : CGP.ptms())
    Patterns.push_back(makeSortKey(PTM, CGP));
  llvm::stable_sort(Patterns, preferPattern);

  // Convert each variant of each pattern into a Matcher.
  SmallVector<MatcherList, 0> PatternMatchers;
  for (const PatternSortKey &Key : Patterns) {
    for (unsigned Variant = 0;; ++Variant) {
      MatcherList ML = ConvertPatternToMatcherList(*Key.Pattern, Variant, CGP);
      if (ML.empty())
        break;
      PatternMatchers.push_back(std::move(ML));
    }
  }

  MatcherList Matchers;
  Matchers.push_front(new ScopeMatcher(std::move(PatternMatchers)));

  OptimizeMatcher(Matchers, CGP);

  // Matchers->dump();

  EmitMatcherTable(Matchers, CGP, OS);
}

static TableGen::Emitter::OptClass<DAGISelEmitter>
    X("gen-dag-isel", "Generate a DAG instruction selector");
