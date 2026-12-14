//===- MapFile.cpp --------------------------------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// This file implements the -Map option. It shows lists in order and
// hierarchically the output sections, input sections, input files and
// symbol:
//
//   Address  Size     Align Out     In      Symbol
//   00201000 00000015     4 .text
//   00201000 0000000e     4         test.o:(.text)
//   0020100e 00000000     0                 local
//   00201005 00000000     0                 f(int)
//
//===----------------------------------------------------------------------===//

#include "MapFile.h"
#include "InputFiles.h"
#include "LinkerScript.h"
#include "OutputSections.h"
#include "Symbols.h"
#include "SyntheticSections.h"
#include "llvm/ADT/MapVector.h"
#include "llvm/ADT/SetVector.h"
#include "llvm/Demangle/Demangle.h"
#include "llvm/Support/Parallel.h"
#include "llvm/Support/raw_ostream.h"

using namespace llvm;
using namespace llvm::object;
using namespace lld;
using namespace lld::elf;

static constexpr char indent8[] = "        ";          // 8 spaces
static constexpr char indent16[] = "                "; // 16 spaces

// Writes v right-aligned in at least width characters, in hex (lower case),
// ending at end; returns the first character written.
static char *writeHexBack(char *end, uint64_t v, int width) {
  char *p = end;
  do {
    *--p = "0123456789abcdef"[v & 15];
    v >>= 4;
  } while (v);
  while (end - p < width)
    *--p = ' ';
  return p;
}

// Print out the first four columns of a line: printf's
// "%16llx %16llx %8llx %5lld ".
static void writeHeader(Ctx &ctx, raw_ostream &os, uint64_t vma, uint64_t lma,
                        uint64_t size, uint64_t align) {
  char buf[80]; // 3 x 16 hex digits, 20 for the alignment, 4 spaces
  char *end = buf + sizeof(buf);
  char *p = end;
  *--p = ' ';
  int64_t a = align;
  uint64_t mag = a < 0 ? 0 - uint64_t(a) : uint64_t(a);
  char *alignEnd = p;
  do {
    *--p = char('0' + mag % 10);
    mag /= 10;
  } while (mag);
  if (a < 0)
    *--p = '-';
  while (alignEnd - p < 5)
    *--p = ' ';
  *--p = ' ';
  p = writeHexBack(p, size, 8);
  *--p = ' ';
  p = writeHexBack(p, lma, 16);
  *--p = ' ';
  p = writeHexBack(p, vma, 16);
  os.write(p, end - p);
}

// Returns a list of all symbols that we want to print out.
static SmallVector<Defined *, 0> getSymbols(Ctx &ctx) {
  SmallVector<Defined *, 0> v;
  for (ELFFileBase *file : ctx.objectFiles)
    for (Symbol *b : file->getSymbols())
      if (auto *dr = dyn_cast<Defined>(b))
        if (!dr->isSection() && dr->section && dr->section->isLive() &&
            (dr->file == file || dr->hasFlag(NEEDS_COPY) ||
             (isa<SyntheticSection>(dr->section) &&
              cast<SyntheticSection>(dr->section)->bss)))
          v.push_back(dr);
  return v;
}

// The symbols to print, grouped by section (in no particular order of the
// sections) and sorted by address within a section, and their lines.
struct SectionSyms {
  // Sorted by (key, index): first (symbol, unused) to drop duplicates, then
  // (section, address).
  struct Entry {
    uint64_t key[2];
    size_t index; // in getSymbols' order: ties keep it
    Defined *sym;
  };
  static constexpr size_t shardSize = 1024;

  SmallVector<Entry, 0> entries;
  // The lines of entries, formatted in parallel, shardSize entries per shard;
  // ends[i] is the end of entry i's line within its shard.
  SmallVector<SmallString<0>, 0> shards;
  SmallVector<uint32_t, 0> ends;

  // Writes the lines of the symbols of sec.
  void write(raw_ostream &os, const SectionBase *sec) const {
    const Entry *it =
        llvm::lower_bound(entries, uint64_t(uintptr_t(sec)),
                          [](const Entry &e, uint64_t s) { return e.key[0] < s; });
    size_t i = it - entries.begin(), e = i;
    while (e != entries.size() && entries[e].key[0] == uint64_t(uintptr_t(sec)))
      ++e;
    while (i != e) {
      size_t shard = i / shardSize;
      size_t last = std::min(e, (shard + 1) * shardSize);
      size_t begin = i % shardSize ? ends[i - 1] : 0;
      os << StringRef(shards[shard]).slice(begin, ends[last - 1]);
      i = last;
    }
  }
};

// Writes a symbol's name, demangled with --demangle, and its version suffix.
static void writeSymbolName(Ctx &ctx, raw_ostream &os, const Symbol &sym,
                            DemangleBuffer &buf) {
  StringRef name = sym.getName();
  if (ctx.arg.demangle)
    os << demangle(std::string_view(name.data(), name.size()), buf);
  else
    os << name;
  const char *suffix = sym.getVersionSuffix();
  if (*suffix == '@')
    os << suffix;
}

static SectionSyms getSectionSyms(Ctx &ctx, ArrayRef<Defined *> syms) {
  using Entry = SectionSyms::Entry;
  SectionSyms ret;
  ret.entries.resize(syms.size());
  for (size_t i = 0, e = syms.size(); i != e; ++i)
    ret.entries[i] = {{uint64_t(uintptr_t(syms[i])), 0}, i, syms[i]};
  auto less = [](const Entry &a, const Entry &b) {
    if (a.key[0] != b.key[0])
      return a.key[0] < b.key[0];
    if (a.key[1] != b.key[1])
      return a.key[1] < b.key[1];
    return a.index < b.index;
  };

  // Deduplicate symbols which need a canonical PLT entry/copy relocation,
  // keeping the first.
  llvm::sort(ret.entries, less);
  ret.entries.erase(llvm::unique(ret.entries,
                                 [](const Entry &a, const Entry &b) {
                                   return a.sym == b.sym;
                                 }),
                    ret.entries.end());

  // Sort symbols by address. We want to print out symbols in the order in the
  // output file rather than the order they appeared in the input files.
  parallelFor(0, ret.entries.size(), [&](size_t i) {
    Entry &e = ret.entries[i];
    e.key[0] = uint64_t(uintptr_t(e.sym->section));
    e.key[1] = e.sym->getVA(ctx);
  });
  llvm::sort(ret.entries, less);

  // Demangling symbols is slow, so the lines are formatted in parallel.
  size_t n = ret.entries.size();
  ret.shards.resize((n + SectionSyms::shardSize - 1) / SectionSyms::shardSize);
  ret.ends.resize(n);
  parallelFor(0, ret.shards.size(), [&](size_t shard) {
    size_t end = std::min(n, (shard + 1) * SectionSyms::shardSize);
    // A line is 66 bytes of header, indent and newline plus the name; an
    // Itanium name demangles to about twice its length (the reference app's Linux
    // client: 50 bytes mangled, 94 demangled on average).
    size_t estimate = 0;
    for (size_t i = shard * SectionSyms::shardSize; i != end; ++i)
      estimate += 66 + 2 * ret.entries[i].sym->getName().size();
    ret.shards[shard].reserve(estimate);
    raw_svector_ostream os(ret.shards[shard]);
    DemangleBuffer demangled;
    for (size_t i = shard * SectionSyms::shardSize; i != end; ++i) {
      const Entry &e = ret.entries[i];
      OutputSection *osec = e.sym->getOutputSection();
      uint64_t lma = osec ? osec->getLMA() + e.key[1] - osec->getVA(0) : 0;
      writeHeader(ctx, os, e.key[1], lma, e.sym->getSize(), 1);
      os << indent16;
      writeSymbolName(ctx, os, *e.sym, demangled);
      os << '\n';
      ret.ends[i] = os.tell();
    }
  });
  return ret;
}

// Print .eh_frame contents. Since the section consists of EhSectionPieces,
// we need a specialized printer for that section.
//
// .eh_frame tend to contain a lot of section pieces that are contiguous
// both in input file and output file. Such pieces are squashed before
// being displayed to make output compact.
static void printEhFrame(Ctx &ctx, raw_ostream &os, const EhFrameSection *sec) {
  struct Piece {
    const EhInputSection *sec;
    uint64_t inputOff, outputOff, size;
  };
  SmallVector<Piece, 0> pieces;
  auto add = [&](const EhInputSection *s, const EhSectionPiece &p) {
    if (p.outputOff == -1)
      return;
    // If P is adjacent to Last, squash the two.
    if (!pieces.empty()) {
      Piece &last = pieces.back();
      if (last.sec == s && last.inputOff + last.size == p.inputOff &&
          last.outputOff + last.size == uint64_t(p.outputOff)) {
        last.size += p.size;
        return;
      }
    }
    pieces.push_back({s, p.inputOff, uint64_t(p.outputOff), p.size});
  };

  // Gather section pieces in output order.
  for (const EhInputSection *s : sec->sections)
    for (const EhSectionPiece &cie : s->cies)
      add(s, cie);
  for (const EhInputSection *s : sec->sections)
    for (const EhSectionPiece &fde : s->fdes)
      add(s, fde);

  // Print out section pieces.
  const OutputSection *osec = sec->getOutputSection();
  for (const Piece &p : pieces) {
    writeHeader(ctx, os, osec->addr + p.outputOff, osec->getLMA() + p.outputOff,
                p.size, 1);
    os << indent8 << toStr(ctx, p.sec->file) << ":(" << p.sec->name << "+0x"
       << Twine::utohexstr(p.inputOff) + ")\n";
  }
}

static void writeMapFile(Ctx &ctx, raw_fd_ostream &os) {
  // Collect symbol info that we want to print out.
  SectionSyms sectionSyms = getSectionSyms(ctx, getSymbols(ctx));

  // Print out the header line.
  int w = 16;
  os << right_justify("VMA", w) << ' ' << right_justify("LMA", w)
     << "     Size Align Out     In      Symbol\n";

  OutputSection *osec = nullptr;
  // The name of the file of the input section printed last.
  const InputFile *lastFile = nullptr;
  std::string lastFileStr = toStr(ctx, lastFile);
  for (SectionCommand *cmd : ctx.script->sectionCommands) {
    if (auto *assign = dyn_cast<SymbolAssignment>(cmd)) {
      if (assign->provide && !assign->sym)
        continue;
      uint64_t lma = osec ? osec->getLMA() + assign->addr - osec->getVA(0) : 0;
      writeHeader(ctx, os, assign->addr, lma, assign->size, 1);
      os << assign->commandString << '\n';
      continue;
    }
    if (isa<SectionClassDesc>(cmd))
      continue;

    osec = &cast<OutputDesc>(cmd)->osec;
    writeHeader(ctx, os, osec->addr, osec->getLMA(), osec->size,
                osec->addralign);
    os << osec->name << '\n';

    // Dump symbols for each input section.
    for (SectionCommand *subCmd : osec->commands) {
      if (auto *isd = dyn_cast<InputSectionDescription>(subCmd)) {
        for (InputSection *isec : isd->sections) {
          if (auto *ehSec = dyn_cast<EhFrameSection>(isec)) {
            printEhFrame(ctx, os, ehSec);
            continue;
          }

          writeHeader(ctx, os, isec->getVA(), osec->getLMA() + isec->outSecOff,
                      isec->getSize(), isec->addralign);
          if (isec->file != lastFile) {
            lastFile = isec->file;
            lastFileStr = toStr(ctx, lastFile);
          }
          os << indent8 << lastFileStr << ":(" << isec->name << ")\n";
          sectionSyms.write(os, isec);
        }
        continue;
      }

      if (auto *data = dyn_cast<ByteCommand>(subCmd)) {
        writeHeader(ctx, os, osec->addr + data->offset,
                    osec->getLMA() + data->offset, data->size, 1);
        os << indent8 << data->commandString << '\n';
        continue;
      }

      if (auto *assign = dyn_cast<SymbolAssignment>(subCmd)) {
        if (assign->provide && !assign->sym)
          continue;
        writeHeader(ctx, os, assign->addr,
                    osec->getLMA() + assign->addr - osec->getVA(0),
                    assign->size, 1);
        os << indent8 << assign->commandString << '\n';
        continue;
      }
    }
  }
}

// Output a cross reference table to stdout. This is for --cref.
//
// For each global symbol, we print out a file that defines the symbol
// followed by files that uses that symbol. Here is an example.
//
//     strlen     /lib/x86_64-linux-gnu/libc.so.6
//                tools/lld/tools/lld/CMakeFiles/lld.dir/lld.cpp.o
//                lib/libLLVMSupport.a(PrettyStackTrace.cpp.o)
//
// In this case, strlen is defined by libc.so.6 and used by other two
// files.
static void writeCref(Ctx &ctx, raw_fd_ostream &os) {
  // Collect symbols and files.
  MapVector<Symbol *, SetVector<InputFile *>> map;
  for (ELFFileBase *file : ctx.objectFiles) {
    for (Symbol *sym : file->getSymbols()) {
      if (isa<SharedSymbol>(sym))
        map[sym].insert(file);
      if (auto *d = dyn_cast<Defined>(sym))
        if (!d->isLocal())
          map[d].insert(file);
    }
  }

  auto print = [&](StringRef a, StringRef b) {
    os << left_justify(a, 49) << ' ' << b << '\n';
  };

  // Print a blank line and a header. The format matches GNU ld.
  os << "\nCross Reference Table\n\n";
  print("Symbol", "File");

  // Print out a table.
  for (auto kv : map) {
    Symbol *sym = kv.first;
    SetVector<InputFile *> &files = kv.second;

    print(toStr(ctx, *sym), toStr(ctx, sym->file));
    for (InputFile *file : files)
      if (file != sym->file)
        print("", toStr(ctx, file));
  }
}

void elf::writeMapAndCref(Ctx &ctx) {
  if (ctx.arg.mapFile.empty() && !ctx.arg.cref)
    return;


  // Open a map file for writing.
  std::error_code ec;
  StringRef mapFile = ctx.arg.mapFile.empty() ? "-" : ctx.arg.mapFile;
  raw_fd_ostream os = ctx.openAuxiliaryFile(mapFile, ec);
  if (ec) {
    ErrAlways(ctx) << "cannot open " << mapFile << ": " << ec.message();
    return;
  }

  if (!ctx.arg.mapFile.empty())
    writeMapFile(ctx, os);
  if (ctx.arg.cref)
    writeCref(ctx, os);
}
