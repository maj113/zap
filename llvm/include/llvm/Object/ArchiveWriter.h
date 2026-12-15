//===- ArchiveWriter.h - ar archive file format writer ----------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// Declares the writeArchive function for writing an archive file.
//
//===----------------------------------------------------------------------===//

#ifndef LLVM_OBJECT_ARCHIVEWRITER_H
#define LLVM_OBJECT_ARCHIVEWRITER_H

#include "llvm/ADT/BoolOrDefault.h"
#include "llvm/ADT/STLFunctionalExtras.h"
#include "llvm/Object/Archive.h"
#include "llvm/Support/Compiler.h"

namespace llvm {

struct NewArchiveMember {
  /// The member's contents, owned by the member.
  MemoryBuffer *Buf = nullptr;
  StringRef MemberName;
  /// The modification time in seconds since 1970.
  int64_t ModTime = 0;
  unsigned UID = 0, GID = 0, Perms = 0644;

  NewArchiveMember() = default;
  LLVM_ABI NewArchiveMember(MemoryBufferRef BufRef);
  NewArchiveMember(NewArchiveMember &&Other) { *this = std::move(Other); }
  NewArchiveMember &operator=(NewArchiveMember &&Other) {
    if (this != &Other) {
      delete Buf;
      Buf = Other.Buf;
      Other.Buf = nullptr;
      MemberName = Other.MemberName;
      ModTime = Other.ModTime;
      UID = Other.UID;
      GID = Other.GID;
      Perms = Other.Perms;
    }
    return *this;
  }
  ~NewArchiveMember() { delete Buf; }

  // Detect the archive format from the object or bitcode file. This helps
  // assume the archive format when creating or editing archives in the case
  // one isn't explicitly set.
  LLVM_ABI object::Archive::Kind detectKindFromObject() const;

  LLVM_ABI static Expected<NewArchiveMember>
  getOldMember(const object::Archive::Child &OldMember, bool Deterministic);

  LLVM_ABI static Expected<NewArchiveMember> getFile(StringRef FileName,
                                                     bool Deterministic);
};

enum class SymtabWritingMode {
  NoSymtab,     // Do not write symbol table.
  NormalSymtab  // Write symbol table.
};

LLVM_ABI void warnToStderr(Error Err);

// Write an archive directly to an output stream. IsEC: whether a COFF archive
// has the ARM64EC symbol map (by default when it holds both ARM64EC and native
// ARM64 objects).
LLVM_ABI Error writeArchiveToStream(
    raw_ostream &Out, ArrayRef<NewArchiveMember> NewMembers,
    SymtabWritingMode WriteSymtab, object::Archive::Kind Kind,
    bool Deterministic, bool Thin, BoolOrDefault IsEC = BoolOrDefault::Default,
    function_ref<void(Error)> Warn = warnToStderr);

// Write an archive file. OldArchiveBuf, the buffer of the archive the new one
// replaces, is owned by the call: it is released before the file is replaced.
LLVM_ABI Error
writeArchive(StringRef ArcName, ArrayRef<NewArchiveMember> NewMembers,
             SymtabWritingMode WriteSymtab, object::Archive::Kind Kind,
             bool Deterministic, bool Thin,
             MemoryBuffer *OldArchiveBuf = nullptr,
             BoolOrDefault IsEC = BoolOrDefault::Default,
             function_ref<void(Error)> Warn = warnToStderr);

}

#endif
