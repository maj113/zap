//===- Archive.h - ar archive file format -----------------------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// This file declares the ar archive file format class.
//
//===----------------------------------------------------------------------===//

#ifndef LLVM_OBJECT_ARCHIVE_H
#define LLVM_OBJECT_ARCHIVE_H

#include "llvm/ADT/SmallVector.h"
#include "llvm/ADT/StringRef.h"
#include "llvm/ADT/fallible_iterator.h"
#include "llvm/ADT/iterator_range.h"
#include "llvm/Object/Binary.h"
#include "llvm/Support/Compiler.h"
#include "llvm/Support/Error.h"
#include "llvm/Support/MemoryBuffer.h"

namespace llvm {

class Triple;

namespace object {

const char ArchiveMagic[] = "!<arch>\n";
const char ThinArchiveMagic[] = "!<thin>\n";

class Archive;

struct UnixArMemHdrType {
  char Name[16];
  char LastModified[12];
  char UID[6];
  char GID[6];
  char AccessMode[8];
  char Size[10]; ///< Size of data, not including header or padding.
  char Terminator[2];
};

/// A member's header: where it is in the archive, read on demand. A null
/// RawHeaderPtr makes the header of the end-of-archive child.
class LLVM_ABI ArchiveMemberHeader {
public:
  ArchiveMemberHeader(const Archive *Parent, const char *RawHeaderPtr,
                      uint64_t Size, Error *Err);

  /// Get the name without looking up long names.
  Expected<StringRef> getRawName() const;
  StringRef getRawAccessMode() const;
  StringRef getRawLastModified() const;
  StringRef getRawUID() const;
  StringRef getRawGID() const;

  /// Get the name looking up long names.
  Expected<StringRef> getName(uint64_t Size) const;
  Expected<uint64_t> getSize() const;
  uint64_t getOffset() const;

  /// Get next file member location.
  Expected<const char *> getNextChildLoc() const;
  Expected<bool> isThin() const;

  /// The permission bits (a sys::fs::perms).
  Expected<unsigned> getAccessMode() const;
  /// The modification time in seconds since 1970.
  Expected<uint64_t> getLastModified() const;
  Expected<unsigned> getUID() const;
  Expected<unsigned> getGID() const;

  /// Returns the size in bytes of the format-defined member header.
  uint64_t getSizeOf() const { return sizeof(UnixArMemHdrType); }

  const Archive *Parent;
  const UnixArMemHdrType *ArMemHdr;
};

class LLVM_ABI Archive : public Binary {
  virtual void anchor();

public:
  class Child {
    friend Archive;

    const Archive *Parent;
    ArchiveMemberHeader Header;
    /// Includes header but not padding byte.
    StringRef Data;
    /// Offset from Data to the start of the file.
    uint16_t StartOfFile;

    Expected<bool> isThinMember() const;

  public:
    LLVM_ABI Child(const Archive *Parent, const char *Start, Error *Err);
    LLVM_ABI Child(const Archive *Parent, StringRef Data, uint16_t StartOfFile);

    bool operator==(const Child &other) const {
      assert(!Parent || !other.Parent || Parent == other.Parent);
      return Data.begin() == other.Data.begin();
    }

    const Archive *getParent() const { return Parent; }
    LLVM_ABI Expected<Child> getNext() const;

    LLVM_ABI Expected<StringRef> getName() const;
    LLVM_ABI Expected<std::string> getFullName() const;
    Expected<StringRef> getRawName() const { return Header.getRawName(); }

    Expected<uint64_t> getLastModified() const {
      return Header.getLastModified();
    }

    StringRef getRawLastModified() const { return Header.getRawLastModified(); }

    Expected<unsigned> getUID() const { return Header.getUID(); }
    Expected<unsigned> getGID() const { return Header.getGID(); }

    Expected<unsigned> getAccessMode() const { return Header.getAccessMode(); }

    /// \return the size of the archive member without the header or padding.
    LLVM_ABI Expected<uint64_t> getSize() const;
    /// \return the size in the archive header for this member.
    LLVM_ABI Expected<uint64_t> getRawSize() const;

    LLVM_ABI Expected<StringRef> getBuffer() const;
    LLVM_ABI uint64_t getChildOffset() const;
    uint64_t getDataOffset() const { return getChildOffset() + StartOfFile; }

    LLVM_ABI Expected<MemoryBufferRef> getMemoryBufferRef() const;
  };

  class ChildFallibleIterator {
    Child C;

  public:
    ChildFallibleIterator() : C(Child(nullptr, nullptr, nullptr)) {}
    ChildFallibleIterator(const Child &C) : C(C) {}

    const Child *operator->() const { return &C; }
    const Child &operator*() const { return C; }

    bool operator==(const ChildFallibleIterator &other) const {
      // Ignore errors here: If an error occurred during increment then getNext
      // will have been set to child_end(), and the following comparison should
      // do the right thing.
      return C == other.C;
    }

    bool operator!=(const ChildFallibleIterator &other) const {
      return !(*this == other);
    }

    Error inc() {
      auto NextChild = C.getNext();
      if (!NextChild)
        return NextChild.takeError();
      C = std::move(*NextChild);
      return Error::success();
    }
  };

  using child_iterator = fallible_iterator<ChildFallibleIterator>;

  class Symbol {
    const Archive *Parent;
    uint32_t SymbolIndex;
    uint32_t StringIndex; // Extra index to the string.

  public:
    Symbol(const Archive *p, uint32_t symi, uint32_t stri)
        : Parent(p), SymbolIndex(symi), StringIndex(stri) {}

    bool operator==(const Symbol &other) const {
      return (Parent == other.Parent) && (SymbolIndex == other.SymbolIndex);
    }

    LLVM_ABI StringRef getName() const;
    LLVM_ABI Expected<Child> getMember() const;
    LLVM_ABI Symbol getNext() const;
    LLVM_ABI bool isECSymbol() const;
  };

  class symbol_iterator {
    Symbol symbol;

  public:
    symbol_iterator(const Symbol &s) : symbol(s) {}

    const Symbol *operator->() const { return &symbol; }
    const Symbol &operator*() const { return symbol; }

    bool operator==(const symbol_iterator &other) const {
      return symbol == other.symbol;
    }

    bool operator!=(const symbol_iterator &other) const {
      return !(*this == other);
    }

    symbol_iterator &operator++() { // Preincrement
      symbol = symbol.getNext();
      return *this;
    }
  };

  Archive(MemoryBufferRef Source, Error &Err);
  ~Archive() override;
  static Expected<std::unique_ptr<Archive, std::default_delete<Archive>>>
  create(MemoryBufferRef Source);

  // Explicitly non-copyable.
  Archive(Archive const &) = delete;
  Archive &operator=(Archive const &) = delete;

  /// Size field is 10 decimal digits long
  static const uint64_t MaxMemberSize = 9999999999;

  enum Kind {
    K_GNU,
    K_GNU64,
    K_BSD,
    K_DARWIN,
    K_DARWIN64,
    K_COFF
  };

  Kind kind() const { return (Kind)Format; }
  bool isThin() const { return IsThin; }
  static object::Archive::Kind getDefaultKind();
  static object::Archive::Kind getDefaultKindForTriple(const Triple &T);

  child_iterator child_begin(Error &Err, bool SkipInternal = true) const;
  child_iterator child_end() const;
  iterator_range<child_iterator> children(Error &Err,
                                          bool SkipInternal = true) const {
    return make_range(child_begin(Err, SkipInternal), child_end());
  }

  symbol_iterator symbol_begin() const;
  symbol_iterator symbol_end() const;
  iterator_range<symbol_iterator> symbols() const {
    return make_range(symbol_begin(), symbol_end());
  }

  Expected<iterator_range<symbol_iterator>> ec_symbols() const;

  static bool classof(Binary const *v) { return v->isArchive(); }

  bool isEmpty() const;
  bool hasSymbolTable() const;
  StringRef getSymbolTable() const { return SymbolTable; }
  StringRef getStringTable() const { return StringTable; }
  uint32_t getNumberOfSymbols() const;
  uint32_t getNumberOfECSymbols() const;
  uint64_t getFirstChildOffset() const { return getArchiveMagicLen(); }

  /// The buffers of the thin members read so far; the caller owns them.
  SmallVector<MemoryBuffer *, 0> takeThinBuffers() {
    return std::move(ThinBuffers);
  }

protected:
  uint64_t getArchiveMagicLen() const;
  void setFirstRegular(const Child &C);

  StringRef SymbolTable;
  StringRef ECSymbolTable;
  StringRef StringTable;

private:
  StringRef FirstRegularData;
  uint16_t FirstRegularStartOfFile = -1;

  unsigned Format : 3;
  unsigned IsThin : 1;
  /// The buffers of the thin members read so far, owned.
  mutable SmallVector<MemoryBuffer *, 0> ThinBuffers;
};

} // end namespace object
} // end namespace llvm

#endif // LLVM_OBJECT_ARCHIVE_H
