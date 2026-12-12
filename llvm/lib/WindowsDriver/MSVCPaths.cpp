//===-- MSVCPaths.cpp - MSVC path-parsing helpers -------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "llvm/WindowsDriver/MSVCPaths.h"
#include "llvm/ADT/SmallString.h"
#include "llvm/ADT/SmallVector.h"
#include "llvm/ADT/StringExtras.h"
#include "llvm/ADT/StringRef.h"
#include "llvm/ADT/Twine.h"
#include "llvm/Support/ConvertUTF.h"
#include "llvm/Support/FileSystem.h"
#include "llvm/Support/MemoryBuffer.h"
#include "llvm/Support/Path.h"
#include "llvm/Support/Process.h"
#include "llvm/Support/Program.h"
#include "llvm/Support/VersionTuple.h"
#include "llvm/Support/VirtualFileSystem.h"
#include "llvm/TargetParser/Host.h"
#include "llvm/TargetParser/Triple.h"
#include <optional>
#include <string>

#ifdef _WIN32
// The registry through ntdll (advapi32 would load four more DLLs).
#include "llvm/Support/Windows/WindowsSupport.h"
#endif

static std::string
getHighestNumericTupleInDirectory(llvm::vfs::FileSystem &VFS,
                                  llvm::StringRef Directory) {
  std::string Highest;
  llvm::VersionTuple HighestTuple;

  std::error_code EC;
  for (llvm::vfs::directory_iterator DirIt = VFS.dir_begin(Directory, EC),
                                     DirEnd;
       !EC && DirIt != DirEnd; DirIt.increment(EC)) {
    auto Status = VFS.status(DirIt->path());
    if (!Status || !Status->isDirectory())
      continue;
    llvm::StringRef CandidateName = llvm::sys::path::filename(DirIt->path());
    llvm::VersionTuple Tuple;
    if (Tuple.tryParse(CandidateName)) // tryParse() returns true on error.
      continue;
    if (Tuple > HighestTuple) {
      HighestTuple = Tuple;
      Highest = CandidateName.str();
    }
  }

  return Highest;
}

static bool getWindows10SDKVersionFromPath(llvm::vfs::FileSystem &VFS,
                                           const std::string &SDKPath,
                                           std::string &SDKVersion) {
  llvm::SmallString<128> IncludePath(SDKPath);
  llvm::sys::path::append(IncludePath, "Include");
  SDKVersion = getHighestNumericTupleInDirectory(VFS, IncludePath);
  return !SDKVersion.empty();
}

static bool getWindowsSDKDirViaCommandLine(
    llvm::vfs::FileSystem &VFS, std::optional<llvm::StringRef> WinSdkDir,
    std::optional<llvm::StringRef> WinSdkVersion,
    std::optional<llvm::StringRef> WinSysRoot, std::string &Path, int &Major,
    std::string &Version) {
  if (WinSdkDir || WinSysRoot) {
    // Don't validate the input; trust the value supplied by the user.
    // The motivation is to prevent unnecessary file and registry access.
    llvm::VersionTuple SDKVersion;
    if (WinSdkVersion)
      SDKVersion.tryParse(*WinSdkVersion);

    if (WinSysRoot) {
      llvm::SmallString<128> SDKPath(*WinSysRoot);
      llvm::sys::path::append(SDKPath, "Windows Kits");
      if (!SDKVersion.empty())
        llvm::sys::path::append(SDKPath, llvm::Twine(SDKVersion.getMajor()));
      else
        llvm::sys::path::append(
            SDKPath, getHighestNumericTupleInDirectory(VFS, SDKPath));
      Path = std::string(SDKPath);
    } else {
      Path = WinSdkDir->str();
    }

    if (!SDKVersion.empty()) {
      Major = SDKVersion.getMajor();
      Version = SDKVersion.getAsString();
    } else if (getWindows10SDKVersionFromPath(VFS, Path, Version)) {
      Major = 10;
    }
    return true;
  }
  return false;
}

#ifdef _WIN32
/// Opens HKLM\KeyPath (KeyPath starts with "SOFTWARE\") in the 32-bit view,
/// the one KEY_WOW64_32KEY selects in a 64-bit process.
static HANDLE openSoftwareKey(llvm::StringRef KeyPath) {
  KeyPath.consume_front("SOFTWARE\\");
  return llvm::sys::windows::openRegistryKey(
      nullptr,
      (llvm::Twine("\\Registry\\Machine\\SOFTWARE\\WOW6432Node\\") + KeyPath)
          .str());
}

/// The REG_SZ value ValueName of Key, without its terminating null.
static bool readFullStringValue(HANDLE Key, const char *ValueName,
                                std::string &Value) {
  DWORD Type = 0;
  llvm::SmallVector<char, 512> Data;
  if (!llvm::sys::windows::queryRegistryValue(Key, ValueName, Type, Data) ||
      Type != REG_SZ || Data.empty())
    return false;
  llvm::SmallVector<wchar_t, 256> Wide(Data.size() / sizeof(wchar_t));
  memcpy(Wide.data(), Data.data(), Wide.size() * sizeof(wchar_t));
  if (!Wide.empty() && Wide.back() == L'\0')
    Wide.pop_back();
  llvm::SmallString<256> Narrow;
  if (llvm::sys::windows::UTF16ToUTF8(Wide.data(), Wide.size(), Narrow))
    return false;
  Value = std::string(Narrow);
  return true;
}

/// The string member Key of the JSON object in Text, unescaped: the first
/// "Key": "..." pair. The members read from state.json are unique top-level
/// ones (paths and versions: no control-character escapes).
static bool findJSONString(llvm::StringRef Text, llvm::StringRef Key,
                           std::string &Value) {
  std::string Quoted = ("\"" + Key + "\"").str();
  for (size_t At = Text.find(Quoted); At != llvm::StringRef::npos;
       At = Text.find(Quoted, At + 1)) {
    llvm::StringRef Rest = Text.substr(At + Quoted.size()).ltrim();
    if (!Rest.consume_front(":"))
      continue;
    Rest = Rest.ltrim();
    if (!Rest.consume_front("\""))
      continue;
    Value.clear();
    for (size_t I = 0; I < Rest.size(); ++I) {
      char C = Rest[I];
      if (C == '"')
        return true;
      if (C != '\\') {
        Value += C;
        continue;
      }
      if (++I == Rest.size())
        return false;
      if (Rest[I] == '"' || Rest[I] == '\\' || Rest[I] == '/') {
        Value += Rest[I];
        continue;
      }
      unsigned Code;
      if (Rest[I] != 'u' || Rest.substr(I + 1, 4).getAsInteger(16, Code) ||
          (Code >= 0xD800 && Code < 0xE000))
        return false;
      char Buffer[4], *End = Buffer;
      llvm::ConvertCodePointToUTF8(Code, End);
      Value.append(Buffer, End);
      I += 4;
    }
    return false;
  }
  return false;
}

/// ISetupHelper::ParseVersion: up to four dotted numbers below 65536, packed
/// 16 bits each from the top.
static bool parseSetupVersion(llvm::StringRef Text, uint64_t &Version) {
  Version = 0;
  for (unsigned Part = 0; Part < 4; ++Part) {
    llvm::StringRef Number;
    std::tie(Number, Text) = Text.split('.');
    unsigned Value;
    if (Number.getAsInteger(10, Value) || Value > 0xFFFF)
      return false;
    Version |= uint64_t(Value) << (48 - 16 * Part);
    if (Text.empty())
      return true;
  }
  return false;
}
#endif

/// Read registry string.
/// This also supports a means to look for high-versioned keys by use
/// of a $VERSION placeholder in the key path.
/// $VERSION in the key path is a placeholder for the version number,
/// causing the highest value path to be searched for and used.
/// I.e. "SOFTWARE\\Microsoft\\VisualStudio\\$VERSION".
/// There can be additional characters in the component.  Only the numeric
/// characters are compared.  This function only searches HKLM.
static bool getSystemRegistryString(const char *keyPath, const char *valueName,
                                    std::string &value, std::string *phValue) {
#ifndef _WIN32
  return false;
#else
  using llvm::ScopedRegHandle;
  llvm::StringRef Path(keyPath);
  size_t Placeholder = Path.find("$VERSION");
  if (Placeholder == llvm::StringRef::npos) {
    ScopedRegHandle Key(openSoftwareKey(Path));
    if (!Key)
      return false;
    bool Found = readFullStringValue(Key, valueName, value);
    if (phValue)
      phValue->clear();
    return Found;
  }

  // The highest-version search: the subkeys of the key before the component
  // with $VERSION, each with the rest of the path after that component.
  size_t ComponentStart = Path.rfind('\\', Placeholder);
  size_t RestStart = Path.find('\\', Placeholder);
  llvm::StringRef Parent = ComponentStart == llvm::StringRef::npos
                               ? ""
                               : Path.take_front(ComponentStart);
  llvm::StringRef Rest =
      RestStart == llvm::StringRef::npos ? "" : Path.substr(RestStart);
  ScopedRegHandle TopKey(openSoftwareKey(Parent));
  if (!TopKey)
    return false;
  bool Found = false;
  double BestValue = 0.0;
  llvm::SmallString<256> KeyName;
  for (unsigned Index = 0;
       llvm::sys::windows::enumerateRegistryKey(TopKey, Index, KeyName);
       ++Index) {
    // The number from the key name's first digit on, as strtod reads it.
    size_t Digit = llvm::StringRef(KeyName).find_if(llvm::isDigit);
    if (Digit == llvm::StringRef::npos)
      continue;
    std::string Number(llvm::StringRef(KeyName).substr(Digit).take_front(31));
    double Version = strtod(Number.c_str(), nullptr);
    if (Version > BestValue) {
      // Test that the value is indeed there before keeping this index.
      std::string BestName = (llvm::Twine(KeyName) + Rest).str();
      ScopedRegHandle Key(
          llvm::sys::windows::openRegistryKey(TopKey, BestName));
      if (Key && readFullStringValue(Key, valueName, value)) {
        BestValue = Version;
        if (phValue)
          *phValue = BestName;
        Found = true;
      }
    }
  }
  return Found;
#endif // _WIN32
}

const char *llvm::archToWindowsSDKArch(Triple::ArchType Arch) {
  switch (Arch) {
  case Triple::ArchType::x86:
    return "x86";
  case Triple::ArchType::x86_64:
    return "x64";
  case Triple::ArchType::arm:
  case Triple::ArchType::thumb:
    return "arm";
  case Triple::ArchType::aarch64:
    return "arm64";
  default:
    return "";
  }
}

const char *llvm::archToLegacyVCArch(Triple::ArchType Arch) {
  switch (Arch) {
  case Triple::ArchType::x86:
    // x86 is default in legacy VC toolchains.
    // e.g. x86 libs are directly in /lib as opposed to /lib/x86.
    return "";
  case Triple::ArchType::x86_64:
    return "amd64";
  case Triple::ArchType::arm:
  case Triple::ArchType::thumb:
    return "arm";
  case Triple::ArchType::aarch64:
    return "arm64";
  default:
    return "";
  }
}

const char *llvm::archToDevDivInternalArch(Triple::ArchType Arch) {
  switch (Arch) {
  case Triple::ArchType::x86:
    return "i386";
  case Triple::ArchType::x86_64:
    return "amd64";
  case Triple::ArchType::arm:
  case Triple::ArchType::thumb:
    return "arm";
  case Triple::ArchType::aarch64:
    return "arm64";
  default:
    return "";
  }
}

bool llvm::appendArchToWindowsSDKLibPath(int SDKMajor, SmallString<128> LibPath,
                                         Triple::ArchType Arch,
                                         std::string &path) {
  if (SDKMajor >= 8) {
    sys::path::append(LibPath, archToWindowsSDKArch(Arch));
  } else {
    switch (Arch) {
    // In Windows SDK 7.x, x86 libraries are directly in the Lib folder.
    case Triple::x86:
      break;
    case Triple::x86_64:
      sys::path::append(LibPath, "x64");
      break;
    case Triple::arm:
    case Triple::thumb:
      // It is not necessary to link against Windows SDK 7.x when targeting ARM.
      return false;
    default:
      return false;
    }
  }

  path = std::string(LibPath);
  return true;
}

std::string llvm::getSubDirectoryPath(SubDirectoryType Type,
                                      ToolsetLayout VSLayout,
                                      const std::string &VCToolChainPath,
                                      Triple::ArchType TargetArch,
                                      StringRef SubdirParent) {
  const char *SubdirName;
  const char *IncludeName;
  switch (VSLayout) {
  case ToolsetLayout::OlderVS:
    SubdirName = archToLegacyVCArch(TargetArch);
    IncludeName = "include";
    break;
  case ToolsetLayout::VS2017OrNewer:
    SubdirName = archToWindowsSDKArch(TargetArch);
    IncludeName = "include";
    break;
  case ToolsetLayout::DevDivInternal:
    SubdirName = archToDevDivInternalArch(TargetArch);
    IncludeName = "inc";
    break;
  }

  SmallString<256> Path(VCToolChainPath);
  if (!SubdirParent.empty())
    sys::path::append(Path, SubdirParent);

  switch (Type) {
  case SubDirectoryType::Bin:
    if (VSLayout == ToolsetLayout::VS2017OrNewer) {
      // MSVC ships with two linkers: a 32-bit x86 and 64-bit x86 linker.
      // On x86, pick the linker that corresponds to the current process.
      // On ARM64, pick the 32-bit x86 linker; the 64-bit one doesn't run
      // on Windows 10.
      //
      // FIXME: Consider using IsWow64GuestMachineSupported to figure out
      // if we can invoke the 64-bit linker. It's generally preferable
      // because it won't run out of address-space.
      const bool HostIsX64 =
          Triple(sys::getProcessTriple()).getArch() == Triple::x86_64;
      const char *const HostName = HostIsX64 ? "Hostx64" : "Hostx86";
      sys::path::append(Path, "bin", HostName, SubdirName);
    } else { // OlderVS or DevDivInternal
      sys::path::append(Path, "bin", SubdirName);
    }
    break;
  case SubDirectoryType::Include:
    sys::path::append(Path, IncludeName);
    break;
  case SubDirectoryType::Lib:
    sys::path::append(Path, "lib", SubdirName);
    break;
  }
  return std::string(Path);
}

bool llvm::useUniversalCRT(ToolsetLayout VSLayout,
                           const std::string &VCToolChainPath,
                           Triple::ArchType TargetArch, vfs::FileSystem &VFS) {
  SmallString<128> TestPath(getSubDirectoryPath(
      SubDirectoryType::Include, VSLayout, VCToolChainPath, TargetArch));
  sys::path::append(TestPath, "stdlib.h");
  return !VFS.exists(TestPath);
}

bool llvm::getWindowsSDKDir(vfs::FileSystem &VFS,
                            std::optional<StringRef> WinSdkDir,
                            std::optional<StringRef> WinSdkVersion,
                            std::optional<StringRef> WinSysRoot,
                            std::string &Path, int &Major,
                            std::string &WindowsSDKIncludeVersion,
                            std::string &WindowsSDKLibVersion) {
  // Trust /winsdkdir and /winsdkversion if present.
  if (getWindowsSDKDirViaCommandLine(VFS, WinSdkDir, WinSdkVersion, WinSysRoot,
                                     Path, Major, WindowsSDKIncludeVersion)) {
    WindowsSDKLibVersion = WindowsSDKIncludeVersion;
    return true;
  }

  // FIXME: Try env vars (%WindowsSdkDir%, %UCRTVersion%) before going to
  // registry.

  // Try the Windows registry.
  std::string RegistrySDKVersion;
  if (!getSystemRegistryString(
          "SOFTWARE\\Microsoft\\Microsoft SDKs\\Windows\\$VERSION",
          "InstallationFolder", Path, &RegistrySDKVersion))
    return false;
  if (Path.empty() || RegistrySDKVersion.empty())
    return false;

  WindowsSDKIncludeVersion.clear();
  WindowsSDKLibVersion.clear();
  Major = 0;
  std::sscanf(RegistrySDKVersion.c_str(), "v%d.", &Major);
  if (Major <= 7)
    return true;
  if (Major == 8) {
    // Windows SDK 8.x installs libraries in a folder whose names depend on the
    // version of the OS you're targeting.  By default choose the newest, which
    // usually corresponds to the version of the OS you've installed the SDK on.
    const char *Tests[] = {"winv6.3", "win8", "win7"};
    for (const char *Test : Tests) {
      SmallString<128> TestPath(Path);
      sys::path::append(TestPath, "Lib", Test);
      if (VFS.exists(TestPath)) {
        WindowsSDKLibVersion = Test;
        break;
      }
    }
    return !WindowsSDKLibVersion.empty();
  }
  if (Major == 10) {
    if (WinSdkVersion) {
      // Use the user-provided version as-is.
      WindowsSDKIncludeVersion = WinSdkVersion->str();
      WindowsSDKLibVersion = WindowsSDKIncludeVersion;
      return true;
    }

    if (!getWindows10SDKVersionFromPath(VFS, Path, WindowsSDKIncludeVersion))
      return false;
    WindowsSDKLibVersion = WindowsSDKIncludeVersion;
    return true;
  }
  // Unsupported SDK version
  return false;
}

bool llvm::getUniversalCRTSdkDir(vfs::FileSystem &VFS,
                                 std::optional<StringRef> WinSdkDir,
                                 std::optional<StringRef> WinSdkVersion,
                                 std::optional<StringRef> WinSysRoot,
                                 std::string &Path, std::string &UCRTVersion) {
  // If /winsdkdir is passed, use it as location for the UCRT too.
  // FIXME: Should there be a dedicated /ucrtdir to override /winsdkdir?
  int Major;
  if (getWindowsSDKDirViaCommandLine(VFS, WinSdkDir, WinSdkVersion, WinSysRoot,
                                     Path, Major, UCRTVersion))
    return true;

  // FIXME: Try env vars (%UniversalCRTSdkDir%, %UCRTVersion%) before going to
  // registry.

  // vcvarsqueryregistry.bat for Visual Studio 2015 queries the registry
  // for the specific key "KitsRoot10". So do we.
  if (!getSystemRegistryString(
          "SOFTWARE\\Microsoft\\Windows Kits\\Installed Roots", "KitsRoot10",
          Path, nullptr))
    return false;

  if (WinSdkVersion) {
    // Use the user-provided version as-is.
    UCRTVersion = WinSdkVersion->str();
    return true;
  }

  return getWindows10SDKVersionFromPath(VFS, Path, UCRTVersion);
}

bool llvm::findVCToolChainViaCommandLine(
    vfs::FileSystem &VFS, std::optional<StringRef> VCToolsDir,
    std::optional<StringRef> VCToolsVersion,
    std::optional<StringRef> WinSysRoot, std::string &Path,
    ToolsetLayout &VSLayout) {
  // Don't validate the input; trust the value supplied by the user.
  // The primary motivation is to prevent unnecessary file and registry access.
  if (VCToolsDir || WinSysRoot) {
    if (WinSysRoot) {
      SmallString<128> ToolsPath(*WinSysRoot);
      sys::path::append(ToolsPath, "VC", "Tools", "MSVC");
      std::string ToolsVersion;
      if (VCToolsVersion)
        ToolsVersion = VCToolsVersion->str();
      else
        ToolsVersion = getHighestNumericTupleInDirectory(VFS, ToolsPath);
      sys::path::append(ToolsPath, ToolsVersion);
      Path = std::string(ToolsPath);
    } else {
      Path = VCToolsDir->str();
    }
    VSLayout = ToolsetLayout::VS2017OrNewer;
    return true;
  }
  return false;
}

bool llvm::findVCToolChainViaEnvironment(vfs::FileSystem &VFS,
                                         std::string &Path,
                                         ToolsetLayout &VSLayout) {
  // These variables are typically set by vcvarsall.bat
  // when launching a developer command prompt.
  if (std::optional<std::string> VCToolsInstallDir =
          sys::Process::GetEnv("VCToolsInstallDir")) {
    // This is only set by newer Visual Studios, and it leads straight to
    // the toolchain directory.
    Path = std::move(*VCToolsInstallDir);
    VSLayout = ToolsetLayout::VS2017OrNewer;
    return true;
  }
  if (std::optional<std::string> VCInstallDir =
          sys::Process::GetEnv("VCINSTALLDIR")) {
    // If the previous variable isn't set but this one is, then we've found
    // an older Visual Studio. This variable is set by newer Visual Studios too,
    // so this check has to appear second.
    // In older Visual Studios, the VC directory is the toolchain.
    Path = std::move(*VCInstallDir);
    VSLayout = ToolsetLayout::OlderVS;
    return true;
  }

  // We couldn't find any VC environment variables. Let's walk through PATH and
  // see if it leads us to a VC toolchain bin directory. If it does, pick the
  // first one that we find.
  if (std::optional<std::string> PathEnv = sys::Process::GetEnv("PATH")) {
    SmallVector<StringRef, 8> PathEntries;
    StringRef(*PathEnv).split(PathEntries, sys::EnvPathSeparator);
    for (StringRef PathEntry : PathEntries) {
      if (PathEntry.empty())
        continue;

      SmallString<256> ExeTestPath;

      // If cl.exe doesn't exist, then this definitely isn't a VC toolchain.
      ExeTestPath = PathEntry;
      sys::path::append(ExeTestPath, "cl.exe");
      if (!VFS.exists(ExeTestPath))
        continue;

      // cl.exe existing isn't a conclusive test for a VC toolchain; clang also
      // has a cl.exe. So let's check for link.exe too.
      ExeTestPath = PathEntry;
      sys::path::append(ExeTestPath, "link.exe");
      if (!VFS.exists(ExeTestPath))
        continue;

      // whatever/VC/bin --> old toolchain, VC dir is toolchain dir.
      StringRef TestPath = PathEntry;
      bool IsBin = sys::path::filename(TestPath).equals_insensitive("bin");
      if (!IsBin) {
        // Strip any architecture subdir like "amd64".
        TestPath = sys::path::parent_path(TestPath);
        IsBin = sys::path::filename(TestPath).equals_insensitive("bin");
      }
      if (IsBin) {
        StringRef ParentPath = sys::path::parent_path(TestPath);
        StringRef ParentFilename = sys::path::filename(ParentPath);
        if (ParentFilename.equals_insensitive("VC")) {
          Path = std::string(ParentPath);
          VSLayout = ToolsetLayout::OlderVS;
          return true;
        }
        if (ParentFilename.equals_insensitive("x86ret") ||
            ParentFilename.equals_insensitive("x86chk") ||
            ParentFilename.equals_insensitive("amd64ret") ||
            ParentFilename.equals_insensitive("amd64chk")) {
          Path = std::string(ParentPath);
          VSLayout = ToolsetLayout::DevDivInternal;
          return true;
        }

      } else {
        // This could be a new (>=VS2017) toolchain. If it is, we should find
        // path components with these prefixes when walking backwards through
        // the path.
        // Note: empty strings match anything.
        StringRef ExpectedPrefixes[] = {"",     "Host",  "bin", "",
                                        "MSVC", "Tools", "VC"};

        auto It = sys::path::rbegin(PathEntry);
        auto End = sys::path::rend(PathEntry);
        for (StringRef Prefix : ExpectedPrefixes) {
          if (It == End)
            goto NotAToolChain;
          if (!It->starts_with_insensitive(Prefix))
            goto NotAToolChain;
          ++It;
        }

        // We've found a new toolchain!
        // Back up 3 times (/bin/Host/arch) to get the root path.
        StringRef ToolChainPath(PathEntry);
        for (int i = 0; i < 3; ++i)
          ToolChainPath = sys::path::parent_path(ToolChainPath);

        Path = std::string(ToolChainPath);
        VSLayout = ToolsetLayout::VS2017OrNewer;
        return true;
      }

    NotAToolChain:
      continue;
    }
  }
  return false;
}

bool llvm::findVCToolChainViaSetupConfig(
    vfs::FileSystem &VFS, std::optional<StringRef> VCToolsVersion,
    std::string &Path, ToolsetLayout &VSLayout) {
#ifndef _WIN32
  return false;
#else
  // The instances the Visual Studio Setup Configuration COM API enumerates are
  // the directories of %ProgramData%\Microsoft\VisualStudio\Packages\_Instances,
  // each with a state.json: read them directly (COM would load ole32, combase,
  // clbcatq, the setup DLL and shell32 with its tail). As with
  // EnumAllInstances and ParseVersion, the newest installationVersion wins.
  std::optional<std::string> ProgramData = sys::Process::GetEnv("ProgramData");
  if (!ProgramData)
    return false;
  SmallString<256> Instances(*ProgramData);
  sys::path::append(Instances, "Microsoft", "VisualStudio", "Packages",
                    "_Instances");
  std::optional<uint64_t> NewestVersionNum;
  std::string NewestPath;
  std::error_code EC;
  for (sys::fs::directory_iterator It(Instances, EC), End; !EC && It != End;
       It.increment(EC)) {
    SmallString<256> StatePath(It->path());
    sys::path::append(StatePath, "state.json");
    auto State = MemoryBuffer::getFile(StatePath);
    if (!State)
      continue;
    std::string InstallPath, VersionString;
    uint64_t VersionNum;
    if (!findJSONString((*State)->getBuffer(), "installationPath",
                        InstallPath) ||
        !findJSONString((*State)->getBuffer(), "installationVersion",
                        VersionString) ||
        !parseSetupVersion(VersionString, VersionNum))
      continue;
    if (!NewestVersionNum || VersionNum > *NewestVersionNum) {
      NewestPath = std::move(InstallPath);
      NewestVersionNum = VersionNum;
    }
  }
  if (!NewestVersionNum)
    return false;

  // ISetupInstance::ResolvePath(L"VC").
  SmallString<256> VCRootPath(NewestPath);
  sys::path::append(VCRootPath, "VC");

  std::string ToolsVersion;
  if (VCToolsVersion.has_value()) {
    ToolsVersion = *VCToolsVersion;
  } else {
    SmallString<256> ToolsVersionFilePath(VCRootPath);
    sys::path::append(ToolsVersionFilePath, "Auxiliary", "Build",
                      "Microsoft.VCToolsVersion.default.txt");

    auto ToolsVersionFile = MemoryBuffer::getFile(ToolsVersionFilePath);
    if (!ToolsVersionFile)
      return false;

    ToolsVersion = ToolsVersionFile->get()->getBuffer().rtrim();
  }


  SmallString<256> ToolchainPath(VCRootPath);
  sys::path::append(ToolchainPath, "Tools", "MSVC", ToolsVersion);
  auto Status = VFS.status(ToolchainPath);
  if (!Status || !Status->isDirectory())
    return false;

  Path = std::string(ToolchainPath.str());
  VSLayout = ToolsetLayout::VS2017OrNewer;
  return true;
#endif
}

bool llvm::findVCToolChainViaRegistry(std::string &Path,
                                      ToolsetLayout &VSLayout) {
  std::string VSInstallPath;
  if (getSystemRegistryString(R"(SOFTWARE\Microsoft\VisualStudio\$VERSION)",
                              "InstallDir", VSInstallPath, nullptr) ||
      getSystemRegistryString(R"(SOFTWARE\Microsoft\VCExpress\$VERSION)",
                              "InstallDir", VSInstallPath, nullptr)) {
    if (!VSInstallPath.empty()) {
      auto pos = VSInstallPath.find(R"(\Common7\IDE)");
      if (pos == std::string::npos)
        return false;
      SmallString<256> VCPath(StringRef(VSInstallPath.c_str(), pos));
      sys::path::append(VCPath, "VC");

      Path = std::string(VCPath);
      VSLayout = ToolsetLayout::OlderVS;
      return true;
    }
  }
  return false;
}
