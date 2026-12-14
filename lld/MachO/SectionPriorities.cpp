//===- SectionPriorities.cpp ----------------------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
///
/// Section priorities from the order file, balanced partitioning or the call
/// graph profile; the call graph is laid out with LLVM's Cache-Directed Sort
/// (CDSort), as ELF/CallGraphSort.cpp does.
///
//===----------------------------------------------------------------------===//

#include "SectionPriorities.h"
#include "BPSectionOrderer.h"
#include "Config.h"
#include "InputFiles.h"
#include "Symbols.h"
#include "Target.h"

#include "lld/Common/Args.h"
#include "lld/Common/CommonLinkerContext.h"
#include "lld/Common/ErrorHandler.h"
#include "lld/Common/Utils.h"
#include "llvm/ADT/DenseMap.h"
#include "llvm/ADT/MapVector.h"
#include "llvm/Support/Path.h"
#include "llvm/Support/raw_ostream.h"
#include "llvm/Support/xxhash.h"
#include "llvm/Transforms/Utils/CodeLayout.h"

using namespace llvm;
using namespace llvm::MachO;
using namespace llvm::sys;
using namespace lld;
using namespace lld::macho;

LLVM_NO_DESTROY PriorityBuilder macho::priorityBuilder;

// Sort sections by the profile data of the __LLVM,__cg_profile sections with
// the Cache-Directed Sort algorithm.
static DenseMap<const InputSection *, int>
computeCallGraphProfileOrder(const MapVector<SectionPair, uint64_t> &profile) {
  SmallVector<uint64_t, 0> funcSizes;
  SmallVector<uint64_t, 0> funcCounts;
  SmallVector<codelayout::EdgeCount, 0> callCounts;
  SmallVector<uint64_t, 0> callOffsets;
  SmallVector<const InputSection *, 0> sections;
  DenseMap<const InputSection *, size_t> secToNode;

  auto getOrCreateNode = [&](const InputSection *isec) -> size_t {
    auto res = secToNode.try_emplace(isec, sections.size());
    if (res.second) {
      sections.push_back(isec);
      funcSizes.push_back(isec->getSize());
      funcCounts.push_back(0);
    }
    return res.first->second;
  };

  // Create the graph.
  for (const std::pair<SectionPair, uint64_t> &c : profile) {
    const auto fromSec = c.first.first->canonical();
    const auto toSec = c.first.second->canonical();
    // Sections of different output sections cannot be placed together.
    if (fromSec->parent != toSec->parent)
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

  // Absent sections have priority 0 and are placed after these.
  DenseMap<const InputSection *, int> orderMap;
  int curOrder = -static_cast<int>(sortedSections.size());
  for (uint64_t secIdx : sortedSections)
    orderMap[sections[secIdx]] = curOrder++;

  if (!config->printSymbolOrder.empty()) {
    std::error_code ec;
    raw_fd_ostream os(config->printSymbolOrder, ec, sys::fs::OF_None);
    if (ec) {
      error("cannot open " + config->printSymbolOrder + ": " + ec.message());
      return orderMap;
    }
    // The Defined symbols of each section, in order.
    for (uint64_t secIdx : sortedSections) {
      const InputSection *isec = sections[secIdx];
      for (Symbol *sym : isec->getFile()->symbols)
        if (auto *d = dyn_cast_or_null<Defined>(sym))
          if (d->isec() == isec)
            os << sym->getName() << "\n";
    }
  }

  return orderMap;
}

void macho::PriorityBuilder::SymbolPriorityEntry::setPriority(
    int priority, StringRef objectFile) {
  if (!objectFile.empty())
    objectFiles.try_emplace(objectFile, priority);
  else
    anyObjectFile = std::min(anyObjectFile, priority);
}

int macho::PriorityBuilder::SymbolPriorityEntry::getPriority(
    const InputFile *f) const {
  if (!f)
    return anyObjectFile;
  // We don't use toString(InputFile *) here because it returns the full path
  // for object files, and we only want the basename.
  StringRef basename = path::filename(f->getName());
  StringRef filename =
      f->archiveName.empty()
          ? basename
          : saver().save(path::filename(f->archiveName) + "(" + basename + ")");
  return std::min(objectFiles.lookup(filename), anyObjectFile);
}

std::optional<int>
macho::PriorityBuilder::getCStringPriority(uint32_t hash,
                                           const InputFile *f) const {
  auto it = cStringPriorities.find(hash);
  if (it == cStringPriorities.end())
    return std::nullopt;
  return it->second.getPriority(f);
}

std::optional<int>
macho::PriorityBuilder::getSymbolPriority(const Defined *sym) const {
  if (sym->isAbsolute())
    return std::nullopt;
  auto it = priorities.find(utils::getRootSymbol(sym->getName()));
  if (it == priorities.end())
    return std::nullopt;
  return it->second.getPriority(sym->isec()->getFile());
}

void macho::PriorityBuilder::extractCallGraphProfile() {
  bool hasOrderFile = !priorities.empty();
  for (const InputFile *file : inputFiles) {
    auto *obj = dyn_cast_or_null<ObjFile>(file);
    if (!obj)
      continue;
    for (const CallGraphEntry &entry : obj->callGraph) {
      auto *fromSym = dyn_cast_or_null<Defined>(obj->symbols[entry.fromIndex]);
      auto *toSym = dyn_cast_or_null<Defined>(obj->symbols[entry.toIndex]);
      if (fromSym && toSym &&
          (!hasOrderFile ||
           (!getSymbolPriority(fromSym) && !getSymbolPriority(toSym))))
        callGraphProfile[{fromSym->isec(), toSym->isec()}] += entry.count;
    }
  }
}

void macho::PriorityBuilder::parseOrderFile(StringRef path) {
  std::optional<MemoryBufferRef> buffer = readFile(path);
  if (!buffer) {
    error("Could not read order file at " + path);
    return;
  }

  int prio = std::numeric_limits<int>::min();
  MemoryBufferRef mbref = *buffer;
  for (StringRef line : args::getLines(mbref)) {
    StringRef objectFile;
    line = line.take_until([](char c) { return c == '#'; }); // ignore comments
    line = line.ltrim();

    CPUType cpuType = StringSwitch<CPUType>(line)
                          .StartsWith("x86_64:", CPU_TYPE_X86_64)
                          .StartsWith("arm64:", CPU_TYPE_ARM64)
                          .Default(CPU_TYPE_ANY);

    if (cpuType != CPU_TYPE_ANY && cpuType != target->cpuType)
      continue;
    // Drop the CPU type as well as the colon
    if (cpuType != CPU_TYPE_ANY)
      line = line.drop_until([](char c) { return c == ':'; }).drop_front();

    constexpr std::array<StringRef, 2> fileEnds = {".o:", ".o):"};
    for (StringRef fileEnd : fileEnds) {
      size_t pos = line.find(fileEnd);
      if (pos != StringRef::npos) {
        // Split the string around the colon
        objectFile = line.take_front(pos + fileEnd.size() - 1);
        line = line.drop_front(pos + fileEnd.size());
        break;
      }
    }

    // The rest of the line is either <symbol name> or
    // cStringEntryPrefix<cstring hash>
    line = line.trim();
    if (line.consume_front(cStringEntryPrefix)) {
      uint32_t hash = 0;
      // Only accept hex (0x prefix) or decimal format
      if (line.consume_front_insensitive("0x") ? !line.getAsInteger(16, hash)
                                               : !line.getAsInteger(10, hash))
        cStringPriorities[hash].setPriority(prio, objectFile);
    } else {
      StringRef symbol = utils::getRootSymbol(line);
      if (!symbol.empty())
        priorities[symbol].setPriority(prio, objectFile);
    }

    ++prio;
  }
}

DenseMap<const InputSection *, int>
macho::PriorityBuilder::buildInputSectionPriorities() {
  DenseMap<const InputSection *, int> sectionPriorities;
  if (config->bpStartupFunctionSort || config->bpFunctionOrderForCompression ||
      config->bpDataOrderForCompression ||
      !config->bpCompressionSortSpecs.empty()) {
    sectionPriorities = runBalancedPartitioning(
        config->bpStartupFunctionSort ? config->irpgoProfilePath : "",
        config->bpCompressionSortSpecs, config->bpFunctionOrderForCompression,
        config->bpDataOrderForCompression,
        config->bpCompressionSortStartupFunctions,
        config->bpVerboseSectionOrderer);
  } else if (config->callGraphProfileSort) {
    sectionPriorities = computeCallGraphProfileOrder(callGraphProfile);
  }

  if (priorities.empty())
    return sectionPriorities;

  auto addSym = [&](const Defined *sym) {
    std::optional<int> symbolPriority = getSymbolPriority(sym);
    if (!symbolPriority)
      return;
    auto *isec = sym->isec();
    int &priority = sectionPriorities[isec];
    priority = std::min(priority, *symbolPriority);
    // Order file takes precedence over cold partitioning.
    isec->isCold = false;
  };

  // TODO: Make sure this handles weak symbols correctly.
  for (const InputFile *file : inputFiles) {
    if (isa<ObjFile>(file))
      for (Symbol *sym : file->symbols)
        if (auto *d = dyn_cast_or_null<Defined>(sym))
          addSym(d);
  }

  return sectionPriorities;
}

void macho::PriorityBuilder::forEachStringPiece(
    ArrayRef<CStringInputSection *> inputs,
    function_ref<void(CStringInputSection &, StringPiece &, size_t)> f,
    bool forceInputOrder, bool computeHash) const {
  std::vector<std::tuple<int, CStringInputSection *, size_t>> orderedPieces;
  std::vector<std::pair<CStringInputSection *, size_t>> unorderedPieces;
  for (CStringInputSection *isec : inputs) {
    for (const auto &[stringPieceIdx, piece] : llvm::enumerate(isec->pieces)) {
      if (!piece.live)
        continue;
      // Process pieces in input order if we have no cstrings in our orderfile
      if (forceInputOrder || cStringPriorities.empty()) {
        f(*isec, piece, stringPieceIdx);
        continue;
      }
      uint32_t hash =
          computeHash
              ? (xxh3_64bits(isec->getStringRef(stringPieceIdx)) & 0x7fffffff)
              : piece.hash;
      if (auto priority = getCStringPriority(hash, isec->getFile()))
        orderedPieces.emplace_back(*priority, isec, stringPieceIdx);
      else
        unorderedPieces.emplace_back(isec, stringPieceIdx);
    }
  }
  if (orderedPieces.empty() && unorderedPieces.empty())
    return;
  llvm::stable_sort(orderedPieces, [](const auto &left, const auto &right) {
    return std::get<0>(left) < std::get<0>(right);
  });
  for (auto &[priority, isec, pieceIdx] : orderedPieces)
    f(*isec, isec->pieces[pieceIdx], pieceIdx);
  // TODO: Add option to order the remaining cstrings for compression
  for (auto &[isec, pieceIdx] : unorderedPieces)
    f(*isec, isec->pieces[pieceIdx], pieceIdx);
}
