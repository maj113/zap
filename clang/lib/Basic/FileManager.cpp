//===--- FileManager.cpp - File System Probing and Caching ----------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
//  This file implements the FileManager interface.
//
//===----------------------------------------------------------------------===//
//
// TODO: This should index all interesting directories with dirent calls.
//  getdirentries ?
//  opendir/readdir_r/closedir ?
//
//===----------------------------------------------------------------------===//

#include "clang/Basic/FileManager.h"
#include "llvm/ADT/SmallString.h"
#include "llvm/ADT/StringExtras.h"
#include "llvm/Support/Error.h"
#include "llvm/Support/FileSystem.h"
#include "llvm/Support/IOSandbox.h"
#include "llvm/Support/MemoryBuffer.h"
#include "llvm/Support/Path.h"
#include "llvm/Support/raw_ostream.h"
#include <cassert>
#include <climits>
#include <cstdint>
#include <cstdlib>
#include <optional>
#include <string>
#include <utility>

using namespace clang;

#define DEBUG_TYPE "file-search"

static void normalizeCacheKey(StringRef &Path, SmallVectorImpl<char> &Storage) {
  using namespace llvm::sys::path;

  // Drop trailing separators for non-root paths so that cache keys and `stat`
  // queries use a single spelling. Keep root paths (`/`, `[A-Z]:\`) unchanged.
  if (Path.size() > 1 && root_path(Path) != Path && is_separator(Path.back()))
    Path = Path.drop_back();

  // A bare drive path like "[A-Z]:" is drive-relative (current directory on the
  // drive).  As `[A-Z]:` is not a path specification, we must canonicalise it
  // to `[A-Z]:.`.
  if (is_style_windows(Style::native)) {
    if (Path.size() > 1 && Path.back() == ':' &&
        Path.equals_insensitive(root_name(Path))) {
      Storage.assign(Path.begin(), Path.end());
      Storage.push_back('.');
      Path = StringRef(Storage.data(), Storage.size());
    }
  }
}

//===----------------------------------------------------------------------===//
// Common logic.
//===----------------------------------------------------------------------===//

FileManager::FileManager(const FileSystemOptions &FSO)
    : FileSystemOpts(FSO), SeenDirEntries(64, Storage),
      SeenFileEntries(64, Storage) {}

FileManager::~FileManager() = default;

FileEntry &FileManager::makeFileEntry() {
  FileEntry &FE = Files.emplace_back();
  FE.UID = Files.size() - 1;
  return FE;
}

DirectoryEntry &FileManager::makeDirEntry() {
  return *new (Storage.allocate<DirectoryEntry>()) DirectoryEntry();
}

llvm::ErrorOr<DirectoryEntryRef>
FileManager::getDirectoryFromFile(StringRef Filename, bool CacheFailure) {
  if (Filename.empty())
    return make_error_code(std::errc::no_such_file_or_directory);

  if (llvm::sys::path::is_separator(Filename[Filename.size() - 1]))
    return make_error_code(std::errc::is_a_directory);

  StringRef DirName = llvm::sys::path::parent_path(Filename);
  // Use the current directory if file has no path component.
  if (DirName.empty())
    DirName = ".";

  return getDirectoryRefImpl(DirName, CacheFailure);
}

DirectoryEntry *&
FileManager::getRealDirEntry(const llvm::sys::fs::file_status &Status) {
  assert(llvm::sys::fs::is_directory(Status) &&
         "The directory should exist!");
  // See if we have already opened a directory with the
  // same inode (this occurs on Unix-like systems when one dir is
  // symlinked to another, for example) or the same path (on
  // Windows).
  DirectoryEntry *&UDE = UniqueRealDirs[Status.getUniqueID()];

  if (!UDE) {
    // We don't have this directory yet, add it.  We use the string
    // key from the SeenDirEntries map as the string.
    UDE = &makeDirEntry();
  }
  return UDE;
}

/// Add all ancestors of the given path (pointing to either a file or
/// a directory) as virtual directories.
void FileManager::addAncestorsAsVirtualDirs(StringRef Path) {
  StringRef DirName = llvm::sys::path::parent_path(Path);
  if (DirName.empty())
    DirName = ".";

  // Normalize the key for cache lookup/insert, but keep the original DirName
  // for recursive processing since normalization can create paths that don't
  // work well with parent_path() (e.g., "C:" -> "C:.").
  SmallString<8> Storage;
  StringRef OriginalDirName = DirName;
  normalizeCacheKey(DirName, Storage);

  auto &NamedDirEnt = *SeenDirEntries.insert(
        {DirName, std::errc::no_such_file_or_directory}).first;

  // When caching a virtual directory, we always cache its ancestors
  // at the same time.  Therefore, if DirName is already in the cache,
  // we don't need to recurse as its ancestors must also already be in
  // the cache (or it's a known non-virtual directory).
  if (NamedDirEnt.second)
    return;

  // Check to see if the directory exists.
  llvm::sys::fs::file_status Status;
  auto statError = getStatValue(DirName, Status, false);
  if (statError) {
    // There's no real directory at the given path.
    // Add the virtual directory to the cache.
    NamedDirEnt.second = makeDirEntry();
    ++NumVirtualDirs;
  } else {
    // There is the real directory
    DirectoryEntry *&UDE = getRealDirEntry(Status);
    NamedDirEnt.second = *UDE;
  }

  // Recursively add the other ancestors.
  addAncestorsAsVirtualDirs(OriginalDirName);
}

llvm::ErrorOr<DirectoryEntryRef>
FileManager::getDirectoryRefImpl(StringRef DirName, bool CacheFailure) {
  SmallString<8> DirNameStr;
  normalizeCacheKey(DirName, DirNameStr);

  ++NumDirLookups;

  // See if there was already an entry in the map.  Note that the map
  // contains both virtual and real directories.
  auto SeenDirInsertResult =
      SeenDirEntries.insert({DirName, std::errc::no_such_file_or_directory});
  if (!SeenDirInsertResult.second) {
    if (SeenDirInsertResult.first->second)
      return DirectoryEntryRef(*SeenDirInsertResult.first);
    return SeenDirInsertResult.first->second.getError();
  }

  // We've not seen this before. Fill it in.
  ++NumDirCacheMisses;
  auto &NamedDirEnt = *SeenDirInsertResult.first;
  assert(!NamedDirEnt.second && "should be newly-created");

  // Get the null-terminated directory name as stored as the key of the
  // SeenDirEntries map.
  StringRef InterndDirName = NamedDirEnt.first();

  // A directory in a missing directory is missing: the file system resolves
  // the parent first, and ".." or "." would resolve it away. Header search
  // probes many subdirectories of a search directory that lacks their
  // parent; asking for the parent (cached, or answered by its own parent's
  // listing) settles them all with one lookup. A root is no such parent: a
  // network share's (\\server\share) is its server, which no lookup finds.
  // A directory with a known status exists: its parent needs no lookup.
  if (CacheFailure && !findKnownStatus(InterndDirName)) {
    StringRef Parent = llvm::sys::path::parent_path(InterndDirName);
    StringRef Last = llvm::sys::path::filename(InterndDirName);
    if (!Parent.empty() && Last != "." && Last != ".." &&
        Parent != llvm::sys::path::root_path(Parent)) {
      llvm::ErrorOr<DirectoryEntryRef> ParentRef =
          getDirectoryRefImpl(Parent, /*CacheFailure=*/true);
      if (!ParentRef &&
          ParentRef.getError() == std::errc::no_such_file_or_directory) {
        NamedDirEnt.second = ParentRef.getError();
        return ParentRef.getError();
      }
    }
  }

  // Check to see if the directory exists.
  llvm::sys::fs::file_status Status;
  auto statError = getStatValue(InterndDirName, Status, false,
                                /*F=*/nullptr, /*RealName=*/nullptr,
                                /*IsText=*/true, /*UseListing=*/CacheFailure);
  if (statError) {
    // There's no real directory at the given path.
    if (CacheFailure)
      NamedDirEnt.second = statError;
    else
      SeenDirEntries.erase(DirName);
    return statError;
  }

  // It exists.
  DirectoryEntry *&UDE = getRealDirEntry(Status);
  NamedDirEnt.second = *UDE;

  return DirectoryEntryRef(NamedDirEnt);
}

llvm::ErrorOr<FileEntryRef> FileManager::getFileRefImpl(StringRef Filename,
                                                        bool openFile,
                                                        bool CacheFailure,
                                                        bool IsText) {
  ++NumFileLookups;

  // See if there is already an entry in the map.
  auto SeenFileInsertResult =
      SeenFileEntries.insert({Filename, std::errc::no_such_file_or_directory});
  if (!SeenFileInsertResult.second) {
    if (!SeenFileInsertResult.first->second)
      return SeenFileInsertResult.first->second.getError();
    return FileEntryRef(*SeenFileInsertResult.first);
  }

  // We've not seen this before. Fill it in.
  ++NumFileCacheMisses;
  auto *NamedFileEnt = &*SeenFileInsertResult.first;
  assert(!NamedFileEnt->second && "should be newly-created");

  // Get the null-terminated file name as stored as the key of the
  // SeenFileEntries map.
  StringRef InterndFileName = NamedFileEnt->first();

  // Look up the directory for the file.  When looking up something like
  // sys/foo.h we'll discover all of the search directories that have a 'sys'
  // subdirectory.  This will let us avoid having to waste time on known-to-fail
  // searches when we go to find sys/bar.h, because all the search directories
  // without a 'sys' subdir will get a cached failure result.
  auto DirInfoOrErr = getDirectoryFromFile(Filename, CacheFailure);
  if (!DirInfoOrErr) { // Directory doesn't exist, file can't exist.
    std::error_code Err = DirInfoOrErr.getError();
    if (CacheFailure)
      NamedFileEnt->second = Err;
    else
      SeenFileEntries.erase(Filename);

    return Err;
  }
  DirectoryEntryRef DirInfo = *DirInfoOrErr;

  // FIXME: Use the directory info to prune this, before doing the stat syscall.
  // FIXME: This will reduce the # syscalls.

  // Check to see if the file exists.
  llvm::sys::fs::file_t F;
  llvm::sys::fs::file_status Status;
  SmallString<256> OpenedName;
  auto statError = getStatValue(InterndFileName, Status, true,
                                openFile ? &F : nullptr, &OpenedName, IsText,
                                /*UseListing=*/CacheFailure);
  if (statError) {
    // There's no real file at the given path.
    if (CacheFailure)
      NamedFileEnt->second = statError;
    else
      SeenFileEntries.erase(Filename);

    return statError;
  }

  assert((openFile || !F.isValid()) && "undesired open file");

  // It exists.  See if we have already opened a file with the same inode.
  // This occurs when one dir is symlinked to another, for example.
  FileEntry *&UFE = UniqueRealFiles[Status.getUniqueID()];
  bool ReusingEntry = UFE != nullptr;
  if (!UFE)
    UFE = &makeFileEntry();

  NamedFileEnt->second = FileEntryRef::MapValue(*UFE, DirInfo);

  FileEntryRef ReturnedRef(*NamedFileEnt);
  if (ReusingEntry) { // Already have an entry with this inode, return it.
    if (F.isValid())
      llvm::sys::fs::closeFile(F);
    return ReturnedRef;
  }

  // Otherwise, we don't have this file yet, add it.
  UFE->Size = Status.getSize();
  UFE->ModTime = llvm::sys::toTimeT(Status.getLastModificationTime());
  UFE->Dir = &DirInfo.getDirEntry();
  UFE->UniqueID = Status.getUniqueID();
  UFE->IsNamedPipe = Status.type() == llvm::sys::fs::file_type::fifo_file;
  UFE->IsDeviceFile =
      Status.type() == llvm::sys::fs::file_type::character_file;
  UFE->File = F;

  // An open names the file as it found it: by its handle, its listing, or a
  // known status (which opens nothing).
  if (openFile) {
    fillRealPathName(UFE, OpenedName);
  } else {
    // We should still fill the path even if we aren't opening the file.
    fillRealPathName(UFE, InterndFileName);
  }
  return ReturnedRef;
}

llvm::Expected<FileEntryRef> FileManager::getSTDIN() {
  // Only read stdin once.
  if (STDIN)
    return *STDIN;

  auto ContentOrError = [] {
    auto BypassSandbox = llvm::sys::sandbox::scopedDisable();
    return llvm::MemoryBuffer::getSTDIN();
  }();

  if (!ContentOrError)
    return llvm::createFileError("-", ContentOrError.getError());

  auto Content = std::move(*ContentOrError);
  STDIN = getVirtualFileRef(Content->getBufferIdentifier(),
                            Content->getBufferSize(), 0);
  FileEntry &FE = const_cast<FileEntry &>(STDIN->getFileEntry());
  FE.Content = std::move(Content);
  FE.IsNamedPipe = true;
  return *STDIN;
}

FileEntryRef FileManager::getVirtualFileRef(StringRef Filename, off_t Size,
                                            time_t ModificationTime) {
  ++NumFileLookups;

  // See if there is already an entry in the map for an existing file.
  auto &NamedFileEnt = *SeenFileEntries.insert(
      {Filename, std::errc::no_such_file_or_directory}).first;
  if (NamedFileEnt.second)
    return FileEntryRef(NamedFileEnt);

  // We've not seen this before, or the file is cached as non-existent.
  ++NumFileCacheMisses;
  addAncestorsAsVirtualDirs(Filename);
  FileEntry *UFE = nullptr;

  // Now that all ancestors of Filename are in the cache, the
  // following call is guaranteed to find the DirectoryEntry from the
  // cache. A virtual file can also have an empty filename, that could come
  // from a source location preprocessor directive with an empty filename as
  // an example, so we need to pretend it has a name to ensure a valid directory
  // entry can be returned.
  auto DirInfo = getDirectoryFromFile(Filename.empty() ? "." : Filename,
                                      /*CacheFailure=*/true);
  assert(DirInfo &&
         "The directory of a virtual file should already be in the cache.");

  // Check to see if the file exists. If so, drop the virtual file
  llvm::sys::fs::file_status Status;
  const char *InterndFileName = NamedFileEnt.first().data();
  if (!getStatValue(InterndFileName, Status, true)) {
    auto &RealFE = UniqueRealFiles[Status.getUniqueID()];
    if (RealFE) {
      // If we had already opened this file, close it now so we don't
      // leak the descriptor. We're not going to use the file
      // descriptor anyway, since this is a virtual file.
      RealFE->closeFile();
      // If we already have an entry with this inode, return it.
      //
      // FIXME: Surely this should add a reference by the new name, and return
      // it instead...
      NamedFileEnt.second = FileEntryRef::MapValue(*RealFE, *DirInfo);
      return FileEntryRef(NamedFileEnt);
    }
    // File exists, but no entry - create it.
    RealFE = &makeFileEntry();
    RealFE->UniqueID = Status.getUniqueID();
    RealFE->IsNamedPipe = Status.type() == llvm::sys::fs::file_type::fifo_file;
    // The name stat looked at: relative to the working directory.
    SmallString<128> StatName(InterndFileName);
    FixupRelativePath(StatName);
    fillRealPathName(RealFE, StatName);

    UFE = RealFE;
  } else {
    // File does not exist, create a virtual entry.
    UFE = &makeFileEntry();
    ++NumVirtualFiles;
  }

  NamedFileEnt.second = FileEntryRef::MapValue(*UFE, *DirInfo);
  UFE->Size    = Size;
  UFE->ModTime = ModificationTime;
  UFE->Dir     = &DirInfo->getDirEntry();
  UFE->closeFile();
  return FileEntryRef(NamedFileEnt);
}

OptionalFileEntryRef FileManager::getBypassFile(FileEntryRef VF) {
  // Stat of the file and return nullptr if it doesn't exist.
  llvm::sys::fs::file_status Status;
  if (getStatValue(VF.getName(), Status, /*isFile=*/true))
    return std::nullopt;

  // If we've already bypassed just use the existing one.
  auto Insertion = SeenBypassFileEntries.insert(
      {VF.getName(), std::errc::no_such_file_or_directory});
  if (!Insertion.second)
    return FileEntryRef(*Insertion.first);

  // Fill in the new entry from the stat.
  FileEntry *BFE = &makeFileEntry();
  Insertion.first->second = FileEntryRef::MapValue(*BFE, VF.getDir());
  BFE->Size = Status.getSize();
  BFE->Dir = VF.getFileEntry().Dir;
  BFE->ModTime = llvm::sys::toTimeT(Status.getLastModificationTime());

  // Save the entry in the bypass table and return.
  return FileEntryRef(*Insertion.first);
}

bool FileManager::fixupRelativePath(const FileSystemOptions &FileSystemOpts,
                                    SmallVectorImpl<char> &Path) {
  StringRef pathRef(Path.data(), Path.size());

  if (FileSystemOpts.WorkingDir.empty()
      || llvm::sys::path::is_absolute(pathRef))
    return false;

  SmallString<128> NewPath(FileSystemOpts.WorkingDir);
  llvm::sys::path::append(NewPath, pathRef);
  Path = std::move(NewPath);
  return true;
}

bool FileManager::makeAbsolutePath(SmallVectorImpl<char> &Path,
                                   bool Canonicalize) const {
  bool Changed = FixupRelativePath(Path);

  if (!llvm::sys::path::is_absolute(StringRef(Path.data(), Path.size()))) {
    llvm::sys::fs::make_absolute(Path);
    Changed = true;
  }

  if (Canonicalize)
    Changed |= llvm::sys::path::remove_dots(Path);

  return Changed;
}

void FileManager::fillRealPathName(FileEntry *UFE, llvm::StringRef FileName) {
  llvm::SmallString<128> AbsPath(FileName);
  // This is not the same as `sys::fs::real_path()`, which resolves symlinks
  // but can be very expensive on real file systems.
  // FIXME: the semantic of RealPathName is unclear, and the name might be
  // misleading. We need to clean up the interface here.
  makeAbsolutePath(AbsPath);
  llvm::sys::path::remove_dots(AbsPath, /*remove_dot_dot=*/true);
  UFE->RealPathName = Storage.copy(AbsPath);
}

llvm::ErrorOr<std::unique_ptr<llvm::MemoryBuffer>>
FileManager::getBufferForFile(FileEntryRef FE, bool isVolatile,
                              bool RequiresNullTerminator, bool IsText) {
  const FileEntry *Entry = &FE.getFileEntry();
  // If the content is living on the file entry, return a reference to it.
  if (Entry->Content)
    return llvm::MemoryBuffer::getMemBuffer(Entry->Content->getMemBufferRef());

  uint64_t FileSize = Entry->getSize();

  // If there's a high enough chance that the file have changed since we
  // got its size, force a stat before opening it. A size a precompiled header
  // recorded is as old as the header.
  if (isVolatile || Entry->isNamedPipe() ||
      (!Entry->File.isValid() && findKnownStatus(FE.getName())))
    FileSize = -1;

  StringRef Filename = FE.getName();
  // If the file is already open, use the open file descriptor.
  if (Entry->File.isValid()) {
    auto Result = llvm::MemoryBuffer::getOpenFile(
        Entry->File, Filename, FileSize, RequiresNullTerminator, isVolatile);
    Entry->closeFile();
    return Result;
  }

  // Otherwise, open the file.
  return getBufferForFileImpl(Filename, FileSize, isVolatile,
                              RequiresNullTerminator, IsText);
}

llvm::ErrorOr<std::unique_ptr<llvm::MemoryBuffer>>
FileManager::getBufferForFileImpl(StringRef Filename, int64_t FileSize,
                                  bool isVolatile, bool RequiresNullTerminator,
                                  bool IsText) const {
  SmallString<128> FilePath;
  if (!FileSystemOpts.WorkingDir.empty()) {
    FilePath = Filename;
    FixupRelativePath(FilePath);
  }
  StringRef Path = FilePath.empty() ? Filename : StringRef(FilePath);
  llvm::Expected<llvm::sys::fs::file_t> FD =
      llvm::sys::fs::openNativeFileForRead(
          Path, IsText ? llvm::sys::fs::OF_Text : llvm::sys::fs::OF_None);
  if (!FD)
    return llvm::errorToErrorCode(FD.takeError());
  auto Result = llvm::MemoryBuffer::getOpenFile(*FD, Path, FileSize,
                                                RequiresNullTerminator,
                                                isVolatile);
  llvm::sys::fs::closeFile(*FD);
  return Result;
}

#ifdef _WIN32
/// The name of Path, ASCII-lowercased, if a directory listing can answer for
/// it: plain ASCII, no short-name '~', no stream ':', no wildcard, no trailing
/// dot or space (Win32 strips those), not "." or "..". Else empty.
static StringRef listingKey(StringRef Name, SmallVectorImpl<char> &Storage) {
  if (Name.empty() || Name == "." || Name == ".." || Name.back() == '.' ||
      Name.back() == ' ')
    return {};
  Storage.clear();
  for (char C : Name) {
    if (static_cast<unsigned char>(C) >= 0x80 || C == '~' || C == ':' ||
        C == '*' || C == '?')
      return {};
    Storage.push_back(llvm::toLower(C));
  }
  return StringRef(Storage.data(), Storage.size());
}

bool FileManager::lookUpListing(StringRef Path, StringRef &RealDir,
                                const ListedEntry *&Entry) {
  StringRef Dir = llvm::sys::path::parent_path(Path);
  if (Dir.empty())
    return false;
  auto It = Listings.find(Dir);
  if (It == Listings.end() || !It->second.Usable)
    return false;
  SmallString<64> KeyStorage;
  StringRef Key = listingKey(llvm::sys::path::filename(Path), KeyStorage);
  if (Key.empty())
    return false;
  const DirectoryListing &Listing = It->second;
  RealDir = Listing.RealPath;
  auto Found = Listing.Entries.find(Key);
  Entry = Found == Listing.Entries.end() ? nullptr : &Found->second;
  return true;
}

void FileManager::noteMissingPath(StringRef Path) {
  StringRef Dir = llvm::sys::path::parent_path(Path);
  if (Dir.empty())
    return;
  DirectoryListing &Listing = Listings.try_emplace(Dir, Storage).first->second;
  if (Listing.Usable || ++Listing.Misses != 2)
    return;
  readListing(Dir, Listing);
}

void FileManager::readListing(StringRef Dir, DirectoryListing &Listing) {
  bool Ascii = true;
  bool CaseSensitive = false;
  SmallString<256> RealPath;
  SmallString<64> Name, Lower;
  std::error_code EC = llvm::sys::fs::readDirectoryEntries(
      Dir, RealPath, CaseSensitive,
      [&](ArrayRef<wchar_t> Name16, const llvm::sys::fs::file_status *Status) {
        Name.clear();
        Lower.clear();
        for (wchar_t C : Name16) {
          if (C >= 0x80) {
            Ascii = false;
            return;
          }
          Name.push_back(char(C));
          Lower.push_back(llvm::toLower(char(C)));
        }
        Listing.Entries[Lower] = {
            Status ? Storage.create<llvm::sys::fs::file_status>(*Status)
                   : nullptr,
            Storage.copy(Name)};
      });
  Listing.Usable = !EC && Ascii && !CaseSensitive;
  if (Listing.Usable && !RealPath.empty())
    Listing.RealPath = Storage.copy(RealPath);
}
#endif

struct FileManager::KnownStatus {
  llvm::sys::fs::file_status Status;
  /// The file's real path when the status was recorded; empty if unknown.
  StringRef RealPath;
};

const FileManager::KnownStatus *
FileManager::findKnownStatus(StringRef Path) const {
  if (KnownStatuses.empty() || !llvm::sys::path::is_absolute(Path))
    return nullptr;
  SmallString<256> Key(Path);
  llvm::sys::path::remove_dots(Key);
  auto Known = KnownStatuses.find(Key);
  return Known == KnownStatuses.end() ? nullptr : Known->second;
}

void FileManager::noteKnownStatus(StringRef Path, bool IsDirectory,
                                  llvm::sys::fs::UniqueID UID, uint64_t Size,
                                  time_t ModTime, StringRef RealPath) {
  using namespace llvm::sys::fs;
  file_type Type =
      IsDirectory ? file_type::directory_file : file_type::regular_file;
  // A FileEntry takes the type, size, modification time and identity.
#ifdef _WIN32
  // FILETIME counts 100 ns ticks since 1601; time_t counts seconds since 1970.
  uint64_t Time = uint64_t(ModTime) * 10000000 + 116444736000000000;
  file_status Status(Type, perms::all_all, uint32_t(Time >> 32),
                     uint32_t(Time), uint32_t(Time >> 32), uint32_t(Time),
                     uint32_t(UID.getDevice()), uint32_t(Size >> 32),
                     uint32_t(Size), UID.getFile());
#else
  file_status Status(Type, perms::all_all, dev_t(UID.getDevice()),
                     ino_t(UID.getFile()), ModTime, 0, ModTime, 0, 0, 0,
                     off_t(Size));
#endif
  SmallString<256> Key(Path);
  llvm::sys::path::remove_dots(Key);
  auto Inserted = KnownStatuses.try_emplace(Key, nullptr);
  if (Inserted.second)
    Inserted.first->second =
        Storage.create<KnownStatus>(KnownStatus{Status, Storage.copy(RealPath)});
}

std::error_code FileManager::getStatValue(StringRef Path,
                                          llvm::sys::fs::file_status &Status,
                                          bool isFile,
                                          llvm::sys::fs::file_t *F,
                                          SmallVectorImpl<char> *RealName,
                                          bool IsText, bool UseListing) {
  SmallString<128> FilePath;

  // FIXME: FileSystemOpts shouldn't be passed in here, all paths should be
  // absolute!
  if (!FileSystemOpts.WorkingDir.empty()) {
    FilePath = Path;
    FixupRelativePath(FilePath);
    Path = FilePath;
  }

  bool isForDir = !isFile;
  std::error_code RetCode;

  // A known status answers a stat, and an open without opening: no handle,
  // the recorded real path as the name. The file is opened when read.
  if (const KnownStatus *Known = findKnownStatus(Path)) {
    Status = Known->Status;
    if (F) {
      StringRef Real = Known->RealPath;
      if (Real.empty())
        Real = Path;
      RealName->assign(Real.begin(), Real.end());
    }
    bool IsDir = llvm::sys::fs::is_directory(Status);
    if (IsDir != isForDir)
      return std::make_error_code(IsDir ? std::errc::is_a_directory
                                        : std::errc::not_a_directory);
    return std::error_code();
  }

  // A listed status stands for stat() and fstat(), and the listed real path
  // for the one opening the file finds.
  const llvm::sys::fs::file_status *Listed = nullptr;
  SmallString<256> ListedName;
#ifdef _WIN32
  if (UseListing) {
    StringRef RealDir;
    const ListedEntry *Entry;
    if (lookUpListing(Path, RealDir, Entry)) {
      if (!Entry)
        return std::make_error_code(std::errc::no_such_file_or_directory);
      Listed = Entry->Status;
      if (!RealDir.empty()) {
        ListedName = RealDir;
        llvm::sys::path::append(ListedName, Entry->Name);
      }
    }
  }
#endif

  if (Listed && (isForDir || !F)) {
    Status = *Listed;
  } else if (isForDir || !F) {
    // If this is a directory or a file descriptor is not needed, just go to the
    // file system.
    ++NumStatCalls;
    RetCode = llvm::sys::fs::status(Path, Status);
    // Another spelling of the directory (other separators, "." components)
    // takes this status as a known one, without a file system call.
    if (!RetCode && isForDir && llvm::sys::fs::is_directory(Status) &&
        llvm::sys::path::is_absolute(Path)) {
      SmallString<256> Key(Path);
      llvm::sys::path::remove_dots(Key);
      auto Inserted = KnownStatuses.try_emplace(Key, nullptr);
      if (Inserted.second)
        Inserted.first->second =
            Storage.create<KnownStatus>(KnownStatus{Status, StringRef()});
    }
  } else {
    // We can always just use 'stat' here, but (for files) the client is asking
    // whether the file exists because it wants to turn around and *open* it.
    // It is more efficient to do "open+fstat" on success than it is to do
    // "stat+open".
    //
    // Because of this, check to see if the file exists with 'open', which
    // gets the stat info too. A listed regular file needs neither its real
    // path nor the stat info.
    ++NumOpenCalls;
    bool ListedFile = Listed && !ListedName.empty() &&
                      Listed->type() == llvm::sys::fs::file_type::regular_file;
    RealName->clear();
    llvm::Expected<llvm::sys::fs::file_t> FD =
        llvm::sys::fs::openNativeFileForRead(
            Path, IsText ? llvm::sys::fs::OF_Text : llvm::sys::fs::OF_None,
            ListedFile ? nullptr : RealName, Listed ? nullptr : &Status);
    if (!FD) {
      // If the open fails, or (rarely) its stat info, our "stat" fails.
      RetCode = llvm::errorToErrorCode(FD.takeError());
    } else {
      if (Listed)
        Status = *Listed;
      *F = *FD;
    }
    if (ListedFile)
      RealName->assign(ListedName.begin(), ListedName.end());
    else if (RealName->empty())
      RealName->assign(Path.begin(), Path.end());
  }

  // If the path doesn't exist, return failure.
  if (RetCode) {
#ifdef _WIN32
    if (UseListing && RetCode == std::errc::no_such_file_or_directory)
      noteMissingPath(Path);
#endif
    return RetCode;
  }

  // If the path exists, make sure that its "directoryness" matches the clients
  // demands.
  bool IsDir = llvm::sys::fs::is_directory(Status);
  if (IsDir != isForDir) {
    // If not, close the file if opened.
    if (F && F->isValid())
      llvm::sys::fs::closeFile(*F);
    return std::make_error_code(IsDir ? std::errc::is_a_directory
                                      : std::errc::not_a_directory);
  }

  return std::error_code();
}

StringRef FileManager::getCanonicalName(DirectoryEntryRef Dir) {
  return getCanonicalName(Dir.getDirEntry().CanonicalName, Dir.getName());
}

StringRef FileManager::getCanonicalName(FileEntryRef File) {
  return getCanonicalName(File.getFileEntry().CanonicalName, File.getName());
}

StringRef FileManager::getCanonicalName(StringRef &Cache, StringRef Name) {
  if (Cache.data())
    return Cache;

  // Name comes from FileEntry/DirectoryEntry::getName(), so it is safe to
  // keep in the entry.
  StringRef CanonicalName(Name);

  SmallString<256> AbsPathBuf;
  SmallString<256> RealPathBuf;
  ++NumRealPathCalls;
  if (!llvm::sys::fs::real_path(Name, RealPathBuf)) {
    if (is_style_windows(llvm::sys::path::Style::native)) {
      // For Windows paths, only use the real path if it doesn't resolve
      // a substitute drive, as those are used to avoid MAX_PATH issues.
      AbsPathBuf = Name;
      if (!llvm::sys::fs::make_absolute(AbsPathBuf)) {
        if (llvm::sys::path::root_name(RealPathBuf) ==
            llvm::sys::path::root_name(AbsPathBuf)) {
          CanonicalName = Storage.copy(RealPathBuf);
        } else {
          // Fallback to using the absolute path.
          // Simplifying /../ is semantically valid on Windows even in the
          // presence of symbolic links.
          llvm::sys::path::remove_dots(AbsPathBuf, /*remove_dot_dot=*/true);
          CanonicalName = Storage.copy(AbsPathBuf);
        }
      }
    } else {
      CanonicalName = Storage.copy(RealPathBuf);
    }
  }

  Cache = CanonicalName;
  return CanonicalName;
}

void FileManager::PrintStats() const {
  llvm::errs() << "\n*** File Manager Stats:\n";
  llvm::errs() << UniqueRealFiles.size() << " real files found, "
               << UniqueRealDirs.size() << " real dirs found.\n";
  llvm::errs() << NumVirtualFiles << " virtual files found, "
               << NumVirtualDirs << " virtual dirs found.\n";
  llvm::errs() << NumDirLookups << " dir lookups, "
               << NumDirCacheMisses << " dir cache misses.\n";
  llvm::errs() << NumFileLookups << " file lookups, "
               << NumFileCacheMisses << " file cache misses.\n";

  llvm::errs() << "\n*** File System Stats:\n"
               << NumStatCalls << " status() calls\n"
               << NumOpenCalls << " openFileForRead() calls\n"
               << NumRealPathCalls << " getRealPath() calls\n";

  //llvm::errs() << PagesMapped << BytesOfPagesMapped << FSLookups;
}
