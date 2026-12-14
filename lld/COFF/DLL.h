//===- DLL.h ----------------------------------------------------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef LLD_COFF_DLL_H
#define LLD_COFF_DLL_H

#include "Chunks.h"
#include "Symbols.h"

namespace lld::coff {

// Windows-specific.
// IdataContents creates all chunks for the DLL import table.
// You are supposed to call add() to add symbols and then
// call create() to populate the chunk vectors.
class IdataContents {
public:
  void add(DefinedImportData *sym) { imports.push_back(sym); }
  bool empty() { return imports.empty(); }

  void create(COFFLinkerContext &ctx);

  SmallVector<DefinedImportData *, 0> imports;
  SmallVector<Chunk *, 0> dirs;
  SmallVector<Chunk *, 0> lookups;
  SmallVector<Chunk *, 0> addresses;
  SmallVector<Chunk *, 0> hints;
  SmallVector<Chunk *, 0> dllNames;
  SmallVector<Chunk *, 0> auxIat;
  SmallVector<Chunk *, 0> auxIatCopy;
};

// Windows-specific.
// DelayLoadContents creates all chunks for the delay-load DLL import table.
class DelayLoadContents {
public:
  DelayLoadContents(COFFLinkerContext &ctx) : ctx(ctx) {}
  void add(DefinedImportData *sym) { imports.push_back(sym); }
  bool empty() { return imports.empty(); }
  void create();
  SmallVector<Chunk *, 0> getChunks();
  SmallVector<Chunk *, 0> getDataChunks();
  ArrayRef<Chunk *> getCodeChunks() { return thunks; }
  ArrayRef<Chunk *> getCodePData() { return pdata; }
  ArrayRef<Chunk *> getCodeUnwindInfo() { return unwindinfo; }
  ArrayRef<Chunk *> getAuxIat() { return auxIat; }
  ArrayRef<Chunk *> getAuxIatCopy() { return auxIatCopy; }

  uint64_t getDirRVA() { return dirs[0]->getRVA(); }
  uint64_t getDirSize();

private:
  Chunk *newThunkChunk(DefinedImportData *s, Chunk *tailMerge);
  Chunk *newTailMergeChunk(SymbolTable &symtab, Chunk *dir);
  Chunk *newTailMergePDataChunk(SymbolTable &symtab, Chunk *tm);

  SmallVector<DefinedImportData *, 0> imports;
  SmallVector<Chunk *, 0> dirs;
  SmallVector<Chunk *, 0> moduleHandles;
  SmallVector<Chunk *, 0> addresses;
  SmallVector<Chunk *, 0> names;
  SmallVector<Chunk *, 0> hintNames;
  SmallVector<Chunk *, 0> thunks;
  SmallVector<Chunk *, 0> pdata;
  SmallVector<Chunk *, 0> unwindinfo;
  SmallVector<Chunk *, 0> dllNames;
  SmallVector<Chunk *, 0> auxIat;
  SmallVector<Chunk *, 0> auxIatCopy;

  COFFLinkerContext &ctx;
};

// Create all chunks for the DLL export table.
void createEdataChunks(SymbolTable &symtab,
                       llvm::SmallVectorImpl<Chunk *> &chunks);

} // namespace lld::coff

#endif
