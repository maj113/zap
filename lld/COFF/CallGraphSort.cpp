//===- CallGraphSort.cpp --------------------------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
///
/// Sorts sections by the call graph profile with LLVM's Cache-Directed Sort
/// (CDSort), as ELF/CallGraphSort.cpp does: frequently executed code is placed
/// together to reduce i-TLB and i-cache misses.
///
//===----------------------------------------------------------------------===//

#include "CallGraphSort.h"
#include "COFFLinkerContext.h"
#include "InputFiles.h"
#include "SymbolTable.h"
#include "Symbols.h"
#include "llvm/Transforms/Utils/CodeLayout.h"

using namespace llvm;
using namespace lld;
using namespace lld::coff;

// Sort sections by the profile data of /call-graph-ordering-file or the
// objects' .llvm.call-graph-profile sections.
DenseMap<const SectionChunk *, int>
coff::computeCallGraphProfileOrder(COFFLinkerContext &ctx) {
  SmallVector<uint64_t, 0> funcSizes;
  SmallVector<uint64_t, 0> funcCounts;
  SmallVector<codelayout::EdgeCount, 0> callCounts;
  SmallVector<uint64_t, 0> callOffsets;
  SmallVector<const SectionChunk *, 0> sections;
  DenseMap<const SectionChunk *, size_t> secToNode;

  auto getOrCreateNode = [&](const SectionChunk *sc) -> size_t {
    auto res = secToNode.try_emplace(sc, sections.size());
    if (res.second) {
      sections.push_back(sc);
      funcSizes.push_back(sc->getSize());
      funcCounts.push_back(0);
    }
    return res.first->second;
  };

  // Create the graph.
  for (const auto &c : ctx.config.callGraphProfile) {
    const auto *fromSec = cast<SectionChunk>(c.first.first->repl);
    const auto *toSec = cast<SectionChunk>(c.first.second->repl);
    // Sections of different output sections cannot be placed together.
    if (ctx.getOutputSection(fromSec) != ctx.getOutputSection(toSec))
      continue;
    uint64_t weight = c.second;
    if (weight == 0)
      continue;
    size_t from = getOrCreateNode(fromSec);
    size_t to = getOrCreateNode(toSec);
    // Ignore self-edges (recursive calls).
    if (from == to)
      continue;
    callCounts.push_back({from, to, weight});
    // The profile has no call offsets: assume the middle of the caller.
    callOffsets.push_back((funcSizes[from] + 1) / 2);
    funcCounts[to] += weight;
  }

  std::vector<uint64_t> sortedSections = codelayout::computeCacheDirectedLayout(
      funcSizes, funcCounts, callCounts, callOffsets);

  // Sections are sorted by increasing order; absent sections have order 0 and
  // go last.
  DenseMap<const SectionChunk *, int> orderMap;
  int curOrder = INT_MIN;
  for (uint64_t secIdx : sortedSections)
    orderMap[sections[secIdx]] = curOrder++;

  if (!ctx.config.printSymbolOrder.empty()) {
    Error err = Error::success();
    raw_fd_ostream os(ctx.config.printSymbolOrder, err, sys::fs::OF_None);
    if (err) {
      Err(ctx) << "cannot open " << ctx.config.printSymbolOrder << ": "
               << std::move(err);
      return orderMap;
    }
    // The COMDAT symbols (not section symbols) of each section, in order.
    for (uint64_t secIdx : sortedSections) {
      const SectionChunk *sc = sections[secIdx];
      for (Symbol *sym : sc->file->getSymbols())
        if (auto *d = dyn_cast_or_null<DefinedCOFF>(sym))
          if (d->isCOMDAT && !d->getCOFFSymbol().isSection() &&
              sc == d->getChunk())
            os << sym->getName() << "\n";
    }
  }

  return orderMap;
}
