//===- VirtualFileSystem.h - Virtual File System Layer ----------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
/// \file
/// Defines the virtual file system interface vfs::FileSystem.
//
//===----------------------------------------------------------------------===//

#ifndef LLVM_SUPPORT_VIRTUALFILESYSTEM_H
#define LLVM_SUPPORT_VIRTUALFILESYSTEM_H

#include "llvm/ADT/IntrusiveRefCntPtr.h"
#include "llvm/ADT/STLFunctionalExtras.h"
#include "llvm/ADT/SmallVector.h"
#include "llvm/ADT/StringRef.h"
#include "llvm/Support/Chrono.h"
#include "llvm/Support/Compiler.h"
#include "llvm/Support/Errc.h"
#include "llvm/Support/Error.h"
#include "llvm/Support/ErrorOr.h"
#include "llvm/Support/ExtensibleRTTI.h"
#include "llvm/Support/FileSystem.h"
#include "llvm/Support/MemoryBuffer.h"
#include "llvm/Support/Path.h"
#include "llvm/Support/VirtualFileSystemFwd.h"
#include <atomic>
#include <cassert>
#include <cstdint>
#include <ctime>
#include <memory>
#include <optional>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

namespace llvm {

class MemoryBuffer;
class MemoryBufferRef;
class Twine;

namespace vfs {

/// The result of a \p status operation.
class Status {
  std::string Name;
  llvm::sys::fs::UniqueID UID;
  llvm::sys::TimePoint<> MTime;
  uint32_t User;
  uint32_t Group;
  uint64_t Size;
  llvm::sys::fs::file_type Type = llvm::sys::fs::file_type::status_error;
  llvm::sys::fs::perms Perms;

public:
  Status() = default;
  LLVM_ABI Status(const llvm::sys::fs::file_status &Status);
  LLVM_ABI Status(const Twine &Name, llvm::sys::fs::UniqueID UID,
                  llvm::sys::TimePoint<> MTime, uint32_t User, uint32_t Group,
                  uint64_t Size, llvm::sys::fs::file_type Type,
                  llvm::sys::fs::perms Perms);

  /// Get a copy of a Status with a different name.
  LLVM_ABI static Status copyWithNewName(const Status &In,
                                         const Twine &NewName);
  LLVM_ABI static Status copyWithNewName(const llvm::sys::fs::file_status &In,
                                         const Twine &NewName);

  /// Returns the name that should be used for this file or directory.
  StringRef getName() const { return Name; }

  /// @name Status interface from llvm::sys::fs
  /// @{
  llvm::sys::fs::file_type getType() const { return Type; }
  llvm::sys::fs::perms getPermissions() const { return Perms; }
  llvm::sys::TimePoint<> getLastModificationTime() const { return MTime; }
  llvm::sys::fs::UniqueID getUniqueID() const { return UID; }
  uint32_t getUser() const { return User; }
  uint32_t getGroup() const { return Group; }
  uint64_t getSize() const { return Size; }
  /// @}
  /// @name Status queries
  /// These are static queries in llvm::sys::fs.
  /// @{
  LLVM_ABI bool equivalent(const Status &Other) const;
  LLVM_ABI bool isDirectory() const;
  LLVM_ABI bool isStatusKnown() const;
  LLVM_ABI bool exists() const;
  /// @}
};

/// Represents an open file.
class LLVM_ABI File {
public:
  /// Destroy the file after closing it (if open).
  /// Sub-classes should generally call close() inside their destructors.  We
  /// cannot do that from the base class, since close is virtual.
  virtual ~File();

  /// Get the status of the file.
  virtual llvm::ErrorOr<Status> status() = 0;

  /// Get the name of the file
  virtual llvm::ErrorOr<std::string> getName() {
    if (auto Status = status())
      return Status->getName().str();
    else
      return Status.getError();
  }

  /// Get the contents of the file as a \p MemoryBuffer.
  virtual llvm::ErrorOr<std::unique_ptr<llvm::MemoryBuffer>>
  getBuffer(const Twine &Name, int64_t FileSize = -1,
            bool RequiresNullTerminator = true, bool IsVolatile = false) = 0;

  /// Closes the file.
  virtual std::error_code close() = 0;
};

/// A member of a directory, yielded by a directory_iterator.
/// Only information available on most platforms is included.
class directory_entry {
  std::string Path;
  llvm::sys::fs::file_type Type = llvm::sys::fs::file_type::type_unknown;

public:
  directory_entry() = default;
  directory_entry(std::string Path, llvm::sys::fs::file_type Type)
      : Path(std::move(Path)), Type(Type) {}

  llvm::StringRef path() const { return Path; }
  llvm::sys::fs::file_type type() const { return Type; }
};

namespace detail {

/// An interface for virtual file systems to provide an iterator over the
/// (non-recursive) contents of a directory.
struct LLVM_ABI DirIterImpl {
  virtual ~DirIterImpl();

  /// Sets \c CurrentEntry to the next entry in the directory on success,
  /// to directory_entry() at end,  or returns a system-defined \c error_code.
  virtual std::error_code increment() = 0;

  directory_entry CurrentEntry;
};

} // namespace detail

/// An input iterator over the entries in a virtual path, similar to
/// llvm::sys::fs::directory_iterator.
class directory_iterator {
  std::shared_ptr<detail::DirIterImpl> Impl; // Input iterator semantics on copy

public:
  directory_iterator(std::shared_ptr<detail::DirIterImpl> I)
      : Impl(std::move(I)) {
    assert(Impl.get() != nullptr && "requires non-null implementation");
    if (Impl->CurrentEntry.path().empty())
      Impl.reset(); // Normalize the end iterator to Impl == nullptr.
  }

  /// Construct an 'end' iterator.
  directory_iterator() = default;

  /// Equivalent to operator++, with an error code.
  directory_iterator &increment(std::error_code &EC) {
    assert(Impl && "attempting to increment past end");
    EC = Impl->increment();
    if (Impl->CurrentEntry.path().empty())
      Impl.reset(); // Normalize the end iterator to Impl == nullptr.
    return *this;
  }

  const directory_entry &operator*() const { return Impl->CurrentEntry; }
  const directory_entry *operator->() const { return &Impl->CurrentEntry; }

  bool operator==(const directory_iterator &RHS) const {
    if (Impl && RHS.Impl)
      return Impl->CurrentEntry.path() == RHS.Impl->CurrentEntry.path();
    return !Impl && !RHS.Impl;
  }
  bool operator!=(const directory_iterator &RHS) const {
    return !(*this == RHS);
  }
};

namespace detail {

/// Keeps state for the recursive_directory_iterator.
struct RecDirIterState {
  std::vector<directory_iterator> Stack;
  bool HasNoPushRequest = false;
};

} // end namespace detail

/// An input iterator over the recursive contents of a virtual path,
/// similar to llvm::sys::fs::recursive_directory_iterator.
class recursive_directory_iterator {
  FileSystem *FS;
  std::shared_ptr<detail::RecDirIterState>
      State; // Input iterator semantics on copy.

public:
  LLVM_ABI recursive_directory_iterator(FileSystem &FS, const Twine &Path,
                                        std::error_code &EC);

  /// Construct an 'end' iterator.
  recursive_directory_iterator() = default;

  /// Equivalent to operator++, with an error code.
  LLVM_ABI recursive_directory_iterator &increment(std::error_code &EC);

  const directory_entry &operator*() const { return *State->Stack.back(); }
  const directory_entry *operator->() const { return &*State->Stack.back(); }

  bool operator==(const recursive_directory_iterator &Other) const {
    return State == Other.State; // identity
  }
  bool operator!=(const recursive_directory_iterator &RHS) const {
    return !(*this == RHS);
  }

  /// Gets the current level. Starting path is at level 0.
  int level() const {
    assert(!State->Stack.empty() &&
           "Cannot get level without any iteration state");
    return State->Stack.size() - 1;
  }

  void no_push() { State->HasNoPushRequest = true; }
};

/// The virtual file system interface.
class LLVM_ABI FileSystem : public llvm::ThreadSafeRefCountedBase<FileSystem>,
                            public RTTIExtends<FileSystem, RTTIRoot> {
public:
  static const char ID;
  ~FileSystem() override;

  /// Get the status of the entry at \p Path, if one exists.
  virtual llvm::ErrorOr<Status> status(const Twine &Path) = 0;

  /// Get a \p File object for the text file at \p Path, if one exists.
  virtual llvm::ErrorOr<std::unique_ptr<File>>
  openFileForRead(const Twine &Path) = 0;

  /// Get a \p File object for the binary file at \p Path, if one exists.
  /// Some non-ascii based file systems perform encoding conversions
  /// when reading as a text file, and this function should be used if
  /// a file's bytes should be read as-is. On most filesystems, this
  /// is the same behaviour as openFileForRead.
  virtual llvm::ErrorOr<std::unique_ptr<File>>
  openFileForReadBinary(const Twine &Path) {
    return openFileForRead(Path);
  }

  /// This is a convenience method that opens a file, gets its content and then
  /// closes the file.
  /// The IsText parameter is used to distinguish whether the file should be
  /// opened as a binary or text file.
  llvm::ErrorOr<std::unique_ptr<llvm::MemoryBuffer>>
  getBufferForFile(const Twine &Name, int64_t FileSize = -1,
                   bool RequiresNullTerminator = true, bool IsVolatile = false,
                   bool IsText = true);

  /// Get a directory_iterator for \p Dir.
  /// \note The 'end' iterator is directory_iterator().
  virtual directory_iterator dir_begin(const Twine &Dir,
                                       std::error_code &EC) = 0;

  /// Set the working directory. This will affect all following operations on
  /// this file system and may propagate down for nested file systems.
  virtual std::error_code setCurrentWorkingDirectory(const Twine &Path) = 0;

  /// Get the working directory of this file system.
  virtual llvm::ErrorOr<std::string> getCurrentWorkingDirectory() const = 0;

  /// Gets real path of \p Path e.g. collapse all . and .. patterns, resolve
  /// symlinks. For real file system, this uses `llvm::sys::fs::real_path`.
  /// This returns errc::operation_not_permitted if not implemented by subclass.
  virtual std::error_code getRealPath(const Twine &Path,
                                      SmallVectorImpl<char> &Output);

  /// Collect the paths in the real file system that contribute to a potentially
  /// virtual directory when iterated via \a dir_begin. This can be used for
  /// directory watching.
  ///
  /// Only paths that are OS-level visible are returned, so in memory and other
  /// such entirely virtual filesystems contribute no paths.
  virtual void
  getDirectoryContentRealSources(const Twine &Dir,
                                 SmallVectorImpl<std::string> &Out) {}

  /// Check whether \p Path exists. By default this uses \c status(), but
  /// filesystems may provide a more efficient implementation if available.
  virtual bool exists(const Twine &Path);

  /// Is the file mounted on a local filesystem?
  virtual std::error_code isLocal(const Twine &Path, bool &Result);

  /// Make \a Path an absolute path.
  ///
  /// Makes \a Path absolute using the current directory if it is not already.
  /// An empty \a Path will result in the current directory.
  ///
  /// /absolute/path   => /absolute/path
  /// relative/../path => <current-directory>/relative/../path
  ///
  /// \param Path A path that is modified to be an absolute path.
  /// \returns success if \a path has been made absolute, otherwise a
  ///          platform-specific error_code.
  virtual std::error_code makeAbsolute(SmallVectorImpl<char> &Path) const;

  enum class PrintType { Summary, Contents, RecursiveContents };
  void print(raw_ostream &OS, PrintType Type = PrintType::Contents,
             unsigned IndentLevel = 0) const {
    printImpl(OS, Type, IndentLevel);
  }

  using VisitCallbackTy = llvm::function_ref<void(FileSystem &)>;
  virtual void visitChildFileSystems(VisitCallbackTy Callback) {}
  void visit(VisitCallbackTy Callback) {
    Callback(*this);
    visitChildFileSystems(Callback);
  }

#if !defined(NDEBUG) || defined(LLVM_ENABLE_DUMP)
  LLVM_DUMP_METHOD void dump() const;
#endif

protected:
  virtual void printImpl(raw_ostream &OS, PrintType Type,
                         unsigned IndentLevel) const {
    printIndent(OS, IndentLevel);
    OS << "FileSystem\n";
  }

  void printIndent(raw_ostream &OS, unsigned IndentLevel) const {
    for (unsigned i = 0; i < IndentLevel; ++i)
      OS << "  ";
  }
};

/// Gets an \p vfs::FileSystem for the 'real' file system, as seen by
/// the operating system.
/// The working directory is linked to the process's working directory.
/// (This is usually thread-hostile).
/// This may only be called outside the IO sandbox.
LLVM_ABI IntrusiveRefCntPtr<FileSystem> getRealFileSystem();

/// Opens the file Known names on the file system of getRealFileSystem(), as its
/// openFileForRead (IsText) or openFileForReadBinary would, when its status
/// and real path are known already (from a directory listing): it skips the
/// system calls that find them.
LLVM_ABI ErrorOr<std::unique_ptr<File>>
openRealFileForRead(StringRef RealName, const Status &Known, bool IsText);

/// By default, this delegates all calls to the underlying file system. This
/// is useful when derived file systems want to override some calls and still
/// proxy other calls.
class LLVM_ABI ProxyFileSystem
    : public RTTIExtends<ProxyFileSystem, FileSystem> {
public:
  static const char ID;
  explicit ProxyFileSystem(IntrusiveRefCntPtr<FileSystem> FS)
      : FS(std::move(FS)) {}

  llvm::ErrorOr<Status> status(const Twine &Path) override {
    return FS->status(Path);
  }
  bool exists(const Twine &Path) override { return FS->exists(Path); }
  llvm::ErrorOr<std::unique_ptr<File>>
  openFileForRead(const Twine &Path) override {
    return FS->openFileForRead(Path);
  }
  directory_iterator dir_begin(const Twine &Dir, std::error_code &EC) override {
    return FS->dir_begin(Dir, EC);
  }
  llvm::ErrorOr<std::string> getCurrentWorkingDirectory() const override {
    return FS->getCurrentWorkingDirectory();
  }
  std::error_code setCurrentWorkingDirectory(const Twine &Path) override {
    return FS->setCurrentWorkingDirectory(Path);
  }
  std::error_code getRealPath(const Twine &Path,
                              SmallVectorImpl<char> &Output) override {
    return FS->getRealPath(Path, Output);
  }
  void
  getDirectoryContentRealSources(const Twine &Dir,
                                 SmallVectorImpl<std::string> &Out) override {
    return FS->getDirectoryContentRealSources(Dir, Out);
  }
  std::error_code isLocal(const Twine &Path, bool &Result) override {
    return FS->isLocal(Path, Result);
  }

protected:
  FileSystem &getUnderlyingFS() const { return *FS; }
  void visitChildFileSystems(VisitCallbackTy Callback) override {
    if (FS) {
      Callback(*FS);
      FS->visitChildFileSystems(Callback);
    }
  }

private:
  IntrusiveRefCntPtr<FileSystem> FS;

  void anchor() override;
};

/// File system that tracks the number of calls to the underlying file system.
/// This is particularly useful when wrapped around \c RealFileSystem to add
/// lightweight tracking of expensive syscalls.
///
/// Templated on the counter type so callers can choose between non-atomic
/// counters (suitable for single-threaded tracing) and atomic counters
/// (suitable for tracing under concurrent access). Use the
/// \c TracingFileSystem and \c AtomicTracingFileSystem aliases below.
template <typename CounterT>
class TracingFileSystemImpl
    : public llvm::RTTIExtends<TracingFileSystemImpl<CounterT>,
                               ProxyFileSystem> {
public:
  inline static const char ID = 0;

  CounterT NumStatusCalls = 0;
  CounterT NumOpenFileForReadCalls = 0;
  CounterT NumDirBeginCalls = 0;
  CounterT NumGetRealPathCalls = 0;
  CounterT NumExistsCalls = 0;
  CounterT NumIsLocalCalls = 0;

  TracingFileSystemImpl(llvm::IntrusiveRefCntPtr<llvm::vfs::FileSystem> FS)
      : llvm::RTTIExtends<TracingFileSystemImpl<CounterT>, ProxyFileSystem>(
            std::move(FS)) {}

  ErrorOr<Status> status(const Twine &Path) override {
    ++NumStatusCalls;
    return ProxyFileSystem::status(Path);
  }

  ErrorOr<std::unique_ptr<File>> openFileForRead(const Twine &Path) override {
    ++NumOpenFileForReadCalls;
    return ProxyFileSystem::openFileForRead(Path);
  }

  directory_iterator dir_begin(const Twine &Dir, std::error_code &EC) override {
    ++NumDirBeginCalls;
    return ProxyFileSystem::dir_begin(Dir, EC);
  }

  std::error_code getRealPath(const Twine &Path,
                              SmallVectorImpl<char> &Output) override {
    ++NumGetRealPathCalls;
    return ProxyFileSystem::getRealPath(Path, Output);
  }

  bool exists(const Twine &Path) override {
    ++NumExistsCalls;
    return ProxyFileSystem::exists(Path);
  }

  std::error_code isLocal(const Twine &Path, bool &Result) override {
    ++NumIsLocalCalls;
    return ProxyFileSystem::isLocal(Path, Result);
  }

protected:
  void printImpl(raw_ostream &OS, FileSystem::PrintType Type,
                 unsigned IndentLevel) const override {
    FileSystem::printIndent(OS, IndentLevel);
    OS << "TracingFileSystem\n";
    if (Type == FileSystem::PrintType::Summary)
      return;

    FileSystem::printIndent(OS, IndentLevel);
    OS << "NumStatusCalls=" << static_cast<std::size_t>(NumStatusCalls) << "\n";
    FileSystem::printIndent(OS, IndentLevel);
    OS << "NumOpenFileForReadCalls="
       << static_cast<std::size_t>(NumOpenFileForReadCalls) << "\n";
    FileSystem::printIndent(OS, IndentLevel);
    OS << "NumDirBeginCalls=" << static_cast<std::size_t>(NumDirBeginCalls)
       << "\n";
    FileSystem::printIndent(OS, IndentLevel);
    OS << "NumGetRealPathCalls="
       << static_cast<std::size_t>(NumGetRealPathCalls) << "\n";
    FileSystem::printIndent(OS, IndentLevel);
    OS << "NumExistsCalls=" << static_cast<std::size_t>(NumExistsCalls) << "\n";
    FileSystem::printIndent(OS, IndentLevel);
    OS << "NumIsLocalCalls=" << static_cast<std::size_t>(NumIsLocalCalls)
       << "\n";

    if (Type == FileSystem::PrintType::Contents)
      Type = FileSystem::PrintType::Summary;
    this->getUnderlyingFS().print(OS, Type, IndentLevel + 1);
  }
};

/// Single-threaded tracing filesystem. Counters are plain \c std::size_t and
/// must not be incremented concurrently.
using TracingFileSystem = TracingFileSystemImpl<std::size_t>;

/// Concurrent-safe tracing filesystem. Counters are \c std::atomic<std::size_t>
/// so the proxy can be shared across threads.
using AtomicTracingFileSystem = TracingFileSystemImpl<std::atomic<std::size_t>>;

} // namespace vfs
} // namespace llvm

#endif // LLVM_SUPPORT_VIRTUALFILESYSTEM_H
