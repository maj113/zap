//===- llvm/Support/Windows/Path.inc - Windows Path Impl --------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// This file implements the Windows specific implementation of the Path API.
//
//===----------------------------------------------------------------------===//

//===----------------------------------------------------------------------===//
//=== WARNING: Implementation here must contain only generic Windows code that
//===          is guaranteed to work on *all* Windows variants.
//===----------------------------------------------------------------------===//

#include "llvm/ADT/STLExtras.h"
#include "llvm/Support/ConvertUTF.h"
#include "llvm/Support/IOSandbox.h"
#include "llvm/Support/Job.h"
#include "llvm/Support/MemAlloc.h"
#include "llvm/Support/WindowsError.h"
#include <atomic>
#include <sys/stat.h>
#include <sys/types.h>

// This header must be included last.
#include "llvm/Support/Windows/WindowsSupport.h"
#include <winioctl.h>
#include <winternl.h>

#undef max

// The Windows SDK does not declare these types.
// The WDK declares the types in `wdm.h` and `NtQueryVolumeInformationFile`
// in `ntifs.h`.
// MinGW-w64 declares all three in `winternl.h`.
typedef enum _FSINFOCLASS { FileFsDeviceInformation = 4 } FS_INFORMATION_CLASS;

typedef struct _FILE_FS_DEVICE_INFORMATION {
  DEVICE_TYPE DeviceType;
  ULONG Characteristics;
} FILE_FS_DEVICE_INFORMATION;

// Exported by `ntdll.dll`.
extern "C" NTSYSAPI NTSTATUS NTAPI NtQueryVolumeInformationFile(
    HANDLE FileHandle, PIO_STATUS_BLOCK IoStatusBlock, PVOID FsInformation,
    ULONG Length, FS_INFORMATION_CLASS FsInformationClass);

// Defined only in `wdm.h` in WDK and MinGW-w64.
#ifndef FILE_REMOVABLE_MEDIA
#define FILE_REMOVABLE_MEDIA 0x00000001
#endif
#ifndef FILE_REMOTE_DEVICE
#define FILE_REMOTE_DEVICE 0x00000010
#endif

using namespace llvm;

using llvm::sys::windows::UTF16ToUTF8;
using llvm::sys::windows::UTF8ToUTF16;
using llvm::sys::windows::widenPath;

static bool is_separator(const wchar_t value) {
  switch (value) {
  case L'\\':
  case L'/':
    return true;
  default:
    return false;
  }
}

// Long path path prefix constants (UTF-8).
static constexpr llvm::StringLiteral LongPathPrefix8 = R"(\\?\)";
static constexpr llvm::StringLiteral LongPathUNCPrefix8 = R"(\\?\UNC\)";

// Long path prefix constants (UTF-16).
static constexpr wchar_t LongPathPrefix16[] = LR"(\\?\)";
static constexpr wchar_t LongPathUNCPrefix16[] = LR"(\\?\UNC\)";

static constexpr DWORD LongPathPrefix16Len =
    static_cast<DWORD>(std::size(LongPathPrefix16) - 1);
static constexpr DWORD LongPathUNCPrefix16Len =
    static_cast<DWORD>(std::size(LongPathUNCPrefix16) - 1);

static void stripLongPathPrefix(wchar_t *&Data, DWORD &CountChars) {
  if (CountChars >= LongPathUNCPrefix16Len &&
      ::wmemcmp(Data, LongPathUNCPrefix16, LongPathUNCPrefix16Len) == 0) {
    // Convert \\?\UNC\foo\bar to \\foo\bar
    CountChars -= 6;
    Data += 6;
    Data[0] = L'\\';
  } else if (CountChars >= LongPathPrefix16Len &&
             ::wmemcmp(Data, LongPathPrefix16, LongPathPrefix16Len) == 0) {
    // Convert \\?\C:\foo to C:\foo
    CountChars -= 4;
    Data += 4;
  }
}

namespace llvm {
namespace sys {
namespace windows {

// Convert a UTF-8 path to UTF-16. Also, if the absolute equivalent of the path
// is longer than the limit that the Win32 Unicode File API can tolerate, make
// it an absolute normalized path prefixed by '\\?\'.
std::error_code widenPath(const Twine &Path8, SmallVectorImpl<wchar_t> &Path16,
                          size_t MaxPathLen) {
  assert(MaxPathLen <= MAX_PATH);

  // Several operations would convert Path8 to SmallString; more efficient to do
  // it once up front.
  SmallString<MAX_PATH> Path8Str;
  Path8.toVector(Path8Str);

  // If the path is a long path, mangled into forward slashes, normalize
  // back to backslashes here.
  if (Path8Str.starts_with("//?/"))
    llvm::sys::path::native(Path8Str, path::Style::windows_backslash);

  bool IsAbsolute = llvm::sys::path::is_absolute(Path8Str);
  // Inside a job, a relative path is the job's, not the process's.
  if (JobContext *Job = currentJob(); !IsAbsolute && Job && !Job->Cwd.empty()) {
    llvm::sys::path::make_absolute(Job->Cwd, Path8Str);
    IsAbsolute = true;
  }

  if (std::error_code EC = UTF8ToUTF16(Path8Str, Path16))
    return EC;

  size_t CurPathLen;
  if (IsAbsolute)
    CurPathLen = 0; // No contribution from current_path needed.
  else {
    CurPathLen = ::GetCurrentDirectoryW(
        0, NULL); // Returns the size including the null terminator.
    if (CurPathLen == 0)
      return mapWindowsError(::GetLastError());
  }

  if ((Path16.size() + CurPathLen) < MaxPathLen ||
      Path8Str.starts_with(LongPathPrefix8))
    return std::error_code();

  if (!IsAbsolute) {
    if (std::error_code EC = llvm::sys::fs::make_absolute(Path8Str))
      return EC;
  }

  // Remove '.' and '..' because long paths treat these as real path components.
  // Explicitly use the backslash form here, as we're prepending the \\?\
  // prefix.
  llvm::sys::path::native(Path8Str, path::Style::windows);
  llvm::sys::path::remove_dots(Path8Str, true, path::Style::windows);

  const StringRef RootName = llvm::sys::path::root_name(Path8Str);
  assert(!RootName.empty() &&
         "Root name cannot be empty for an absolute path!");

  SmallString<2 * MAX_PATH> FullPath;
  if (RootName[1] != ':') { // Check if UNC.
    FullPath.append(LongPathUNCPrefix8);
    FullPath.append(Path8Str.begin() + 2, Path8Str.end());
  } else {
    FullPath.append(LongPathPrefix8);
    FullPath.append(Path8Str);
  }

  return UTF8ToUTF16(FullPath, Path16);
}

} // end namespace windows

namespace fs {

// Zap's descriptors, below: the handle of one, and a Windows error as the C
// runtime's errno.
static HANDLE handleOf(int FD);
static std::error_code descriptorError(DWORD Error);

const file_t::value_type file_t::Invalid = INVALID_HANDLE_VALUE;

std::string getMainExecutable(const char *argv0, void *MainExecAddr) {
  auto BypassSandbox = sandbox::scopedDisable();

  SmallVector<wchar_t, MAX_PATH> PathName;
  PathName.resize_for_overwrite(PathName.capacity());
  DWORD Size = ::GetModuleFileNameW(NULL, PathName.data(), PathName.size());

  // A zero return value indicates a failure other than insufficient space.
  if (Size == 0)
    return "";

  // Insufficient space is determined by a return value equal to the size of
  // the buffer passed in.
  if (Size == PathName.capacity())
    return "";

  // On success, GetModuleFileNameW returns the number of characters written to
  // the buffer not including the NULL terminator.
  PathName.truncate(Size);

  // Convert the result from UTF-16 to UTF-8.
  SmallVector<char, MAX_PATH> PathNameUTF8;
  if (UTF16ToUTF8(PathName.data(), PathName.size(), PathNameUTF8))
    return "";

  llvm::sys::path::make_preferred(PathNameUTF8);

  SmallString<256> RealPath;
  sys::fs::real_path(PathNameUTF8, RealPath);
  if (RealPath.size())
    return std::string(RealPath);
  return std::string(PathNameUTF8.data());
}

UniqueID file_status::getUniqueID() const {
  return UniqueID(VolumeSerialNumber, PathHash);
}

TimePoint<> basic_file_status::getLastModificationTime() const {
  FILETIME Time;
  Time.dwLowDateTime = LastWriteTimeLow;
  Time.dwHighDateTime = LastWriteTimeHigh;
  return toTimePoint(Time);
}

std::error_code current_path(SmallVectorImpl<char> &result) {
  sandbox::violationIfEnabled();

  if (JobContext *Job = currentJob(); Job && !Job->Cwd.empty()) {
    result.assign(Job->Cwd.begin(), Job->Cwd.end());
    return std::error_code();
  }

  SmallVector<wchar_t, MAX_PATH> cur_path;
  DWORD len = MAX_PATH;

  do {
    cur_path.resize_for_overwrite(len);
    len = ::GetCurrentDirectoryW(cur_path.size(), cur_path.data());

    // A zero return value indicates a failure other than insufficient space.
    if (len == 0)
      return mapWindowsError(::GetLastError());

    // If there's insufficient space, the len returned is larger than the len
    // given.
  } while (len > cur_path.size());

  // On success, GetCurrentDirectoryW returns the number of characters not
  // including the null-terminator.
  cur_path.truncate(len);

  if (std::error_code EC =
          UTF16ToUTF8(cur_path.begin(), cur_path.size(), result))
    return EC;

  llvm::sys::path::make_preferred(result);
  return std::error_code();
}

std::error_code set_current_path(const Twine &path) {
  sandbox::violationIfEnabled();

  if (JobContext *Job = currentJob())
    return setJobCurrentPath(*Job, path);

  // Convert to utf-16.
  SmallVector<wchar_t, 128> wide_path;
  if (std::error_code ec = widenPath(path, wide_path))
    return ec;

  if (!::SetCurrentDirectoryW(wide_path.begin()))
    return mapWindowsError(::GetLastError());

  return std::error_code();
}

std::error_code create_directory(const Twine &path, bool IgnoreExisting,
                                 perms Perms) {
  SmallVector<wchar_t, 128> path_utf16;

  // CreateDirectoryW has a lower maximum path length as it must leave room for
  // an 8.3 filename.
  if (std::error_code ec = widenPath(path, path_utf16, MAX_PATH - 12))
    return ec;

  if (!::CreateDirectoryW(path_utf16.begin(), NULL)) {
    DWORD LastError = ::GetLastError();
    if (LastError != ERROR_ALREADY_EXISTS || !IgnoreExisting)
      return mapWindowsError(LastError);
  }

  return std::error_code();
}

std::error_code remove(const Twine &path, bool IgnoreNonExisting) {
  SmallVector<wchar_t, 128> path_utf16;

  if (std::error_code ec = widenPath(path, path_utf16))
    return ec;

  // We don't know whether this is a file or a directory, and remove() can
  // accept both. The usual way to delete a file or directory is to use one of
  // the DeleteFile or RemoveDirectory functions, but that requires you to know
  // which one it is. We could stat() the file to determine that, but that would
  // cost us additional system calls, which can be slow in a directory
  // containing a large number of files. So instead we call CreateFile directly.
  // The important part is the FILE_FLAG_DELETE_ON_CLOSE flag, which causes the
  // file to be deleted once it is closed. We also use the flags
  // FILE_FLAG_BACKUP_SEMANTICS (which allows us to open directories), and
  // FILE_FLAG_OPEN_REPARSE_POINT (don't follow symlinks).
  ScopedFileHandle h(::CreateFileW(
      c_str(path_utf16), DELETE,
      FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL,
      OPEN_EXISTING,
      FILE_ATTRIBUTE_NORMAL | FILE_FLAG_BACKUP_SEMANTICS |
          FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_DELETE_ON_CLOSE,
      NULL));
  if (!h) {
    std::error_code EC = mapWindowsError(::GetLastError());
    if (EC != errc::no_such_file_or_directory || !IgnoreNonExisting)
      return EC;
  }

  return std::error_code();
}

static std::error_code is_local_internal(SmallVectorImpl<wchar_t> &Path,
                                         bool &Result) {
  SmallVector<wchar_t, 128> VolumePath;
  size_t Len = 128;
  while (true) {
    VolumePath.resize(Len);
    BOOL Success =
        ::GetVolumePathNameW(Path.data(), VolumePath.data(), VolumePath.size());

    if (Success)
      break;

    DWORD Err = ::GetLastError();
    if (Err != ERROR_INSUFFICIENT_BUFFER)
      return mapWindowsError(Err);

    Len *= 2;
  }
  // If the output buffer has exactly enough space for the path name, but not
  // the null terminator, it will leave the output unterminated.  Push a null
  // terminator onto the end to ensure that this never happens.
  VolumePath.push_back(L'\0');
  VolumePath.truncate(wcslen(VolumePath.data()));
  const wchar_t *P = VolumePath.data();

  UINT Type = ::GetDriveTypeW(P);
  switch (Type) {
  case DRIVE_FIXED:
    Result = true;
    return std::error_code();
  case DRIVE_REMOTE:
  case DRIVE_CDROM:
  case DRIVE_RAMDISK:
  case DRIVE_REMOVABLE:
    Result = false;
    return std::error_code();
  default:
    return make_error_code(errc::no_such_file_or_directory);
  }
  llvm_unreachable("Unreachable!");
}

std::error_code is_local(const Twine &path, bool &result) {
  sandbox::violationIfEnabled();

  if (!llvm::sys::fs::exists(path) || !llvm::sys::path::has_root_path(path))
    return make_error_code(errc::no_such_file_or_directory);

  SmallString<128> Storage;
  StringRef P = path.toStringRef(Storage);

  // Convert to utf-16.
  SmallVector<wchar_t, 128> WidePath;
  if (std::error_code ec = widenPath(P, WidePath))
    return ec;
  return is_local_internal(WidePath, result);
}

static std::error_code finalPathFromHandle(HANDLE H,
                                           SmallVectorImpl<wchar_t> &Buffer,
                                           DWORD flags) {
  Buffer.resize_for_overwrite(Buffer.capacity());
  DWORD CountChars = ::GetFinalPathNameByHandleW(
      H, Buffer.begin(), Buffer.capacity(), FILE_NAME_NORMALIZED | flags);
  if (CountChars && CountChars >= Buffer.capacity()) {
    // The buffer wasn't big enough, try again.  In this case the return value
    // *does* indicate the size of the null terminator.
    Buffer.resize_for_overwrite(CountChars);
    CountChars = ::GetFinalPathNameByHandleW(H, Buffer.begin(), Buffer.size(),
                                             FILE_NAME_NORMALIZED | flags);
  }
  Buffer.truncate(CountChars);
  if (CountChars == 0)
    return mapWindowsError(GetLastError());
  return std::error_code();
}

extern "C" NTSYSAPI NTSTATUS NTAPI NtQueryInformationFile(
    HANDLE FileHandle, PIO_STATUS_BLOCK IoStatusBlock, PVOID FileInformation,
    ULONG Length, ULONG FileInformationClass);

/// FILE_FS_VOLUME_INFORMATION (FileFsVolumeInformation, 1), with room for the
/// longest label (32 characters).
struct VolumeInformation {
  LARGE_INTEGER CreationTime;
  ULONG Serial;
  ULONG LabelLength;
  BOOLEAN SupportsObjects;
  WCHAR Label[34];
};

/// How a volume names a file it opened (FileNameInformation, 9) against the
/// file's normalized name (FileNormalizedNameInformation, 48).
enum class OpenedNames : unsigned char {
  /// Not known to agree.
  Unknown,
  /// Each component as its directory spells it, whatever case the open used,
  /// but a component opened by its short (8.3) name stays short.
  ShortNames,
  /// Each component as its directory spells it: ReFS, which has no short
  /// names.
  Normalized,
};

/// GetFinalPathNameByHandleW(FILE_NAME_NORMALIZED | VOLUME_NAME_DOS) asks the
/// mount manager for the volume's DOS name on every call (about 100 us). The
/// result is that name followed by the file's normalized volume-relative path,
/// which NtQueryInformationFile gives in a few microseconds: the first file of
/// a volume takes the slow call and leaves its prefix here, keyed by the volume
/// serial number; later files of the volume reuse it.
struct VolumePrefix {
  DWORD Serial;
  unsigned Length;
  OpenedNames Names;
  wchar_t Prefix[64];
};
static VolumePrefix Prefixes[8];
static unsigned PrefixCount;
static SRWLOCK PrefixLock = SRWLOCK_INIT;

/// Whether \p Name, the opened name of a file on a volume that names files as
/// \p Names tells, is the file's normalized name. A short name is upper case
/// and at most 12 characters long (8.3): a component with a lower-case letter,
/// or a longer one, is a long name.
static bool isNormalizedName(OpenedNames Names, ArrayRef<wchar_t> Name) {
  if (Names != OpenedNames::ShortNames)
    return Names == OpenedNames::Normalized;
  size_t Length = 0;
  bool Lower = false;
  for (wchar_t C : Name) {
    if (C >= 0x80)
      return false;
    if (C == L'\\') {
      if (Length && !Lower && Length <= 12)
        return false;
      Length = 0;
      Lower = false;
      continue;
    }
    ++Length;
    Lower |= C >= L'a' && C <= L'z';
  }
  return !Length || Lower || Length > 12;
}

/// Sets \p Buffer to the real path of the file with the volume-relative name
/// \p Name on the volume \p Serial: the volume's prefix, then the name. Fails
/// if the prefix isn't known yet, or if \p Name is an opened name
/// (!\p Normalized) that may not be the normalized one.
static bool realPathFromName(ULONG Serial, ArrayRef<wchar_t> Name,
                             bool Normalized,
                             SmallVectorImpl<wchar_t> &Buffer) {
  bool Found = false;
  ::AcquireSRWLockShared(&PrefixLock);
  for (unsigned I = 0; I < PrefixCount; ++I) {
    const VolumePrefix &P = Prefixes[I];
    if (P.Serial != Serial)
      continue;
    Found = Normalized || isNormalizedName(P.Names, Name);
    if (Found) {
      Buffer.assign(P.Prefix, P.Prefix + P.Length);
      Buffer.append(Name.begin(), Name.end());
    }
    break;
  }
  ::ReleaseSRWLockShared(&PrefixLock);
  return Found;
}

/// How the volume of \p H names the files it opens. A local volume names them
/// as their directories spell them if an open of the normalized path
/// \p Prefix, \p Name with the case of each letter turned gets \p Name back as
/// its opened name; ReFS has no short names.
static OpenedNames openedNames(HANDLE H, ArrayRef<wchar_t> Prefix,
                               ArrayRef<wchar_t> Name) {
  IO_STATUS_BLOCK IoStatus;
  FILE_FS_DEVICE_INFORMATION Device;
  if (NtQueryVolumeInformationFile(H, &IoStatus, &Device, sizeof(Device),
                                   FileFsDeviceInformation) < 0 ||
      (Device.DeviceType != FILE_DEVICE_DISK &&
       Device.DeviceType != FILE_DEVICE_DISK_FILE_SYSTEM) ||
      (Device.Characteristics & FILE_REMOTE_DEVICE))
    return OpenedNames::Unknown;

  SmallVector<wchar_t, MAX_PATH> Turned(Prefix.begin(), Prefix.end());
  bool Changed = false;
  for (wchar_t C : Name) {
    if ((C >= L'a' && C <= L'z') || (C >= L'A' && C <= L'Z')) {
      C = wchar_t(C ^ 0x20);
      Changed = true;
    }
    Turned.push_back(C);
  }
  Turned.push_back(0);
  if (!Changed)
    return OpenedNames::Unknown;
  HANDLE Other = ::CreateFileW(
      Turned.data(), FILE_READ_ATTRIBUTES,
      FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
      OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
  if (Other == INVALID_HANDLE_VALUE)
    return OpenedNames::Unknown;
  alignas(8) char Opened[2 * MAX_PATH + 8];
  bool Same =
      NtQueryInformationFile(Other, &IoStatus, Opened, sizeof(Opened), 9) >=
          0 &&
      *reinterpret_cast<ULONG *>(Opened) == Name.size() * sizeof(wchar_t) &&
      std::equal(Name.begin(), Name.end(),
                 reinterpret_cast<const wchar_t *>(Opened + 4));
  ::CloseHandle(Other);
  if (!Same)
    return OpenedNames::Unknown;

  // FILE_FS_ATTRIBUTE_INFORMATION (FileFsAttributeInformation, 5).
  struct {
    ULONG Attributes;
    LONG MaximumComponentNameLength;
    ULONG NameLength;
    WCHAR Name[16];
  } FileSystem;
  if (NtQueryVolumeInformationFile(H, &IoStatus, &FileSystem,
                                   sizeof(FileSystem),
                                   FS_INFORMATION_CLASS(5)) >= 0 &&
      FileSystem.NameLength == 8 &&
      std::equal(FileSystem.Name, FileSystem.Name + 4, L"ReFS"))
    return OpenedNames::Normalized;
  return OpenedNames::ShortNames;
}

static std::error_code realPathFromHandle(HANDLE H,
                                          SmallVectorImpl<wchar_t> &Buffer,
                                          DWORD flags = VOLUME_NAME_DOS) {
  if (flags != VOLUME_NAME_DOS)
    return finalPathFromHandle(H, Buffer, flags);

  // FILE_NAME_INFORMATION for FileNormalizedNameInformation (48).
  VolumeInformation Volume;
  IO_STATUS_BLOCK IoStatus;
  alignas(8) char Name[2 * MAX_PATH + 8];
  bool Fast = NtQueryVolumeInformationFile(H, &IoStatus, &Volume,
                                           sizeof(Volume),
                                           FS_INFORMATION_CLASS(1)) >= 0 &&
              NtQueryInformationFile(H, &IoStatus, Name, sizeof(Name), 48) >= 0;
  ArrayRef<wchar_t> Normalized;
  if (Fast) {
    Normalized = ArrayRef(reinterpret_cast<const wchar_t *>(Name + 4),
                          *reinterpret_cast<ULONG *>(Name) / sizeof(wchar_t));
    if (realPathFromName(Volume.Serial, Normalized, /*Normalized=*/true,
                         Buffer))
      return std::error_code();
  }

  if (std::error_code EC = finalPathFromHandle(H, Buffer, flags))
    return EC;
  // Learn the volume's prefix: what precedes the normalized name.
  size_t Chars = Normalized.size();
  if (!Fast || Buffer.size() <= Chars || Buffer.size() - Chars >= 64 ||
      !std::equal(Normalized.begin(), Normalized.end(),
                  Buffer.end() - Chars))
    return std::error_code();
  size_t PrefixLength = Buffer.size() - Chars;
  OpenedNames Names = openedNames(
      H, ArrayRef(Buffer.begin(), PrefixLength), Normalized);
  ::AcquireSRWLockExclusive(&PrefixLock);
  bool Known = false;
  for (unsigned I = 0; I < PrefixCount; ++I)
    Known |= Prefixes[I].Serial == Volume.Serial;
  if (!Known && PrefixCount < std::size(Prefixes)) {
    VolumePrefix &P = Prefixes[PrefixCount++];
    P.Serial = Volume.Serial;
    P.Length = PrefixLength;
    P.Names = Names;
    std::copy(Buffer.begin(), Buffer.begin() + PrefixLength, P.Prefix);
  }
  ::ReleaseSRWLockExclusive(&PrefixLock);
  return std::error_code();
}

/// Converts \p Buffer, a real path realPathFromHandle gives, to \p RealPath.
static std::error_code realPathToUTF8(SmallVectorImpl<wchar_t> &Buffer,
                                      SmallVectorImpl<char> &RealPath) {
  // Strip the \\?\ prefix. We don't want it ending up in output, and such
  // paths don't get canonicalized by file APIs.
  wchar_t *Data = Buffer.data();
  DWORD CountChars = Buffer.size();
  stripLongPathPrefix(Data, CountChars);

  // Convert the result from UTF-16 to UTF-8.
  if (std::error_code EC = UTF16ToUTF8(Data, CountChars, RealPath))
    return EC;

  llvm::sys::path::make_preferred(RealPath);
  return std::error_code();
}

static std::error_code realPathFromHandle(HANDLE H,
                                          SmallVectorImpl<char> &RealPath) {
  RealPath.clear();
  SmallVector<wchar_t, MAX_PATH> Buffer;
  if (std::error_code EC = realPathFromHandle(H, Buffer))
    return EC;
  return realPathToUTF8(Buffer, RealPath);
}

static std::error_code is_local_internal(HANDLE Handle, bool &Result) {
  // Fast path for the common case: an ordinary local disk, one system call on
  // the handle. Everything else goes through the path-based check below.
  IO_STATUS_BLOCK IoStatus;
  FILE_FS_DEVICE_INFORMATION Info;
  if (::NtQueryVolumeInformationFile(Handle, &IoStatus, &Info, sizeof(Info),
                                     FileFsDeviceInformation) >= 0 &&
      (Info.DeviceType == FILE_DEVICE_DISK ||
       Info.DeviceType == FILE_DEVICE_DISK_FILE_SYSTEM) &&
      !(Info.Characteristics & (FILE_REMOVABLE_MEDIA | FILE_REMOTE_DEVICE))) {
    Result = true;
    return std::error_code();
  }

  SmallVector<wchar_t, 128> FinalPath;
  if (std::error_code EC = realPathFromHandle(Handle, FinalPath))
    return EC;
  return is_local_internal(FinalPath, Result);
}

std::error_code is_local(int FD, bool &Result) {
  sandbox::violationIfEnabled();

  HANDLE Handle = handleOf(FD);
  return is_local_internal(Handle, Result);
}

static std::error_code setDeleteDisposition(HANDLE Handle, bool Delete) {
  // Clear the FILE_DISPOSITION_INFO flag first, before checking if it's a
  // network file. On Windows 7 the function realPathFromHandle() below fails
  // if the FILE_DISPOSITION_INFO flag was already set to 'DeleteFile = true' by
  // a prior call.
  FILE_DISPOSITION_INFO Disposition;
  Disposition.DeleteFile = false;
  if (!SetFileInformationByHandle(Handle, FileDispositionInfo, &Disposition,
                                  sizeof(Disposition)))
    return mapWindowsError(::GetLastError());
  if (!Delete)
    return std::error_code();

  // Check if the file is on a network (non-local) drive. If so, don't
  // continue when DeleteFile is true, since it prevents opening the file for
  // writes.
  bool IsLocal;
  if (std::error_code EC = is_local_internal(Handle, IsLocal))
    return EC;

  if (!IsLocal)
    return errc::not_supported;

  // The file is on a local drive, we can safely set FILE_DISPOSITION_INFO's
  // flag.
  Disposition.DeleteFile = true;
  if (!SetFileInformationByHandle(Handle, FileDispositionInfo, &Disposition,
                                  sizeof(Disposition)))
    return mapWindowsError(::GetLastError());
  return std::error_code();
}

static std::error_code rename_internal(HANDLE FromHandle, const Twine &To,
                                       bool ReplaceIfExists) {
  SmallVector<wchar_t, 0> ToWide;
  if (auto EC = widenPath(To, ToWide))
    return EC;

  std::vector<char> RenameInfoBuf(sizeof(FILE_RENAME_INFO) - sizeof(wchar_t) +
                                  (ToWide.size() * sizeof(wchar_t)));
  FILE_RENAME_INFO &RenameInfo =
      *reinterpret_cast<FILE_RENAME_INFO *>(RenameInfoBuf.data());
  RenameInfo.ReplaceIfExists = ReplaceIfExists;
  RenameInfo.RootDirectory = 0;
  RenameInfo.FileNameLength = ToWide.size() * sizeof(wchar_t);
  std::copy(ToWide.begin(), ToWide.end(), &RenameInfo.FileName[0]);

  SetLastError(ERROR_SUCCESS);
  if (!SetFileInformationByHandle(FromHandle, FileRenameInfo, &RenameInfo,
                                  RenameInfoBuf.size())) {
    unsigned Error = GetLastError();
    if (Error == ERROR_SUCCESS)
      Error = ERROR_CALL_NOT_IMPLEMENTED; // Wine doesn't always set error code.
    return mapWindowsError(Error);
  }

  return std::error_code();
}

static std::error_code rename_handle(HANDLE FromHandle, const Twine &To) {
  SmallVector<wchar_t, 128> WideTo;
  if (std::error_code EC = widenPath(To, WideTo))
    return EC;

  // We normally expect this loop to succeed after a few iterations. If it
  // requires more than 200 tries, it's more likely that the failures are due to
  // a true error, so stop trying.
  for (unsigned Retry = 0; Retry != 200; ++Retry) {
    auto EC = rename_internal(FromHandle, To, true);

    if (EC ==
        std::error_code(ERROR_CALL_NOT_IMPLEMENTED, std::system_category())) {
      // Wine doesn't support SetFileInformationByHandle in rename_internal.
      // Fall back to MoveFileEx.
      SmallVector<wchar_t, MAX_PATH> WideFrom;
      if (std::error_code EC2 = realPathFromHandle(FromHandle, WideFrom))
        return EC2;
      if (::MoveFileExW(WideFrom.begin(), WideTo.begin(),
                        MOVEFILE_REPLACE_EXISTING))
        return std::error_code();
      return mapWindowsError(GetLastError());
    }

    if (!EC || EC != errc::permission_denied)
      return EC;

    // The destination file probably exists and is currently open in another
    // process, either because the file was opened without FILE_SHARE_DELETE or
    // it is mapped into memory (e.g. using MemoryBuffer). Rename it in order to
    // move it out of the way of the source file. Use FILE_FLAG_DELETE_ON_CLOSE
    // to arrange for the destination file to be deleted when the other process
    // closes it.
    ScopedFileHandle ToHandle(
        ::CreateFileW(WideTo.begin(), GENERIC_READ | DELETE,
                      FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                      NULL, OPEN_EXISTING,
                      FILE_ATTRIBUTE_NORMAL | FILE_FLAG_DELETE_ON_CLOSE, NULL));
    if (!ToHandle) {
      auto EC = mapWindowsError(GetLastError());
      // Another process might have raced with us and moved the existing file
      // out of the way before we had a chance to open it. If that happens, try
      // to rename the source file again.
      if (EC == errc::no_such_file_or_directory)
        continue;
      return EC;
    }

    BY_HANDLE_FILE_INFORMATION FI;
    if (!GetFileInformationByHandle(ToHandle, &FI))
      return mapWindowsError(GetLastError());

    // Try to find a unique new name for the destination file.
    for (unsigned UniqueId = 0; UniqueId != 200; ++UniqueId) {
      std::string TmpFilename = (To + ".tmp" + utostr(UniqueId)).str();
      if (auto EC = rename_internal(ToHandle, TmpFilename, false)) {
        if (EC == errc::file_exists || EC == errc::permission_denied) {
          // Again, another process might have raced with us and moved the file
          // before we could move it. Check whether this is the case, as it
          // might have caused the permission denied error. If that was the
          // case, we don't need to move it ourselves.
          ScopedFileHandle ToHandle2(::CreateFileW(
              WideTo.begin(), 0,
              FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL,
              OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL));
          if (!ToHandle2) {
            auto EC = mapWindowsError(GetLastError());
            if (EC == errc::no_such_file_or_directory)
              break;
            return EC;
          }
          BY_HANDLE_FILE_INFORMATION FI2;
          if (!GetFileInformationByHandle(ToHandle2, &FI2))
            return mapWindowsError(GetLastError());
          if (FI.nFileIndexHigh != FI2.nFileIndexHigh ||
              FI.nFileIndexLow != FI2.nFileIndexLow ||
              FI.dwVolumeSerialNumber != FI2.dwVolumeSerialNumber)
            break;
          continue;
        }
        return EC;
      }
      break;
    }

    // Okay, the old destination file has probably been moved out of the way at
    // this point, so try to rename the source file again. Still, another
    // process might have raced with us to create and open the destination
    // file, so we need to keep doing this until we succeed.
  }

  // The most likely root cause.
  return errc::permission_denied;
}

std::error_code rename(const Twine &From, const Twine &To) {
  // Convert to utf-16.
  SmallVector<wchar_t, 128> WideFrom;
  if (std::error_code EC = widenPath(From, WideFrom))
    return EC;

  ScopedFileHandle FromHandle;
  // Retry this a few times to defeat badly behaved file system scanners.
  for (unsigned Retry = 0; Retry != 200; ++Retry) {
    if (Retry != 0)
      ::Sleep(10);
    // `FILE_FLAG_BACKUP_SEMANTICS` must be used to create a handle to a
    // directory.
    FromHandle =
        ::CreateFileW(WideFrom.begin(), GENERIC_READ | DELETE,
                      FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                      NULL, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, NULL);
    if (FromHandle)
      break;

    // We don't want to loop if the file doesn't exist.
    auto EC = mapWindowsError(GetLastError());
    if (EC == errc::no_such_file_or_directory)
      return EC;
  }
  if (!FromHandle)
    return mapWindowsError(GetLastError());

  return rename_handle(FromHandle, To);
}

std::error_code resize_file(int FD, uint64_t Size) {
  // As the C runtime's _chsize_s: the end moves, the file position stays.
  HANDLE Handle = handleOf(FD);
  LARGE_INTEGER Zero = {}, Position, End;
  End.QuadPart = int64_t(Size);
  if (!::SetFilePointerEx(Handle, Zero, &Position, FILE_CURRENT) ||
      !::SetFilePointerEx(Handle, End, nullptr, FILE_BEGIN) ||
      !::SetEndOfFile(Handle) ||
      !::SetFilePointerEx(Handle, Position, nullptr, FILE_BEGIN))
    return descriptorError(::GetLastError());
  return std::error_code();
}

std::error_code access(const Twine &Path, AccessMode Mode) {
  sandbox::violationIfEnabled();

  SmallVector<wchar_t, 128> PathUtf16;

  if (std::error_code EC = widenPath(Path, PathUtf16))
    return EC;

  DWORD Attributes = ::GetFileAttributesW(PathUtf16.begin());

  if (Attributes == INVALID_FILE_ATTRIBUTES) {
    // Avoid returning unexpected error codes when querying for existence.
    if (Mode == AccessMode::Exist)
      return errc::no_such_file_or_directory;

    // See if the file didn't actually exist.
    DWORD LastError = ::GetLastError();
    if (LastError != ERROR_FILE_NOT_FOUND && LastError != ERROR_PATH_NOT_FOUND)
      return mapWindowsError(LastError);
    return errc::no_such_file_or_directory;
  }

  if (Mode == AccessMode::Write && (Attributes & FILE_ATTRIBUTE_READONLY))
    return errc::permission_denied;

  if (Mode == AccessMode::Execute && (Attributes & FILE_ATTRIBUTE_DIRECTORY))
    return errc::permission_denied;

  return std::error_code();
}

bool can_execute(const Twine &Path) {
  return !access(Path, AccessMode::Execute) ||
         !access(Path + ".exe", AccessMode::Execute);
}

bool equivalent(file_status A, file_status B) {
  assert(status_known(A) && status_known(B));
  return A.getUniqueID() == B.getUniqueID();
}

std::error_code equivalent(const Twine &A, const Twine &B, bool &result) {
  sandbox::violationIfEnabled();

  file_status fsA, fsB;
  if (std::error_code ec = status(A, fsA))
    return ec;
  if (std::error_code ec = status(B, fsB))
    return ec;
  result = equivalent(fsA, fsB);
  return std::error_code();
}

static bool isReservedName(StringRef path) {
  // This list of reserved names comes from MSDN, at:
  // http://msdn.microsoft.com/en-us/library/aa365247%28v=vs.85%29.aspx
  static const char *const sReservedNames[] = {
      "nul",  "con",  "prn",  "aux",  "com1", "com2", "com3", "com4",
      "com5", "com6", "com7", "com8", "com9", "lpt1", "lpt2", "lpt3",
      "lpt4", "lpt5", "lpt6", "lpt7", "lpt8", "lpt9"};

  // First, check to see if this is a device namespace, which always
  // starts with \\.\, since device namespaces are not legal file paths.
  if (path.starts_with("\\\\.\\"))
    return true;

  // Then compare against the list of ancient reserved names.
  for (size_t i = 0; i < std::size(sReservedNames); ++i) {
    if (path.equals_insensitive(sReservedNames[i]))
      return true;
  }

  // The path isn't what we consider reserved.
  return false;
}

static file_type file_type_from_attrs(DWORD Attrs) {
  return (Attrs & FILE_ATTRIBUTE_DIRECTORY) ? file_type::directory_file
                                            : file_type::regular_file;
}

static perms perms_from_attrs(DWORD Attrs) {
  return (Attrs & FILE_ATTRIBUTE_READONLY) ? (all_read | all_exe) : all_all;
}

/// FILE_STAT_BASIC_INFORMATION (FileStatBasicInformation, 77), Windows 11
/// 24H2 and later: what GetFileInformationByHandle reports, with the device
/// type and the volume's 64-bit serial number, in one query of a handle or of
/// a path (NtQueryInformationByName, which opens nothing).
struct StatBasicInformation {
  LARGE_INTEGER FileId;
  LARGE_INTEGER CreationTime;
  LARGE_INTEGER LastAccessTime;
  LARGE_INTEGER LastWriteTime;
  LARGE_INTEGER ChangeTime;
  LARGE_INTEGER AllocationSize;
  LARGE_INTEGER EndOfFile;
  ULONG FileAttributes;
  ULONG ReparseTag;
  ULONG NumberOfLinks;
  ULONG DeviceType;
  ULONG DeviceCharacteristics;
  ULONG Reserved;
  LARGE_INTEGER VolumeSerialNumber;
  UCHAR FileId128[16];
};
static_assert(sizeof(StatBasicInformation) == 104,
              "FILE_STAT_BASIC_INFORMATION layout");
constexpr ULONG FileStatBasicInformation = 77;

extern "C" NTSYSAPI NTSTATUS NTAPI RtlDosPathNameToNtPathName_U_WithStatus(
    PCWSTR DosFileName, PUNICODE_STRING NtFileName, PWSTR *FilePart,
    PVOID RelativeName);

using QueryInformationByNameFn = NTSTATUS(NTAPI *)(POBJECT_ATTRIBUTES,
                                                   PIO_STATUS_BLOCK, PVOID,
                                                   ULONG, ULONG);

/// NtQueryInformationByName where the system knows FileStatBasicInformation,
/// else null.
static QueryInformationByNameFn queryInformationByName() {
  static std::atomic<QueryInformationByNameFn> Fn;
  static std::atomic<bool> Known;
  if (!Known.load(std::memory_order_acquire)) {
    QueryInformationByNameFn Found = nullptr;
    if (GetWindowsOSVersion() >= llvm::VersionTuple(10, 0, 0, 26100))
      Found = reinterpret_cast<QueryInformationByNameFn>(
          reinterpret_cast<void *>(::GetProcAddress(
              ::GetModuleHandleW(L"ntdll.dll"), "NtQueryInformationByName")));
    Fn.store(Found, std::memory_order_relaxed);
    Known.store(true, std::memory_order_release);
  }
  return Fn.load(std::memory_order_relaxed);
}

/// The volumes whose 64-bit serial number has the 32-bit one of
/// GetFileInformationByHandle as its low half, and the file index as the file
/// ID: checked against GetFileInformationByHandle at the first file of each
/// volume.
struct CheckedVolume {
  ULONGLONG Serial;
  bool Matches;
};
static CheckedVolume CheckedVolumes[16];
static unsigned CheckedVolumeCount;
static SRWLOCK CheckedVolumeLock = SRWLOCK_INIT;

/// Whether Info of a file on a checked volume stands for status(): 1 if it
/// does, 0 if not, -1 if the volume is not checked yet. Only a regular file
/// or a directory of a local disk volume, with a file ID and without a
/// reparse point (status() follows it), can stand for it.
static int standsForStatus(const StatBasicInformation &Info) {
  if ((Info.DeviceType != FILE_DEVICE_DISK &&
       Info.DeviceType != FILE_DEVICE_DISK_FILE_SYSTEM) ||
      (Info.DeviceCharacteristics & FILE_REMOTE_DEVICE) ||
      (Info.FileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) ||
      !Info.FileId.QuadPart)
    return 0;
  ULONGLONG Serial = ULONGLONG(Info.VolumeSerialNumber.QuadPart);
  int Result = -1;
  ::AcquireSRWLockShared(&CheckedVolumeLock);
  for (unsigned I = 0; I < CheckedVolumeCount; ++I)
    if (CheckedVolumes[I].Serial == Serial)
      Result = CheckedVolumes[I].Matches;
  ::ReleaseSRWLockShared(&CheckedVolumeLock);
  return Result;
}

/// Records whether Info's volume reports Info as \p Handle, the
/// GetFileInformationByHandle of the same file, does.
static bool checkVolume(const StatBasicInformation &Info,
                        const BY_HANDLE_FILE_INFORMATION &Handle) {
  ULONGLONG Serial = ULONGLONG(Info.VolumeSerialNumber.QuadPart);
  bool Matches =
      uint32_t(Serial) == Handle.dwVolumeSerialNumber &&
      uint64_t(Info.FileId.QuadPart) ==
          ((uint64_t(Handle.nFileIndexHigh) << 32) | Handle.nFileIndexLow);
  ::AcquireSRWLockExclusive(&CheckedVolumeLock);
  bool Known = false;
  for (unsigned I = 0; I < CheckedVolumeCount; ++I)
    Known |= CheckedVolumes[I].Serial == Serial;
  if (!Known && CheckedVolumeCount < std::size(CheckedVolumes))
    CheckedVolumes[CheckedVolumeCount++] = {Serial, Matches};
  ::ReleaseSRWLockExclusive(&CheckedVolumeLock);
  return Matches;
}

static file_status statusFromBasic(const StatBasicInformation &Info) {
  uint64_t Access = uint64_t(Info.LastAccessTime.QuadPart);
  uint64_t Write = uint64_t(Info.LastWriteTime.QuadPart);
  uint64_t Size = uint64_t(Info.EndOfFile.QuadPart);
  return file_status(file_type_from_attrs(Info.FileAttributes),
                     perms_from_attrs(Info.FileAttributes),
                     uint32_t(Access >> 32), uint32_t(Access),
                     uint32_t(Write >> 32), uint32_t(Write),
                     uint32_t(Info.VolumeSerialNumber.QuadPart),
                     uint32_t(Size >> 32), uint32_t(Size),
                     uint64_t(Info.FileId.QuadPart));
}

/// status() of the open file H from one FileStatBasicInformation query, where
/// that stands for GetFileType and GetFileInformationByHandle; else false.
static bool statusFromHandle(HANDLE H, file_status &Result) {
  StatBasicInformation Info;
  IO_STATUS_BLOCK IoStatus;
  if (!queryInformationByName() ||
      NtQueryInformationFile(H, &IoStatus, &Info, sizeof(Info),
                             FileStatBasicInformation) < 0)
    return false;
  int Stands = standsForStatus(Info);
  if (Stands < 0) {
    BY_HANDLE_FILE_INFORMATION Handle;
    Stands = ::GetFileInformationByHandle(H, &Handle) &&
             checkVolume(Info, Handle);
  }
  if (Stands <= 0)
    return false;
  Result = statusFromBasic(Info);
  return true;
}

static std::error_code getStatus(HANDLE FileHandle, file_status &Result) {
  SmallVector<wchar_t, MAX_PATH> ntPath;
  if (FileHandle == INVALID_HANDLE_VALUE)
    goto handle_status_error;
  if (statusFromHandle(FileHandle, Result))
    return std::error_code();

  switch (::GetFileType(FileHandle)) {
  default:
    llvm_unreachable("Don't know anything about this file type");
  case FILE_TYPE_UNKNOWN: {
    DWORD Err = ::GetLastError();
    if (Err != NO_ERROR)
      return mapWindowsError(Err);
    Result = file_status(file_type::type_unknown);
    return std::error_code();
  }
  case FILE_TYPE_DISK:
    break;
  case FILE_TYPE_CHAR:
    Result = file_status(file_type::character_file);
    return std::error_code();
  case FILE_TYPE_PIPE:
    Result = file_status(file_type::fifo_file);
    return std::error_code();
  }

  BY_HANDLE_FILE_INFORMATION Info;
  if (!::GetFileInformationByHandle(FileHandle, &Info))
    goto handle_status_error;

  // The file index identifies the file on its volume: NTFS, ReFS and FAT keep
  // it while the file exists, which covers the life of a compile or a link,
  // and it costs nothing more than this call (a canonical path costs several
  // more system calls per status). A file system that reports no index gets a
  // hash of the file's canonical NT path instead.
  uint64_t PathHash;
  PathHash = (static_cast<uint64_t>(Info.nFileIndexHigh) << 32ULL) |
             static_cast<uint64_t>(Info.nFileIndexLow);
  if (!PathHash && !realPathFromHandle(FileHandle, ntPath, VOLUME_NAME_NT))
    PathHash = hash_combine_range(ntPath);

  Result = file_status(
      file_type_from_attrs(Info.dwFileAttributes),
      perms_from_attrs(Info.dwFileAttributes),
      Info.ftLastAccessTime.dwHighDateTime, Info.ftLastAccessTime.dwLowDateTime,
      Info.ftLastWriteTime.dwHighDateTime, Info.ftLastWriteTime.dwLowDateTime,
      Info.dwVolumeSerialNumber, Info.nFileSizeHigh, Info.nFileSizeLow,
      PathHash);
  return std::error_code();

handle_status_error:
  std::error_code Err = mapLastWindowsError();
  if (Err == std::errc::no_such_file_or_directory)
    Result = file_status(file_type::file_not_found);
  else if (Err == std::errc::permission_denied)
    Result = file_status(file_type::type_unknown);
  else
    Result = file_status(file_type::status_error);
  return Err;
}

std::error_code status(const Twine &path, file_status &result, bool Follow) {
  sandbox::violationIfEnabled();

  SmallString<128> path_storage;
  SmallVector<wchar_t, 128> path_utf16;

  StringRef path8 = path.toStringRef(path_storage);
  if (isReservedName(path8)) {
    result = file_status(file_type::character_file);
    return std::error_code();
  }

  if (std::error_code ec = widenPath(path8, path_utf16))
    return ec;

  // One query by name answers where it stands for the open and the queries
  // of the handle below: the same path, made an NT path as CreateFileW makes
  // it, and opened as it opens it. A missing file or directory gives the
  // error CreateFileW gives.
  StatBasicInformation Info;
  bool CheckInfo = false;
  if (QueryInformationByNameFn Query = Follow ? queryInformationByName()
                                              : nullptr) {
    UNICODE_STRING NtPath;
    if (RtlDosPathNameToNtPathName_U_WithStatus(path_utf16.begin(), &NtPath,
                                                nullptr, nullptr) >= 0) {
      OBJECT_ATTRIBUTES Attributes;
      InitializeObjectAttributes(&Attributes, &NtPath, OBJ_CASE_INSENSITIVE,
                                 nullptr, nullptr);
      IO_STATUS_BLOCK IoStatus;
      NTSTATUS Status = Query(&Attributes, &IoStatus, &Info, sizeof(Info),
                              FileStatBasicInformation);
      ::RtlFreeUnicodeString(&NtPath);
      constexpr NTSTATUS NameNotFound = NTSTATUS(0xC0000034);
      constexpr NTSTATUS PathNotFound = NTSTATUS(0xC000003A);
      if (Status == NameNotFound || Status == PathNotFound) {
        result = file_status(file_type::file_not_found);
        return mapWindowsError(Status == NameNotFound ? ERROR_FILE_NOT_FOUND
                                                      : ERROR_PATH_NOT_FOUND);
      }
      if (Status >= 0) {
        int Stands = standsForStatus(Info);
        if (Stands > 0) {
          result = statusFromBasic(Info);
          return std::error_code();
        }
        CheckInfo = Stands < 0;
      }
    }
  }

  DWORD Flags = FILE_FLAG_BACKUP_SEMANTICS;
  if (!Follow) {
    DWORD attr = ::GetFileAttributesW(path_utf16.begin());
    if (attr == INVALID_FILE_ATTRIBUTES)
      return getStatus(INVALID_HANDLE_VALUE, result);

    // Handle reparse points.
    if (attr & FILE_ATTRIBUTE_REPARSE_POINT)
      Flags |= FILE_FLAG_OPEN_REPARSE_POINT;
  }

  ScopedFileHandle h(
      ::CreateFileW(path_utf16.begin(), 0, // Attributes only.
                    FILE_SHARE_DELETE | FILE_SHARE_READ | FILE_SHARE_WRITE,
                    NULL, OPEN_EXISTING, Flags, 0));
  if (!h)
    return getStatus(INVALID_HANDLE_VALUE, result);

  // The first file of a volume: check what the query reports.
  BY_HANDLE_FILE_INFORMATION Handle;
  if (CheckInfo && ::GetFileInformationByHandle(h, &Handle))
    checkVolume(Info, Handle);
  return getStatus(h, result);
}

std::error_code status(int FD, file_status &Result) {
  sandbox::violationIfEnabled();

  HANDLE FileHandle = handleOf(FD);
  return getStatus(FileHandle, Result);
}

std::error_code status(file_t FileHandle, file_status &Result) {
  sandbox::violationIfEnabled();

  return getStatus(FileHandle.get(), Result);
}

ErrorOr<uint64_t> file_size(file_t FileHandle) {
  LARGE_INTEGER FileSize;
  if (!::GetFileSizeEx(FileHandle.get(), &FileSize))
    return mapLastWindowsError();
  return FileSize.QuadPart;
}

std::error_code mapped_file_region::init(sys::fs::file_t OrigFileHandle,
                                         uint64_t Offset, mapmode Mode,
                                         const char *Name) {
  this->Mode = Mode;
  if (!OrigFileHandle.isValid())
    return make_error_code(errc::bad_file_descriptor);

  DWORD flprotect;
  switch (Mode) {
  case readonly:
    flprotect = PAGE_READONLY;
    break;
  case readwrite:
    flprotect = PAGE_READWRITE;
    break;
  case priv:
    flprotect = PAGE_WRITECOPY;
    break;
  }

  SmallVector<wchar_t, 128> NameUTF16;
  if (Name)
    if (std::error_code EC = UTF8ToUTF16(Name, NameUTF16))
      return EC;

  HANDLE FileMappingHandle =
      ::CreateFileMappingW(OrigFileHandle.get(), 0, flprotect, Hi_32(Size),
                           Lo_32(Size), Name ? c_str(NameUTF16) : 0);
  if (FileMappingHandle == NULL) {
    std::error_code ec = mapWindowsError(GetLastError());
    return ec;
  }

  DWORD dwDesiredAccess;
  switch (Mode) {
  case readonly:
    dwDesiredAccess = FILE_MAP_READ;
    break;
  case readwrite:
    dwDesiredAccess = FILE_MAP_WRITE;
    break;
  case priv:
    dwDesiredAccess = FILE_MAP_COPY;
    break;
  }
  Mapping = ::MapViewOfFile(FileMappingHandle, dwDesiredAccess, Offset >> 32,
                            Offset & 0xffffffff, Size);
  if (Mapping == NULL) {
    std::error_code ec = mapWindowsError(GetLastError());
    ::CloseHandle(FileMappingHandle);
    return ec;
  }

  if (Size == 0) {
    MEMORY_BASIC_INFORMATION mbi;
    SIZE_T Result = VirtualQuery(Mapping, &mbi, sizeof(mbi));
    if (Result == 0) {
      std::error_code ec = mapWindowsError(GetLastError());
      ::UnmapViewOfFile(Mapping);
      ::CloseHandle(FileMappingHandle);
      return ec;
    }
    Size = mbi.RegionSize;
  }

  // Close the file mapping handle, as it's kept alive by the file mapping. But
  // neither the file mapping nor the file mapping handle keep the file handle
  // alive, so we need to keep a reference to the file in case all other handles
  // are closed and the file is deleted, which may cause invalid data to be read
  // from the file.
  ::CloseHandle(FileMappingHandle);
  HANDLE H;
  if (!::DuplicateHandle(::GetCurrentProcess(), OrigFileHandle.get(),
                         ::GetCurrentProcess(), &H, 0, 0,
                         DUPLICATE_SAME_ACCESS)) {
    std::error_code ec = mapWindowsError(GetLastError());
    ::UnmapViewOfFile(Mapping);
    return ec;
  }

  FileHandle = H;
  return std::error_code();
}

mapped_file_region::mapped_file_region(sys::fs::file_t fd, mapmode mode,
                                       size_t length, uint64_t offset,
                                       std::error_code &ec, const char *name)
    : Size(length) {
  sandbox::violationIfEnabled();

  ec = init(fd, offset, mode, name);
  if (ec)
    copyFrom(mapped_file_region());
}

static bool hasFlushBufferKernelBug() {
  static bool Ret{GetWindowsOSVersion() < llvm::VersionTuple(10, 0, 0, 17763)};
  return Ret;
}

static bool isEXE(StringRef Magic) {
  static const char PEMagic[] = {'P', 'E', '\0', '\0'};
  if (Magic.starts_with(StringRef("MZ")) && Magic.size() >= 0x3c + 4) {
    uint32_t off = read32le(Magic.data() + 0x3c);
    // PE/COFF file, either EXE or DLL.
    if (Magic.substr(off).starts_with(StringRef(PEMagic, sizeof(PEMagic))))
      return true;
  }
  return false;
}

void mapped_file_region::unmapImpl() {
  if (Mapping) {
    // Flush sparse files to avoid data loss.
    BY_HANDLE_FILE_INFORMATION FI;
    if (::GetFileInformationByHandle(FileHandle.get(), &FI) &&
        (FI.dwFileAttributes & FILE_ATTRIBUTE_SPARSE_FILE) != 0)
      ::FlushViewOfFile(Mapping, Size);

    bool Exe = isEXE(StringRef((char *)Mapping, Size));

    ::UnmapViewOfFile(Mapping);

    if (Mode == mapmode::readwrite) {
      bool DoFlush = Exe && hasFlushBufferKernelBug();
      // There is a Windows kernel bug, the exact trigger conditions of which
      // are not well understood.  When triggered, dirty pages are not properly
      // flushed and subsequent process's attempts to read a file can return
      // invalid data.  Calling FlushFileBuffers on the write handle is
      // sufficient to ensure that this bug is not triggered.
      // The bug only occurs when writing an executable and executing it right
      // after, under high I/O pressure.
      if (!DoFlush) {
        // Separately, on VirtualBox Shared Folder mounts, writes via memory
        // maps always end up unflushed (regardless of version of Windows),
        // unless flushed with this explicit call, if they are renamed with
        // SetFileInformationByHandle(FileRenameInfo) before closing the output
        // handle.
        //
        // As the flushing is quite expensive, use a heuristic to limit the
        // cases where we do the flushing. Only do the flushing if we aren't
        // sure we are on a local file system.
        bool IsLocal = false;
        // Not checking the return value here - if the check fails, assume the
        // file isn't local.
        is_local_internal(FileHandle.get(), IsLocal);
        DoFlush = !IsLocal;
      }
      if (DoFlush)
        ::FlushFileBuffers(FileHandle.get());
    }

    ::CloseHandle(FileHandle.get());
  }
}

void mapped_file_region::dontNeedImpl() {}

void mapped_file_region::willNeedImpl() {
  struct MEMORY_RANGE_ENTRY {
    PVOID VirtualAddress;
    SIZE_T NumberOfBytes;
  };
  // PrefetchVirtualMemory is only available on Windows 8 and later. Since we
  // still support compilation on Windows 7, we load the function dynamically.
  typedef BOOL(WINAPI * PrefetchVirtualMemory_t)(
      HANDLE hProcess, ULONG_PTR NumberOfEntries,
      MEMORY_RANGE_ENTRY * VirtualAddresses, ULONG Flags);

  static auto pfnPrefetchVirtualMemory = []() -> PrefetchVirtualMemory_t {
    HMODULE kernelM =
        llvm::sys::windows::loadSystemModuleSecure(L"kernel32.dll");
    if (!kernelM)
      return nullptr;
    return (PrefetchVirtualMemory_t)(void *)::GetProcAddress(
        kernelM, "PrefetchVirtualMemory");
  }();
  if (pfnPrefetchVirtualMemory) {
    MEMORY_RANGE_ENTRY Range{Mapping, Size};
    pfnPrefetchVirtualMemory(::GetCurrentProcess(), 1, &Range, 0);
  }
}

std::error_code mapped_file_region::sync() const {
  if (!::FlushViewOfFile(Mapping, Size))
    return mapWindowsError(GetLastError());
  if (!::FlushFileBuffers(FileHandle.get()))
    return mapWindowsError(GetLastError());
  return std::error_code();
}

int mapped_file_region::alignment() {
  SYSTEM_INFO SysInfo;
  ::GetSystemInfo(&SysInfo);
  return SysInfo.dwAllocationGranularity;
}

static basic_file_status status_from_find_data(WIN32_FIND_DATAW *FindData) {
  return basic_file_status(file_type_from_attrs(FindData->dwFileAttributes),
                           perms_from_attrs(FindData->dwFileAttributes),
                           FindData->ftLastAccessTime.dwHighDateTime,
                           FindData->ftLastAccessTime.dwLowDateTime,
                           FindData->ftLastWriteTime.dwHighDateTime,
                           FindData->ftLastWriteTime.dwLowDateTime,
                           FindData->nFileSizeHigh, FindData->nFileSizeLow);
}

std::error_code detail::directory_iterator_construct(detail::DirIterState &IT,
                                                     StringRef Path,
                                                     bool FollowSymlinks) {
  sandbox::violationIfEnabled();

  SmallVector<wchar_t, 128> PathUTF16;

  if (std::error_code EC = widenPath(Path, PathUTF16))
    return EC;

  // Convert path to the format that Windows is happy with.
  size_t PathUTF16Len = PathUTF16.size();
  if (PathUTF16Len > 0 && !is_separator(PathUTF16[PathUTF16Len - 1]) &&
      PathUTF16[PathUTF16Len - 1] != L':') {
    PathUTF16.push_back(L'\\');
    PathUTF16.push_back(L'*');
  } else {
    PathUTF16.push_back(L'*');
  }

  //  Get the first directory entry.
  WIN32_FIND_DATAW FirstFind;
  ScopedFindHandle FindHandle(::FindFirstFileExW(
      c_str(PathUTF16), FindExInfoBasic, &FirstFind, FindExSearchNameMatch,
      NULL, FIND_FIRST_EX_LARGE_FETCH));
  if (!FindHandle)
    return mapWindowsError(::GetLastError());

  size_t FilenameLen = ::wcslen(FirstFind.cFileName);
  while ((FilenameLen == 1 && FirstFind.cFileName[0] == L'.') ||
         (FilenameLen == 2 && FirstFind.cFileName[0] == L'.' &&
          FirstFind.cFileName[1] == L'.'))
    if (!::FindNextFileW(FindHandle, &FirstFind)) {
      DWORD LastError = ::GetLastError();
      // Check for end.
      if (LastError == ERROR_NO_MORE_FILES)
        return detail::directory_iterator_destruct(IT);
      return mapWindowsError(LastError);
    } else {
      FilenameLen = ::wcslen(FirstFind.cFileName);
    }

  // Construct the current directory entry.
  SmallString<128> DirectoryEntryNameUTF8;
  if (std::error_code EC =
          UTF16ToUTF8(FirstFind.cFileName, ::wcslen(FirstFind.cFileName),
                      DirectoryEntryNameUTF8))
    return EC;

  IT.IterationHandle = intptr_t(FindHandle.take());
  SmallString<128> DirectoryEntryPath(Path);
  path::append(DirectoryEntryPath, DirectoryEntryNameUTF8);
  IT.CurrentEntry =
      directory_entry(DirectoryEntryPath, FollowSymlinks,
                      file_type_from_attrs(FirstFind.dwFileAttributes),
                      status_from_find_data(&FirstFind));

  return std::error_code();
}

std::error_code detail::directory_iterator_destruct(detail::DirIterState &IT) {
  if (IT.IterationHandle != 0)
    // Closes the handle if it's valid.
    ScopedFindHandle close(HANDLE(IT.IterationHandle));
  IT.IterationHandle = 0;
  IT.CurrentEntry = directory_entry();
  return std::error_code();
}

std::error_code detail::directory_iterator_increment(detail::DirIterState &IT) {
  sandbox::violationIfEnabled();

  WIN32_FIND_DATAW FindData;
  if (!::FindNextFileW(HANDLE(IT.IterationHandle), &FindData)) {
    DWORD LastError = ::GetLastError();
    // Check for end.
    if (LastError == ERROR_NO_MORE_FILES)
      return detail::directory_iterator_destruct(IT);
    return mapWindowsError(LastError);
  }

  size_t FilenameLen = ::wcslen(FindData.cFileName);
  if ((FilenameLen == 1 && FindData.cFileName[0] == L'.') ||
      (FilenameLen == 2 && FindData.cFileName[0] == L'.' &&
       FindData.cFileName[1] == L'.'))
    return directory_iterator_increment(IT);

  SmallString<128> DirectoryEntryPathUTF8;
  if (std::error_code EC =
          UTF16ToUTF8(FindData.cFileName, ::wcslen(FindData.cFileName),
                      DirectoryEntryPathUTF8))
    return EC;

  IT.CurrentEntry.replace_filename(
      Twine(DirectoryEntryPathUTF8),
      file_type_from_attrs(FindData.dwFileAttributes),
      status_from_find_data(&FindData));
  return std::error_code();
}

ErrorOr<basic_file_status> directory_entry::status() const { return Status; }

static std::error_code nativeFileToFd(Expected<file_t> H, int &ResultFD,
                                      OpenFlags Flags) {
  assert((!(Flags & OF_CRLF) || (Flags & OF_Text)) &&
         "Flags set OF_CRLF without OF_Text");
  ResultFD = -1;
  if (!H)
    return errorToErrorCode(H.takeError());
  ResultFD = convertNativeFileToFD(*H, Flags);
  return std::error_code();
}

static DWORD nativeDisposition(CreationDisposition Disp, OpenFlags Flags) {
  // This is a compatibility hack.  Really we should respect the creation
  // disposition, but a lot of old code relied on the implicit assumption that
  // OF_Append implied it would open an existing file.  Since the disposition is
  // now explicit and defaults to CD_CreateAlways, this assumption would cause
  // any usage of OF_Append to append to a new file, even if the file already
  // existed.  A better solution might have two new creation dispositions:
  // CD_AppendAlways and CD_AppendNew.  This would also address the problem of
  // OF_Append being used on a read-only descriptor, which doesn't make sense.
  if (Flags & OF_Append)
    return OPEN_ALWAYS;

  switch (Disp) {
  case CD_CreateAlways:
    return CREATE_ALWAYS;
  case CD_CreateNew:
    return CREATE_NEW;
  case CD_OpenAlways:
    return OPEN_ALWAYS;
  case CD_OpenExisting:
    return OPEN_EXISTING;
  }
  llvm_unreachable("unreachable!");
}

static DWORD nativeAccess(FileAccess Access, OpenFlags Flags) {
  DWORD Result = 0;
  if (Access & FA_Read)
    Result |= GENERIC_READ;
  if (Access & FA_Write)
    Result |= GENERIC_WRITE;
  if (Flags & OF_Delete)
    Result |= DELETE;
  if (Flags & OF_UpdateAtime)
    Result |= FILE_WRITE_ATTRIBUTES;
  if (Flags & OF_UpdateAttributes)
    Result |= FILE_WRITE_ATTRIBUTES;
  return Result;
}

static std::error_code openNativeFileInternal(const Twine &Name,
                                              file_t &ResultFile, DWORD Disp,
                                              DWORD Access, DWORD Flags,
                                              bool Inherit = false,
                                              bool AllowDirectory = false) {
  SmallVector<wchar_t, 128> PathUTF16;
  if (std::error_code EC = widenPath(Name, PathUTF16))
    return EC;

  SECURITY_ATTRIBUTES SA;
  SA.nLength = sizeof(SA);
  SA.lpSecurityDescriptor = nullptr;
  SA.bInheritHandle = Inherit;

  HANDLE H =
      ::CreateFileW(PathUTF16.begin(), Access,
                    FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, &SA,
                    Disp, Flags, NULL);
  if (H == INVALID_HANDLE_VALUE) {
    DWORD LastError = ::GetLastError();
    std::error_code EC = mapWindowsError(LastError);
    // Provide a better error message when trying to open directories.
    // This only runs if we failed to open the file, so there is probably
    // no performances issues.
    if (LastError != ERROR_ACCESS_DENIED)
      return EC;
    if (!AllowDirectory && is_directory(Name))
      return make_error_code(errc::is_a_directory);
    return EC;
  }
  ResultFile = H;
  return std::error_code();
}

Expected<file_t> openNativeFile(const Twine &Name, CreationDisposition Disp,
                                FileAccess Access, OpenFlags Flags,
                                unsigned Mode) {
  sandbox::violationIfEnabled();

  // Verify that we don't have both "append" and "excl".
  assert((!(Disp == CD_CreateNew) || !(Flags & OF_Append)) &&
         "Cannot specify both 'CreateNew' and 'Append' file creation flags!");

  DWORD NativeDisp = nativeDisposition(Disp, Flags);
  DWORD NativeAccess = nativeAccess(Access, Flags);
  DWORD NativeFlags = FILE_ATTRIBUTE_NORMAL;
  if (Flags & OF_OpenDirectory)
    NativeFlags |= FILE_FLAG_BACKUP_SEMANTICS;

  bool Inherit = false;
  if (Flags & OF_ChildInherit)
    Inherit = true;

  file_t Result;
  std::error_code EC = openNativeFileInternal(
      Name, Result, NativeDisp, NativeAccess, NativeFlags, Inherit,
      /*AllowDirectory=*/Flags & OF_OpenDirectory);
  if (EC)
    return errorCodeToError(EC);

  if (Flags & OF_UpdateAtime) {
    FILETIME FileTime;
    SYSTEMTIME SystemTime;
    GetSystemTime(&SystemTime);
    if (SystemTimeToFileTime(&SystemTime, &FileTime) == 0 ||
        SetFileTime(Result.get(), NULL, &FileTime, NULL) == 0) {
      DWORD LastError = ::GetLastError();
      ::CloseHandle(Result.get());
      return errorCodeToError(mapWindowsError(LastError));
    }
  }

  return Result;
}

std::error_code openFile(const Twine &Name, int &ResultFD,
                         CreationDisposition Disp, FileAccess Access,
                         OpenFlags Flags, unsigned int Mode) {
  sandbox::violationIfEnabled();

  Expected<file_t> Result = openNativeFile(Name, Disp, Access, Flags);
  if (!Result)
    return errorToErrorCode(Result.takeError());

  return nativeFileToFd(std::move(Result), ResultFD, Flags);
}

std::error_code openOutputForWrite(const Twine &Name, int &ResultFD,
                                   OpenFlags Flags, bool &DeleteOnClose) {
  sandbox::violationIfEnabled();

  ResultFD = -1;
  DeleteOnClose = false;
  Expected<file_t> Result =
      openNativeFile(Name, CD_CreateAlways, FA_Write, Flags | OF_Delete);
  if (!Result)
    return errorToErrorCode(Result.takeError());
  HANDLE H = Result->get();
  if (::GetFileType(H) == FILE_TYPE_DISK) {
    FILE_DISPOSITION_INFO Disposition = {TRUE};
    if (!::SetFileInformationByHandle(H, FileDispositionInfo, &Disposition,
                                      sizeof(Disposition))) {
      // Remove what CREATE_ALWAYS made: delete through a second handle once
      // this one is closed.
      std::error_code EC = mapWindowsError(::GetLastError());
      ::CloseHandle(H);
      (void)remove(Name);
      return EC;
    }
    DeleteOnClose = true;
  }
  return nativeFileToFd(std::move(Result), ResultFD, Flags);
}

std::error_code keepOnClose(int FD) {
  FILE_DISPOSITION_INFO Disposition = {FALSE};
  if (!::SetFileInformationByHandle(
          handleOf(FD), FileDispositionInfo,
          &Disposition, sizeof(Disposition)))
    return mapWindowsError(::GetLastError());
  return std::error_code();
}

bool isConsole(int FD) {
  HANDLE H = handleOf(FD);
  if (::GetFileType(H) != FILE_TYPE_CHAR)
    return false;
  // A console's device is FILE_DEVICE_CONSOLE (0x50) since Windows 8; the
  // query fails on an earlier console's handle. GetConsoleMode would fail on
  // a console handle without read access, such as "CON" opened for writing.
  IO_STATUS_BLOCK IoStatus;
  FILE_FS_DEVICE_INFORMATION Device;
  return NtQueryVolumeInformationFile(H, &IoStatus, &Device, sizeof(Device),
                                      FileFsDeviceInformation) < 0 ||
         Device.DeviceType == 0x50;
}

// ntdll's directory enumeration (ntifs.h); FileIdFullDirectoryInformation (38)
// returns FILE_ID_FULL_DIR_INFORMATION records.
extern "C" NTSYSAPI NTSTATUS NTAPI NtQueryDirectoryFile(
    HANDLE FileHandle, HANDLE Event, PVOID ApcRoutine, PVOID ApcContext,
    PIO_STATUS_BLOCK IoStatusBlock, PVOID FileInformation, ULONG Length,
    ULONG FileInformationClass, BOOLEAN ReturnSingleEntry,
    PUNICODE_STRING FileName, BOOLEAN RestartScan);

std::error_code
readDirectoryEntries(const Twine &Path, SmallVectorImpl<char> &RealPath,
                     bool &CaseSensitive,
                     function_ref<void(ArrayRef<wchar_t> Name,
                                       const file_status *Status)>
                         Fn) {
  sandbox::violationIfEnabled();

  SmallVector<wchar_t, 128> Path16;
  if (std::error_code EC = widenPath(Path, Path16))
    return EC;
  HANDLE H = ::CreateFileW(
      Path16.data(), FILE_LIST_DIRECTORY | FILE_READ_ATTRIBUTES,
      FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
      OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
  if (H == INVALID_HANDLE_VALUE)
    return mapWindowsError(::GetLastError());

  // The entries' volume is the directory's, unless an entry is a reparse point.
  BY_HANDLE_FILE_INFORMATION DirInfo;
  bool KnowVolume = ::GetFileInformationByHandle(H, &DirInfo);
  if (realPathFromHandle(H, RealPath))
    RealPath.clear();
  // FileCaseSensitiveInformation (71): FILE_CS_FLAG_CASE_SENSITIVE_DIR (1).
  // Windows before 10 1803 has no case-sensitive directories, nor the class.
  ULONG CaseFlags = 0;
  IO_STATUS_BLOCK CaseStatus;
  CaseSensitive = NtQueryInformationFile(H, &CaseStatus, &CaseFlags,
                                         sizeof(CaseFlags), 71) >= 0 &&
                  (CaseFlags & 1);

  struct FileIdFullDirInformation {
    ULONG NextEntryOffset;
    ULONG FileIndex;
    LARGE_INTEGER CreationTime;
    LARGE_INTEGER LastAccessTime;
    LARGE_INTEGER LastWriteTime;
    LARGE_INTEGER ChangeTime;
    LARGE_INTEGER EndOfFile;
    LARGE_INTEGER AllocationSize;
    ULONG FileAttributes;
    ULONG FileNameLength;
    ULONG EaSize;
    LARGE_INTEGER FileId;
    WCHAR FileName[1];
  };
  constexpr NTSTATUS NoMoreFiles = NTSTATUS(0x80000006);
  alignas(8) char Buffer[32768];
  std::error_code EC;
  for (BOOLEAN Restart = TRUE;; Restart = FALSE) {
    IO_STATUS_BLOCK IoStatus;
    NTSTATUS Status = NtQueryDirectoryFile(H, nullptr, nullptr, nullptr,
                                           &IoStatus, Buffer, sizeof(Buffer),
                                           38, FALSE, nullptr, Restart);
    if (Status == NoMoreFiles)
      break;
    if (Status < 0) {
      EC = mapWindowsError(::RtlNtStatusToDosError(Status));
      break;
    }
    for (char *Entry = Buffer;;) {
      auto *Info = reinterpret_cast<FileIdFullDirInformation *>(Entry);
      ArrayRef<wchar_t> Name(Info->FileName,
                             Info->FileNameLength / sizeof(wchar_t));
      if (!(Name.size() == 1 && Name[0] == L'.') &&
          !(Name.size() == 2 && Name[0] == L'.' && Name[1] == L'.')) {
        // What status() of the entry reports, when the listing can tell: not
        // for a reparse point (status() follows it) or a file without an
        // index (status() then hashes its path).
        uint64_t Index = uint64_t(Info->FileId.QuadPart);
        if (KnowVolume && Index &&
            !(Info->FileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) {
          uint64_t Access = uint64_t(Info->LastAccessTime.QuadPart);
          uint64_t Write = uint64_t(Info->LastWriteTime.QuadPart);
          uint64_t Size = uint64_t(Info->EndOfFile.QuadPart);
          file_status S(file_type_from_attrs(Info->FileAttributes),
                        perms_from_attrs(Info->FileAttributes),
                        uint32_t(Access >> 32), uint32_t(Access),
                        uint32_t(Write >> 32), uint32_t(Write),
                        DirInfo.dwVolumeSerialNumber, uint32_t(Size >> 32),
                        uint32_t(Size), Index);
          Fn(Name, &S);
        } else {
          Fn(Name, nullptr);
        }
      }
      if (!Info->NextEntryOffset)
        break;
      Entry += Info->NextEntryOffset;
    }
  }
  ::CloseHandle(H);
  return EC;
}

static std::error_code directoryRealPath(const Twine &Name,
                                         SmallVectorImpl<char> &RealPath) {
  file_t File;
  std::error_code EC = openNativeFileInternal(
      Name, File, OPEN_EXISTING, GENERIC_READ, FILE_FLAG_BACKUP_SEMANTICS);
  if (EC)
    return EC;

  EC = realPathFromHandle(File.get(), RealPath);
  ::CloseHandle(File.get());
  return EC;
}

std::error_code openFileForRead(const Twine &Name, int &ResultFD,
                                OpenFlags Flags,
                                SmallVectorImpl<char> *RealPath) {
  sandbox::violationIfEnabled();

  Expected<file_t> NativeFile = openNativeFileForRead(Name, Flags, RealPath);
  return nativeFileToFd(std::move(NativeFile), ResultFD, OF_None);
}

/// status() of the open file \p H, and with \p RealPath its real path as
/// realPathFromHandle() finds it, in fewer system calls: FileAllInformation
/// holds what GetFileInformationByHandle reports and the opened name, which
/// stands for the normalized name where the volume spells them alike
/// (isNormalizedName).
static std::error_code openFileStatus(HANDLE H, file_status &Result,
                                      SmallVectorImpl<char> *RealPath) {
  IO_STATUS_BLOCK IoStatus;
  // FileStatBasicInformation and the opened name (FileNameInformation, 9):
  // two queries instead of GetFileType and the three below.
  if (statusFromHandle(H, Result)) {
    if (!RealPath)
      return std::error_code();
    alignas(8) char Name[2 * MAX_PATH + 8];
    SmallVector<wchar_t, MAX_PATH> Buffer;
    if (NtQueryInformationFile(H, &IoStatus, Name, sizeof(Name), 9) >= 0 &&
        realPathFromName(
            ULONG(Result.getUniqueID().getDevice()),
            ArrayRef(reinterpret_cast<const wchar_t *>(Name + 4),
                     *reinterpret_cast<ULONG *>(Name) / sizeof(wchar_t)),
            /*Normalized=*/false, Buffer)) {
      RealPath->clear();
      realPathToUTF8(Buffer, *RealPath);
    } else {
      realPathFromHandle(H, *RealPath);
    }
    return std::error_code();
  }
  // FILE_ALL_INFORMATION, with room for a name of MAX_PATH characters.
  struct {
    LARGE_INTEGER CreationTime;
    LARGE_INTEGER LastAccessTime;
    LARGE_INTEGER LastWriteTime;
    LARGE_INTEGER ChangeTime;
    ULONG FileAttributes;
    LARGE_INTEGER AllocationSize;
    LARGE_INTEGER EndOfFile;
    ULONG NumberOfLinks;
    BOOLEAN DeletePending;
    BOOLEAN Directory;
    LARGE_INTEGER IndexNumber;
    ULONG EaSize;
    ACCESS_MASK AccessFlags;
    LARGE_INTEGER CurrentByteOffset;
    ULONG Mode;
    ULONG AlignmentRequirement;
    ULONG FileNameLength;
    WCHAR FileName[MAX_PATH];
  } All;
  static_assert(offsetof(decltype(All), FileNameLength) == 96,
                "FILE_ALL_INFORMATION layout");
  VolumeInformation Volume;
  // A pipe, a device, a name too long for All, or a file system without file
  // indexes (status() then hashes the file's path) takes the usual calls.
  if (::GetFileType(H) != FILE_TYPE_DISK ||
      NtQueryVolumeInformationFile(H, &IoStatus, &Volume, sizeof(Volume),
                                   FS_INFORMATION_CLASS(1)) < 0 ||
      NtQueryInformationFile(H, &IoStatus, &All, sizeof(All), 18) < 0 ||
      !All.IndexNumber.QuadPart) {
    if (RealPath)
      realPathFromHandle(H, *RealPath);
    return getStatus(H, Result);
  }

  uint64_t Access = uint64_t(All.LastAccessTime.QuadPart);
  uint64_t Write = uint64_t(All.LastWriteTime.QuadPart);
  uint64_t Size = uint64_t(All.EndOfFile.QuadPart);
  Result = file_status(file_type_from_attrs(All.FileAttributes),
                       perms_from_attrs(All.FileAttributes),
                       uint32_t(Access >> 32), uint32_t(Access),
                       uint32_t(Write >> 32), uint32_t(Write), Volume.Serial,
                       uint32_t(Size >> 32), uint32_t(Size),
                       uint64_t(All.IndexNumber.QuadPart));
  if (RealPath) {
    SmallVector<wchar_t, MAX_PATH> Buffer;
    if (realPathFromName(Volume.Serial,
                         ArrayRef(All.FileName,
                                  All.FileNameLength / sizeof(wchar_t)),
                         /*Normalized=*/false, Buffer)) {
      RealPath->clear();
      realPathToUTF8(Buffer, *RealPath);
    } else {
      realPathFromHandle(H, *RealPath);
    }
  }
  return std::error_code();
}

Expected<file_t> openNativeFileForRead(const Twine &Name, OpenFlags Flags,
                                       SmallVectorImpl<char> *RealPath,
                                       file_status *Status) {
  sandbox::violationIfEnabled();

  Expected<file_t> Result =
      openNativeFile(Name, CD_OpenExisting, FA_Read, Flags);
  if (!Result)
    return Result;

  if (Status) {
    if (std::error_code EC = openFileStatus(Result->get(), *Status, RealPath)) {
      ::CloseHandle(Result->get());
      return errorCodeToError(EC);
    }
  } else if (RealPath) {
    // Fetch the real name of the file, if the user asked
    realPathFromHandle(Result->get(), *RealPath);
  }

  return Result;
}

// Zap's file descriptors, in the C runtime's place: a descriptor is its
// handle's value (a multiple of 4, so never 0, 1 or 2), 0, 1 and 2 are the
// standard handles. Text mode descriptors write '\n' as "\r\n", as the C
// runtime's do; 0, 1 and 2 start in it, as its standard descriptors. The
// other text descriptors are an unordered array on the heap, constant-
// initialized (no initializer or destructor runs).
static std::atomic<unsigned> StandardText{7};
static SRWLOCK TextLock = SRWLOCK_INIT;
static int *TextFDs = nullptr;
static unsigned TextFDCount = 0;
static unsigned TextFDCapacity = 0;

static int *findTextFD(int FD) {
  for (unsigned I = 0; I < TextFDCount; ++I)
    if (TextFDs[I] == FD)
      return &TextFDs[I];
  return nullptr;
}

static bool isTextFD(int FD) {
  if (FD >= 0 && FD <= 2)
    return StandardText.load(std::memory_order_relaxed) >> FD & 1;
  ::AcquireSRWLockShared(&TextLock);
  bool Text = findTextFD(FD) != nullptr;
  ::ReleaseSRWLockShared(&TextLock);
  return Text;
}

void setFDTextMode(int FD, bool Text) {
  if (FD >= 0 && FD <= 2) {
    if (Text)
      StandardText.fetch_or(1u << FD, std::memory_order_relaxed);
    else
      StandardText.fetch_and(~(1u << FD), std::memory_order_relaxed);
    return;
  }
  ::AcquireSRWLockExclusive(&TextLock);
  int *Found = findTextFD(FD);
  if (Text && !Found) {
    if (TextFDCount == TextFDCapacity) {
      TextFDCapacity = TextFDCapacity ? 2 * TextFDCapacity : 4;
      TextFDs = static_cast<int *>(
          safe_realloc(TextFDs, TextFDCapacity * sizeof(int)));
    }
    TextFDs[TextFDCount++] = FD;
  } else if (!Text && Found) {
    *Found = TextFDs[--TextFDCount];
  }
  ::ReleaseSRWLockExclusive(&TextLock);
}

/// A Windows error as the errno the C runtime made of it (its map, so the
/// descriptor calls fail with the messages they did).
static std::error_code descriptorError(DWORD Error) {
  int Errno;
  switch (Error) {
  case ERROR_FILE_NOT_FOUND:
  case ERROR_PATH_NOT_FOUND:
  case ERROR_INVALID_DRIVE:
  case ERROR_NO_MORE_FILES:
  case ERROR_BAD_NETPATH:
  case ERROR_BAD_NET_NAME:
  case ERROR_BAD_PATHNAME:
  case ERROR_FILENAME_EXCED_RANGE:
    Errno = ENOENT;
    break;
  case ERROR_TOO_MANY_OPEN_FILES:
    Errno = EMFILE;
    break;
  case ERROR_ACCESS_DENIED:
  case ERROR_CURRENT_DIRECTORY:
  case ERROR_NETWORK_ACCESS_DENIED:
  case ERROR_CANNOT_MAKE:
  case ERROR_FAIL_I24:
  case ERROR_DRIVE_LOCKED:
  case ERROR_SEEK_ON_DEVICE:
  case ERROR_NOT_LOCKED:
  case ERROR_LOCK_FAILED:
    Errno = EACCES;
    break;
  case ERROR_INVALID_HANDLE:
  case ERROR_INVALID_TARGET_HANDLE:
  case ERROR_DIRECT_ACCESS_HANDLE:
    Errno = EBADF;
    break;
  case ERROR_ARENA_TRASHED:
  case ERROR_NOT_ENOUGH_MEMORY:
  case ERROR_INVALID_BLOCK:
  case ERROR_NOT_ENOUGH_QUOTA:
    Errno = ENOMEM;
    break;
  case ERROR_BAD_ENVIRONMENT:
    Errno = E2BIG;
    break;
  case ERROR_BAD_FORMAT:
    Errno = ENOEXEC;
    break;
  case ERROR_NOT_SAME_DEVICE:
    Errno = EXDEV;
    break;
  case ERROR_FILE_EXISTS:
  case ERROR_ALREADY_EXISTS:
    Errno = EEXIST;
    break;
  case ERROR_NO_PROC_SLOTS:
  case ERROR_MAX_THRDS_REACHED:
  case ERROR_NESTING_NOT_ALLOWED:
    Errno = EAGAIN;
    break;
  case ERROR_BROKEN_PIPE:
    Errno = EPIPE;
    break;
  case ERROR_DISK_FULL:
    Errno = ENOSPC;
    break;
  case ERROR_WAIT_NO_CHILDREN:
  case ERROR_CHILD_NOT_COMPLETE:
    Errno = ECHILD;
    break;
  case ERROR_DIR_NOT_EMPTY:
    Errno = ENOTEMPTY;
    break;
  case ERROR_NO_UNICODE_TRANSLATION:
    Errno = EILSEQ;
    break;
  default:
    if (Error >= ERROR_WRITE_PROTECT && Error <= ERROR_SHARING_BUFFER_EXCEEDED)
      Errno = EACCES;
    else if (Error >= ERROR_INVALID_STARTING_CODESEG &&
             Error <= ERROR_INFLOOP_IN_RELOC_CHAIN)
      Errno = ENOEXEC;
    else
      Errno = EINVAL;
    break;
  }
  return std::error_code(Errno, std::generic_category());
}

static HANDLE handleOf(int FD) {
  switch (FD) {
  case 0:
    return ::GetStdHandle(STD_INPUT_HANDLE);
  case 1:
    return ::GetStdHandle(STD_OUTPUT_HANDLE);
  case 2:
    return ::GetStdHandle(STD_ERROR_HANDLE);
  default:
    return FD < 0 ? INVALID_HANDLE_VALUE
                  : reinterpret_cast<HANDLE>(intptr_t(FD));
  }
}

file_t convertFDToNativeFile(int FD) { return handleOf(FD); }

int convertNativeFileToFD(file_t Handle, OpenFlags Flags) {
  int FD = int(reinterpret_cast<intptr_t>(Handle.get()));
  if (Flags & OF_CRLF)
    setFDTextMode(FD, true);
  return FD;
}

/// Writes Size bytes of Data with '\n' as "\r\n": to a console as its
/// characters (each byte one, as the C locale maps them), to anything else
/// in chunks. Returns how many bytes of Data it took, or -1.
static ssize_t writeText(HANDLE Handle, const char *Data, size_t Size,
                         std::error_code &EC) {
  DWORD Mode;
  bool Console = ::GetConsoleMode(Handle, &Mode);
  size_t Taken = 0;
  while (Taken < Size) {
    // At most 4 KiB of text, each byte taking at most two.
    wchar_t Wide[4096];
    char Narrow[8192];
    size_t Out = 0, In = Taken;
    for (; In < Size && Out < 4095; ++In) {
      unsigned char C = Data[In];
      if (C == '\n') {
        if (Console)
          Wide[Out] = L'\r';
        else
          Narrow[Out] = '\r';
        ++Out;
      }
      if (Console)
        Wide[Out] = wchar_t(C);
      else
        Narrow[Out] = char(C);
      ++Out;
    }
    DWORD Written;
    bool Done = Console ? ::WriteConsoleW(Handle, Wide, DWORD(Out), &Written,
                                          nullptr)
                        : ::WriteFile(Handle, Narrow, DWORD(Out), &Written,
                                      nullptr);
    if (!Done) {
      if (Taken)
        return ssize_t(Taken);
      EC = descriptorError(::GetLastError());
      return -1;
    }
    if (Written < Out) {
      // The bytes of Data behind the text written.
      for (size_t I = Taken, Count = 0; Count < Written; ++I, ++Taken)
        Count += Data[I] == '\n' ? 2 : 1;
      return ssize_t(Taken);
    }
    Taken = In;
  }
  return ssize_t(Taken);
}

ssize_t writeFD(int FD, const char *Data, size_t Size, std::error_code &EC) {
  HANDLE Handle = handleOf(FD);
  if (isTextFD(FD))
    return writeText(Handle, Data, Size, EC);
  DWORD Written;
  if (!::WriteFile(Handle, Data, DWORD(std::min<size_t>(Size, INT32_MAX)),
                   &Written, nullptr)) {
    EC = descriptorError(::GetLastError());
    return -1;
  }
  return ssize_t(Written);
}

ssize_t readFD(int FD, char *Data, size_t Size, std::error_code &EC) {
  DWORD Read;
  if (!::ReadFile(handleOf(FD), Data,
                  DWORD(std::min<size_t>(Size, INT32_MAX)), &Read, nullptr)) {
    DWORD Error = ::GetLastError();
    // A pipe whose writer has gone is at its end.
    if (Error == ERROR_BROKEN_PIPE)
      return 0;
    EC = descriptorError(Error);
    return -1;
  }
  return ssize_t(Read);
}

int64_t seekFD(int FD, int64_t Offset, int Whence, std::error_code &EC) {
  LARGE_INTEGER Distance, Position;
  Distance.QuadPart = Offset;
  if (!::SetFilePointerEx(handleOf(FD), Distance, &Position,
                          DWORD(Whence))) {
    EC = descriptorError(::GetLastError());
    return -1;
  }
  return Position.QuadPart;
}

int duplicateFD(int FD, OpenFlags Flags, std::error_code &EC) {
  HANDLE Process = ::GetCurrentProcess(), Copy;
  if (!::DuplicateHandle(Process, handleOf(FD), Process, &Copy, 0,
                         FALSE, DUPLICATE_SAME_ACCESS)) {
    EC = descriptorError(::GetLastError());
    return -1;
  }
  return convertNativeFileToFD(Copy, Flags);
}

std::error_code closeFD(int FD) {
  if (FD > 2)
    setFDTextMode(FD, false);
  if (!::CloseHandle(handleOf(FD)))
    return descriptorError(::GetLastError());
  return std::error_code();
}

file_t getStdinHandle() { return ::GetStdHandle(STD_INPUT_HANDLE); }

static Expected<size_t> readNativeFileImpl(file_t FileHandle,
                                           MutableArrayRef<char> Buf,
                                           OVERLAPPED *Overlap) {
  // ReadFile can only read 2GB at a time. The caller should check the number of
  // bytes and read in a loop until termination.
  DWORD BytesToRead =
      std::min(size_t(std::numeric_limits<DWORD>::max()), Buf.size());
  DWORD BytesRead = 0;
  if (::ReadFile(FileHandle.get(), Buf.data(), BytesToRead, &BytesRead,
                 Overlap))
    return BytesRead;
  DWORD Err = ::GetLastError();
  // EOF is not an error.
  if (Err == ERROR_BROKEN_PIPE || Err == ERROR_HANDLE_EOF)
    return BytesRead;
  return errorCodeToError(mapWindowsError(Err));
}

Expected<size_t> readNativeFile(file_t FileHandle, MutableArrayRef<char> Buf) {
  sandbox::violationIfEnabled();

  return readNativeFileImpl(FileHandle, Buf, /*Overlap=*/nullptr);
}

Expected<size_t> readNativeFileSlice(file_t FileHandle,
                                     MutableArrayRef<char> Buf,
                                     uint64_t Offset) {
  sandbox::violationIfEnabled();

  OVERLAPPED Overlapped = {};
  Overlapped.Offset = uint32_t(Offset);
  Overlapped.OffsetHigh = uint32_t(Offset >> 32);
  return readNativeFileImpl(FileHandle, Buf, &Overlapped);
}

std::error_code lockFile(int FD, LockKind Kind) {
  DWORD Flags = Kind == LockKind::Exclusive ? LOCKFILE_EXCLUSIVE_LOCK : 0;
  OVERLAPPED OV = {};
  file_t File = handleOf(FD);
  if (::LockFileEx(File.get(), Flags, 0, MAXDWORD, MAXDWORD, &OV))
    return std::error_code();
  DWORD Error = ::GetLastError();
  return mapWindowsError(Error);
}

std::error_code unlockFile(int FD) {
  OVERLAPPED OV = {};
  file_t File = handleOf(FD);
  if (::UnlockFileEx(File.get(), 0, MAXDWORD, MAXDWORD, &OV))
    return std::error_code();
  return mapWindowsError(::GetLastError());
}

std::error_code closeFile(file_t &F) {
  file_t TmpF = F;
  F = file_t::Invalid;
  if (!::CloseHandle(TmpF.get()))
    return mapWindowsError(::GetLastError());
  return std::error_code();
}

static void expandTildeExpr(SmallVectorImpl<char> &Path) {
  // Path does not begin with a tilde expression.
  if (Path.empty() || Path[0] != '~')
    return;

  StringRef PathStr(Path.begin(), Path.size());
  PathStr = PathStr.drop_front();
  StringRef Expr =
      PathStr.take_until([](char c) { return path::is_separator(c); });

  if (!Expr.empty()) {
    // This is probably a ~username/ expression.  Don't support this on Windows.
    return;
  }

  SmallString<128> HomeDir;
  if (!path::home_directory(HomeDir)) {
    // For some reason we couldn't get the home directory.  Just exit.
    return;
  }

  // Overwrite the first character and insert the rest.
  Path[0] = HomeDir[0];
  Path.insert(Path.begin() + 1, HomeDir.begin() + 1, HomeDir.end());
}

void expand_tilde(const Twine &path, SmallVectorImpl<char> &dest) {
  dest.clear();
  if (path.isTriviallyEmpty())
    return;

  path.toVector(dest);
  expandTildeExpr(dest);

  return;
}

std::error_code real_path(const Twine &path, SmallVectorImpl<char> &dest,
                          bool expand_tilde) {
  sandbox::violationIfEnabled();

  dest.clear();
  if (path.isTriviallyEmpty())
    return std::error_code();

  if (expand_tilde) {
    SmallString<128> Storage;
    path.toVector(Storage);
    expandTildeExpr(Storage);
    return real_path(Storage, dest, false);
  }

  if (is_directory(path))
    return directoryRealPath(path, dest);

  int fd;
  if (std::error_code EC =
          llvm::sys::fs::openFileForRead(path, fd, OF_None, &dest))
    return EC;
  closeFD(fd);
  return std::error_code();
}

} // end namespace fs

namespace path {
static bool getTempDirEnvVar(const char *Var, SmallVectorImpl<char> &Res) {
  std::optional<std::string> Value = Process::GetEnv(Var);
  if (!Value || Value->empty())
    return false;
  Res.assign(Value->begin(), Value->end());
  return true;
}

static bool getTempDirEnvVar(SmallVectorImpl<char> &Res) {
  const char *EnvironmentVariables[] = {"TMP", "TEMP", "USERPROFILE"};
  for (auto *Env : EnvironmentVariables) {
    if (getTempDirEnvVar(Env, Res))
      return true;
  }
  return false;
}

// The known folders from the environment Windows sets up for every process
// (SHGetKnownFolderPath would load shell32 and its dependencies).
static bool getFolderEnvVar(const char *Var, SmallVectorImpl<char> &Result) {
  Result.clear();
  if (!getTempDirEnvVar(Var, Result))
    return false;
  llvm::sys::path::make_preferred(Result);
  return true;
}

bool home_directory(SmallVectorImpl<char> &result) {
  return getFolderEnvVar("USERPROFILE", result);
}

void system_temp_directory(bool ErasedOnReboot, SmallVectorImpl<char> &Result) {
  (void)ErasedOnReboot;
  Result.clear();

  // Check whether the temporary directory is specified by an environment var.
  // This matches GetTempPath logic to some degree. GetTempPath is not used
  // directly as it cannot handle evn var longer than 130 chars on Windows 7
  // (fixed on Windows 8).
  if (getTempDirEnvVar(Result)) {
    assert(!Result.empty() && "Unexpected empty path");
    native(Result); // Some Unix-like shells use Unix path separator in $TMP.
    fs::make_absolute(Result); // Make it absolute if not already.
    return;
  }

  // Fall back to a system default.
  const char *DefaultResult = "C:\\Temp";
  Result.append(DefaultResult, DefaultResult + strlen(DefaultResult));
  llvm::sys::path::make_preferred(Result);
}

Expected<bool> same_filename(StringRef path1, StringRef path2) {
  SmallVector<wchar_t, 128> Name1, Name2;
  if (std::error_code EC = windows::UTF8ToUTF16(filename(path1), Name1))
    return errorCodeToError(EC);
  if (std::error_code EC = windows::UTF8ToUTF16(filename(path2), Name2))
    return errorCodeToError(EC);
  return ::CompareStringOrdinal(Name1.data(), Name1.size(), Name2.data(),
                                Name2.size(), TRUE) == CSTR_EQUAL;
}
} // end namespace path

namespace windows {
std::error_code CodePageToUTF16(unsigned codepage, llvm::StringRef original,
                                llvm::SmallVectorImpl<wchar_t> &utf16) {
  if (!original.empty()) {
    int len =
        ::MultiByteToWideChar(codepage, MB_ERR_INVALID_CHARS, original.begin(),
                              original.size(), utf16.begin(), 0);

    if (len == 0) {
      return mapWindowsError(::GetLastError());
    }

    utf16.reserve(len + 1);
    utf16.resize_for_overwrite(len);

    len =
        ::MultiByteToWideChar(codepage, MB_ERR_INVALID_CHARS, original.begin(),
                              original.size(), utf16.begin(), utf16.size());

    if (len == 0) {
      return mapWindowsError(::GetLastError());
    }
  }

  // Make utf16 null terminated.
  utf16.push_back(0);
  utf16.pop_back();

  return std::error_code();
}

std::error_code UTF8ToUTF16(llvm::StringRef utf8,
                            llvm::SmallVectorImpl<wchar_t> &utf16) {
  return CodePageToUTF16(CP_UTF8, utf8, utf16);
}

static std::error_code UTF16ToCodePage(unsigned codepage, const wchar_t *utf16,
                                       size_t utf16_len,
                                       llvm::SmallVectorImpl<char> &converted) {
  if (utf16_len) {
    // Get length.
    int len = ::WideCharToMultiByte(codepage, 0, utf16, utf16_len,
                                    converted.begin(), 0, NULL, NULL);

    if (len == 0) {
      return mapWindowsError(::GetLastError());
    }

    converted.reserve(len + 1);
    converted.resize_for_overwrite(len);

    // Now do the actual conversion.
    len = ::WideCharToMultiByte(codepage, 0, utf16, utf16_len, converted.data(),
                                converted.size(), NULL, NULL);

    if (len == 0) {
      return mapWindowsError(::GetLastError());
    }
  }

  // Make the new string null terminated.
  converted.push_back(0);
  converted.pop_back();

  return std::error_code();
}

std::error_code UTF16ToUTF8(const wchar_t *utf16, size_t utf16_len,
                            llvm::SmallVectorImpl<char> &utf8) {
  return UTF16ToCodePage(CP_UTF8, utf16, utf16_len, utf8);
}

std::error_code UTF16ToCurCP(const wchar_t *utf16, size_t utf16_len,
                             llvm::SmallVectorImpl<char> &curcp) {
  return UTF16ToCodePage(CP_ACP, utf16, utf16_len, curcp);
}

} // end namespace windows
} // end namespace sys
} // end namespace llvm
