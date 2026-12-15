//===- DriverUtils.cpp ----------------------------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// This file contains utility functions for the driver. Because there
// are so many small functions, we created this separate file to make
// Driver.cpp less cluttered.
//
//===----------------------------------------------------------------------===//

#include "COFFLinkerContext.h"
#include "Driver.h"
#include "lld/Common/Args.h"
#include "lld/Common/ErrorHandler.h"
#include "lld/Common/Memory.h"
#include "llvm/ADT/StringExtras.h"
#include "llvm/ADT/StringSwitch.h"
#include "llvm/BinaryFormat/COFF.h"
#include "llvm/IR/Mangler.h"
#include "llvm/Object/COFF.h"
#include "llvm/Object/WindowsResource.h"
#include "llvm/Option/Arg.h"
#include "llvm/Option/ArgList.h"
#include "llvm/Option/Option.h"
#include "llvm/Support/CommandLine.h"
#include "llvm/Support/MathExtras.h"
#include "llvm/Support/Process.h"
#include "llvm/Support/Program.h"
#include "llvm/Support/raw_ostream.h"
#include "llvm/WindowsManifest/WindowsManifestMerger.h"
#include <memory>
#include <optional>

using namespace llvm::COFF;
using namespace llvm::object;
using namespace llvm::opt;
using namespace llvm;
using llvm::sys::Process;

namespace lld {
namespace coff {
namespace {

const uint16_t SUBLANG_ENGLISH_US = 0x0409;
const uint16_t RT_MANIFEST = 24;

class Executor {
public:
  explicit Executor(StringRef s) : prog(saver().save(s)) {}
  void add(StringRef s) { args.push_back(saver().save(s)); }
  void add(std::string &s) { args.push_back(saver().save(s)); }
  void add(Twine s) { args.push_back(saver().save(s)); }
  void add(const char *s) { args.push_back(saver().save(s)); }

  void run() {
    ErrorOr<std::string> exeOrErr = sys::findProgramByName(prog);
    if (auto ec = exeOrErr.getError())
      fatal("unable to find " + prog + " in PATH: " + ec.message());
    StringRef exe = saver().save(*exeOrErr);
    args.insert(args.begin(), exe);

    if (sys::ExecuteAndWait(args[0], args) != 0)
      fatal("ExecuteAndWait failed: " +
            llvm::join(args.begin(), args.end(), " "));
  }

private:
  StringRef prog;
  std::vector<StringRef> args;
};

} // anonymous namespace

// Parses a string in the form of "<integer>[,<integer>]".
void LinkerDriver::parseNumbers(StringRef arg, uint64_t *addr, uint64_t *size) {
  auto [s1, s2] = arg.split(',');
  if (s1.getAsInteger(0, *addr))
    Fatal(ctx) << "invalid number: " << s1;
  if (size && !s2.empty() && s2.getAsInteger(0, *size))
    Fatal(ctx) << "invalid number: " << s2;
}

// Parses a string in the form of "<integer>[.<integer>]".
// If second number is not present, Minor is set to 0.
void LinkerDriver::parseVersion(StringRef arg, uint32_t *major,
                                uint32_t *minor) {
  auto [s1, s2] = arg.split('.');
  if (s1.getAsInteger(10, *major))
    Fatal(ctx) << "invalid number: " << s1;
  *minor = 0;
  if (!s2.empty() && s2.getAsInteger(10, *minor))
    Fatal(ctx) << "invalid number: " << s2;
}

void LinkerDriver::parseGuard(StringRef fullArg) {
  SmallVector<StringRef, 1> splitArgs;
  fullArg.split(splitArgs, ",");
  for (StringRef arg : splitArgs) {
    if (arg.equals_insensitive("no"))
      ctx.config.guardCF = GuardCFLevel::Off;
    else if (arg.equals_insensitive("nolongjmp"))
      ctx.config.guardCF &= ~GuardCFLevel::LongJmp;
    else if (arg.equals_insensitive("noehcont"))
      ctx.config.guardCF &= ~GuardCFLevel::EHCont;
    else if (arg.equals_insensitive("cf") || arg.equals_insensitive("longjmp"))
      ctx.config.guardCF |= GuardCFLevel::CF | GuardCFLevel::LongJmp;
    else if (arg.equals_insensitive("ehcont"))
      ctx.config.guardCF |= GuardCFLevel::CF | GuardCFLevel::EHCont;
    else
      Fatal(ctx) << "invalid argument to --guard: " << arg;
  }
}

// Parses a string in the form of "<subsystem>[<sep><integer>[.<integer>]]".
void LinkerDriver::parseSubsystem(StringRef arg, char sep,
                                  WindowsSubsystem *sys, uint32_t *major,
                                  uint32_t *minor, bool *gotVersion) {
  auto [sysStr, ver] = arg.split(sep);
  std::string sysStrLower = sysStr.lower();
  *sys = StringSwitch<WindowsSubsystem>(sysStrLower)
             .Case("boot_application", IMAGE_SUBSYSTEM_WINDOWS_BOOT_APPLICATION)
             .Case("console", IMAGE_SUBSYSTEM_WINDOWS_CUI)
             .Case("default", IMAGE_SUBSYSTEM_UNKNOWN)
             .Case("efi_application", IMAGE_SUBSYSTEM_EFI_APPLICATION)
             .Case("efi_boot_service_driver",
                   IMAGE_SUBSYSTEM_EFI_BOOT_SERVICE_DRIVER)
             .Case("efi_rom", IMAGE_SUBSYSTEM_EFI_ROM)
             .Case("efi_runtime_driver", IMAGE_SUBSYSTEM_EFI_RUNTIME_DRIVER)
             .Case("native", IMAGE_SUBSYSTEM_NATIVE)
             .Case("posix", IMAGE_SUBSYSTEM_POSIX_CUI)
             .Case("windows", IMAGE_SUBSYSTEM_WINDOWS_GUI)
             .Case("xbox", IMAGE_SUBSYSTEM_XBOX)
             .Default(IMAGE_SUBSYSTEM_UNKNOWN);
  if (*sys == IMAGE_SUBSYSTEM_UNKNOWN && sysStrLower != "default")
    Fatal(ctx) << "unknown subsystem: " << sysStr;
  if (!ver.empty())
    parseVersion(ver, major, minor);
  if (gotVersion)
    *gotVersion = !ver.empty();
}

// Parse a string of the form of "<from>=<to>".
// Results are directly written to Config.
void LinkerDriver::parseMerge(StringRef s) {
  auto [from, to] = s.split('=');
  if (from.empty() || to.empty())
    Fatal(ctx) << "--merge: invalid argument: " << s;
  if (to == ".rsrc")
    Fatal(ctx) << "--merge: cannot merge any section into '.rsrc'";
  if (from == ".reloc" || to == ".reloc")
    Fatal(ctx) << "--merge: cannot merge '.reloc' with any section";
  auto &merge = ctx.config.merge;
  auto it = llvm::lower_bound(merge, from, [](const auto &p, StringRef from) {
    return p.first < from;
  });
  if (it == merge.end() || it->first != from) {
    merge.insert(it, {from, to});
    return;
  }
  StringRef existing = it->second;
  if (existing != to)
    Warn(ctx) << s << ": already merged into " << existing;
}

void LinkerDriver::parsePDBPageSize(StringRef s) {
  int v;
  if (s.getAsInteger(0, v)) {
    Err(ctx) << "--pdb-page-size: invalid argument: " << s;
    return;
  }
  if (v != 4096 && v != 8192 && v != 16384 && v != 32768) {
    Err(ctx) << "--pdb-page-size: invalid argument: " << s;
    return;
  }

  ctx.config.pdbPageSize = v;
}

static uint32_t parseSectionAttributes(COFFLinkerContext &ctx, StringRef s) {
  uint32_t ret = 0;
  for (char c : s.lower()) {
    switch (c) {
    case 'd':
      ret |= IMAGE_SCN_MEM_DISCARDABLE;
      break;
    case 'e':
      ret |= IMAGE_SCN_MEM_EXECUTE;
      break;
    case 'k':
      ret |= IMAGE_SCN_MEM_NOT_CACHED;
      break;
    case 'p':
      ret |= IMAGE_SCN_MEM_NOT_PAGED;
      break;
    case 'r':
      ret |= IMAGE_SCN_MEM_READ;
      break;
    case 's':
      ret |= IMAGE_SCN_MEM_SHARED;
      break;
    case 'w':
      ret |= IMAGE_SCN_MEM_WRITE;
      break;
    default:
      Fatal(ctx) << "--section: invalid argument: " << s;
    }
  }
  return ret;
}

// Parses /section option argument.
void LinkerDriver::parseSection(StringRef s) {
  auto [name, attrs] = s.split(',');
  if (name.empty() || attrs.empty())
    Fatal(ctx) << "--section: invalid argument: " << s;
  ctx.config.section[name] = parseSectionAttributes(ctx, attrs);
}

// Parses /sectionlayout: option argument.
void LinkerDriver::parseSectionLayout(StringRef path) {
  if (path.starts_with("@"))
    path = path.substr(1);
  std::unique_ptr<MemoryBuffer> layoutFile =
      CHECK(MemoryBuffer::getFile(path), "could not open " + path);
  StringRef content = layoutFile->getBuffer();
  int index = 0;

  while (!content.empty()) {
    size_t pos = content.find_first_of("\r\n");
    StringRef line;

    if (pos == StringRef::npos) {
      line = content;
      content = StringRef();
    } else {
      line = content.substr(0, pos);
      content = content.substr(pos).ltrim("\r\n");
    }

    line = line.trim();
    if (line.empty())
      continue;

    StringRef sectionName = line.split(' ').first;

    if (!ctx.config.sectionOrder.try_emplace(sectionName, index).second) {
      Warn(ctx) << "duplicate section '" << sectionName
                << "' in section layout file, ignoring";
      continue;
    }
    ++index;
  }
}

void LinkerDriver::parseDosStub(StringRef path) {
  std::unique_ptr<MemoryBuffer> stub =
      CHECK(MemoryBuffer::getFile(path), "could not open " + path);
  size_t bufferSize = stub->getBufferSize();
  const char *bufferStart = stub->getBufferStart();
  // MS link.exe compatibility:
  // 1. stub must be greater than or equal to 64 bytes
  // 2. stub must start with a valid dos signature 'MZ'
  if (bufferSize < 64)
    Err(ctx) << "--dos-stub: stub must be greater than or equal to 64 bytes: "
             << path;
  if (bufferStart[0] != 'M' || bufferStart[1] != 'Z')
    Err(ctx) << "--dos-stub: invalid DOS signature: " << path;
  delete ctx.config.dosStub;
  ctx.config.dosStub = stub.release();
}

// Parses /functionpadmin option argument.
void LinkerDriver::parseFunctionPadMin(llvm::opt::Arg *a) {
  StringRef arg = a->getNumValues() ? a->getValue() : "";
  if (!arg.empty()) {
    // Optional padding in bytes is given.
    if (arg.getAsInteger(0, ctx.config.functionPadMin))
      Err(ctx) << "--function-pad-min: invalid argument: " << arg;
    return;
  }
  // No optional argument given.
  // Set default padding based on machine, similar to link.exe.
  // There is no default padding for ARM platforms.
  if (ctx.config.machine == AMD64)
    ctx.config.functionPadMin = 6;
  else
    Err(ctx) << "--function-pad-min: invalid argument for this machine: "
             << arg;
}

// Parses /dependentloadflag option argument.
void LinkerDriver::parseDependentLoadFlags(llvm::opt::Arg *a) {
  StringRef arg = a->getNumValues() ? a->getValue() : "";
  if (!arg.empty()) {
    if (arg.getAsInteger(0, ctx.config.dependentLoadFlags))
      Err(ctx) << "--dependent-load-flag: invalid argument: " << arg;
    return;
  }
  // MSVC linker reports error "no argument specified", although MSDN describes
  // argument as optional.
  Err(ctx) << "--dependent-load-flag: no argument specified";
}

// Parses --manifest=side|embed|no. Results are directly written to Config.
void LinkerDriver::parseManifest(StringRef arg) {
  if (arg == "side")
    ctx.config.manifest = Configuration::SideBySide;
  else if (arg == "embed")
    ctx.config.manifest = Configuration::Embed;
  else if (arg == "no")
    ctx.config.manifest = Configuration::No;
  else
    Fatal(ctx) << "--manifest: invalid argument: " << arg;
}

// Parses a string in the form of "level=<string>|uiAccess=<string>|NO".
// Results are directly written to Config.
void LinkerDriver::parseManifestUAC(StringRef arg) {
  if (arg.equals_insensitive("no")) {
    ctx.config.manifestUAC = false;
    return;
  }
  for (;;) {
    arg = arg.ltrim();
    if (arg.empty())
      return;
    if (arg.consume_front_insensitive("level=")) {
      std::tie(ctx.config.manifestLevel, arg) = arg.split(" ");
      continue;
    }
    if (arg.consume_front_insensitive("uiaccess=")) {
      std::tie(ctx.config.manifestUIAccess, arg) = arg.split(" ");
      continue;
    }
    Fatal(ctx) << "invalid option " << arg;
  }
}

// Parses a string in the form of "cd|net[,(cd|net)]*"
// Results are directly written to Config.
void LinkerDriver::parseSwaprun(StringRef arg) {
  do {
    auto [swaprun, newArg] = arg.split(',');
    if (swaprun.equals_insensitive("cd"))
      ctx.config.swaprunCD = true;
    else if (swaprun.equals_insensitive("net"))
      ctx.config.swaprunNet = true;
    else if (swaprun.empty())
      Err(ctx) << "--swaprun: missing argument";
    else
      Err(ctx) << "--swaprun: invalid argument: " << swaprun;
    // To catch trailing commas, e.g. `/spawrun:cd,`
    if (newArg.empty() && arg.ends_with(","))
      Err(ctx) << "--swaprun: missing argument";
    arg = newArg;
  } while (!arg.empty());
}

void LinkerDriver::parseSameAddress(StringRef arg) {
  auto mangledName = getArm64ECMangledFunctionName(arg);
  Symbol *sym = ctx.symtab.addUndefined(mangledName ? *mangledName : arg);

  // MSVC appears to generate thunks even for non-hybrid ARM64EC images.
  // As a side effect, the native symbol is pulled in. Since this is used
  // in the CRT for thread-local constructors, it results in the image
  // containing unnecessary native code. As these thunks don't appear to
  // be useful, we limit this behavior to actual hybrid targets. This may
  // change if compatibility becomes necessary.
  if (ctx.config.machine != ARM64X)
    return;
  Symbol *nativeSym = ctx.hybridSymtab->addUndefined(arg);
  ctx.config.sameAddresses.emplace_back(sym, nativeSym);
}

// An RAII temporary file class that automatically removes a temporary file.
namespace {
class TemporaryFile {
public:
  TemporaryFile(COFFLinkerContext &ctx, StringRef prefix, StringRef extn,
                StringRef contents = "")
      : ctx(ctx) {
    SmallString<128> s;
    if (auto ec = sys::fs::createTemporaryFile("lld-" + prefix, extn, s))
      Fatal(ctx) << "cannot create a temporary file: " << ec.message();
    path = std::string(s);

    if (!contents.empty()) {
      std::error_code ec;
      raw_fd_ostream os(path, ec, sys::fs::OF_None);
      if (ec)
        Fatal(ctx) << "failed to open " << path << ": " << ec.message();
      os << contents;
    }
  }

  TemporaryFile(TemporaryFile &&obj) noexcept : ctx(obj.ctx) {
    std::swap(path, obj.path);
  }

  ~TemporaryFile() {
    if (path.empty())
      return;
    if (sys::fs::remove(path))
      Fatal(ctx) << "failed to remove " << path;
  }

  // Returns a memory buffer of this temporary file.
  // Note that this function does not leave the file open,
  // so it is safe to remove the file immediately after this function
  // is called (you cannot remove an opened file on Windows.)
  std::unique_ptr<MemoryBuffer> getMemoryBuffer() {
    // IsVolatile=true forces MemoryBuffer to not use mmap().
    return CHECK(MemoryBuffer::getFile(path, /*IsText=*/false,
                                       /*RequiresNullTerminator=*/false,
                                       /*IsVolatile=*/true),
                 "could not open " + path);
  }

  COFFLinkerContext &ctx;
  std::string path;
};
}

std::string LinkerDriver::createDefaultXml() {
  std::string ret;
  raw_string_ostream os(ret);

  // Emit the XML. Note that we do *not* verify that the XML attributes are
  // syntactically correct. This is intentional for link.exe compatibility.
  os << "<?xml version=\"1.0\" standalone=\"yes\"?>\n"
     << "<assembly xmlns=\"urn:schemas-microsoft-com:asm.v1\"\n"
     << "          manifestVersion=\"1.0\">\n";
  if (ctx.config.manifestUAC) {
    os << "  <trustInfo xmlns=\"urn:schemas-microsoft-com:asm.v3\">\n"
       << "    <security>\n"
       << "      <requestedPrivileges>\n"
       << "         <requestedExecutionLevel level=" << ctx.config.manifestLevel
       << " uiAccess=" << ctx.config.manifestUIAccess << "/>\n"
       << "      </requestedPrivileges>\n"
       << "    </security>\n"
       << "  </trustInfo>\n";
  }
  for (auto manifestDependency : ctx.config.manifestDependencies) {
    os << "  <dependency>\n"
       << "    <dependentAssembly>\n"
       << "      <assemblyIdentity " << manifestDependency << " />\n"
       << "    </dependentAssembly>\n"
       << "  </dependency>\n";
  }
  os << "</assembly>\n";
  return ret;
}

std::string
LinkerDriver::createManifestXmlWithInternalMt(StringRef defaultXml) {
  std::unique_ptr<MemoryBuffer> defaultXmlCopy =
      MemoryBuffer::getMemBufferCopy(defaultXml);

  windows_manifest::WindowsManifestMerger merger;
  if (auto e = merger.merge(*defaultXmlCopy))
    Fatal(ctx) << "internal manifest tool failed on default xml: "
               << toString(std::move(e));

  for (StringRef filename : ctx.config.manifestInput) {
    std::unique_ptr<MemoryBuffer> manifest =
        check(MemoryBuffer::getFile(filename));
    // Call takeBuffer to include in /reproduce: output if applicable.
    if (auto e = merger.merge(takeBuffer(std::move(manifest))))
      Fatal(ctx) << "internal manifest tool failed on file " << filename << ": "
                 << toString(std::move(e));
  }

  return std::string(merger.getMergedManifest()->getBuffer());
}

std::string
LinkerDriver::createManifestXmlWithExternalMt(StringRef defaultXml) {
  // Create the default manifest file as a temporary file.
  TemporaryFile Default(ctx, "defaultxml", "manifest");
  std::error_code ec;
  raw_fd_ostream os(Default.path, ec, sys::fs::OF_TextWithCRLF);
  if (ec)
    Fatal(ctx) << "failed to open " << Default.path << ": " << ec.message();
  os << defaultXml;
  os.close();

  // Merge user-supplied manifests if they are given.  Since libxml2 is not
  // enabled, we must shell out to Microsoft's mt.exe tool.
  TemporaryFile user(ctx, "user", "manifest");

  Executor e("mt.exe");
  e.add("/manifest");
  e.add(Default.path);
  for (StringRef filename : ctx.config.manifestInput) {
    e.add("/manifest");
    e.add(filename);

    // Manually add the file to the /reproduce: tar if needed.
    if (tar)
      if (auto mbOrErr = MemoryBuffer::getFile(filename))
        takeBuffer(std::move(*mbOrErr));
  }
  e.add("/nologo");
  e.add("/out:" + StringRef(user.path));
  e.run();

  return std::string(
      CHECK(MemoryBuffer::getFile(user.path), "could not open " + user.path)
          .get()
          ->getBuffer());
}

// mt.exe's merge of the default manifest with the --manifest-input files, for
// manifests built from the elements below: ASCII, no entities, CDATA or
// prefixed names, each top-level element in at most one input, and the
// trustInfo, if an input has one, asking for what the default manifest asks.
// Anything else goes to mt.exe itself. The rules are what mt.exe 10.0.28000
// does, compared with it byte for byte over generated inputs:
// - the output is UTF-8 with a BOM, the XML declaration and CRLF, then the
//   document without whitespace between elements, every element with an end
//   tag, attributes double-quoted and in input order, text as written;
// - the top-level elements come in a fixed order (topOrder), so do the
//   windowsSettings children (settingsOrder); compatibility lists its
//   supportedOS before its maxversiontested elements;
// - the first top-level element outside asm.v1 is written as read (an asm.v3
//   trustInfo does not count); every later one, with its descendants, gets a
//   prefix per namespace (ms_asmv3, ms_compatibility, ms_windowsSettingsYYYY)
//   declared on each element, after which its own xmlns declaration stays.
namespace {
constexpr StringLiteral asmV1 = "urn:schemas-microsoft-com:asm.v1";
constexpr StringLiteral asmV2 = "urn:schemas-microsoft-com:asm.v2";
constexpr StringLiteral asmV3 = "urn:schemas-microsoft-com:asm.v3";
constexpr StringLiteral compatV1 = "urn:schemas-microsoft-com:compatibility.v1";
constexpr StringLiteral settingsPrefix = "http://schemas.microsoft.com/SMI/";
constexpr StringLiteral settingsSuffix = "/WindowsSettings";

// The windowsSettings elements mt.exe knows, in the order it writes them,
// with the year of their namespace.
constexpr struct {
  StringLiteral name, year;
} settingsOrder[] = {
    {"dpiAware", "2005"},
    {"dpiAwareness", "2016"},
    {"disableTheming", "2005"},
    {"printerDriverIsolation", "2011"},
    {"disableWindowFiltering", "2011"},
    {"ultraHighResolutionScrollingAware", "2013"},
    {"highResolutionScrollingAware", "2013"},
    {"longPathAware", "2016"},
    {"gdiScaling", "2017"},
    {"activeCodePage", "2019"},
    {"heapType", "2020"},
    {"supportedArchitectures", "2024"},
};

constexpr StringLiteral identityAttrs[] = {
    "type", "name", "version", "processorArchitecture", "publicKeyToken",
    "language"};

constexpr StringLiteral topOrder[] = {"assemblyIdentity", "description",
                                      "dependency",       "trustInfo",
                                      "application",      "compatibility"};

struct XmlElem {
  StringRef name;
  StringRef ns;    // in scope
  StringRef xmlns; // the element's own declaration, if hasXmlns
  StringRef text;  // if hasText
  bool hasXmlns = false;
  bool hasText = false;
  SmallVector<std::pair<StringRef, StringRef>, 4> attrs;
  SmallVector<XmlElem *, 2> children;
};

class ManifestReader {
public:
  ManifestReader(SpecificBumpPtrAllocator<XmlElem> &alloc) : alloc(alloc) {}
  // The <assembly> root, or null outside the subset.
  XmlElem *read(StringRef s);

private:
  static bool isNameStart(char c) { return isAlpha(c) || c == '_'; }
  static bool isNameChar(char c) {
    return isAlnum(c) || c == '_' || c == '.' || c == '-';
  }
  bool name(StringRef &out);
  void skipSpace() {
    while (pos < s.size() && isSpace(s[pos]))
      ++pos;
  }

  SpecificBumpPtrAllocator<XmlElem> &alloc;
  StringRef s;
  size_t pos = 0;
};
} // namespace

bool ManifestReader::name(StringRef &out) {
  size_t begin = pos;
  if (pos == s.size() || !isNameStart(s[pos]))
    return false;
  while (pos < s.size() && isNameChar(s[pos]))
    ++pos;
  out = s.slice(begin, pos);
  return true;
}

XmlElem *ManifestReader::read(StringRef data) {
  data.consume_front("\xEF\xBB\xBF");
  s = data;
  pos = 0;
  for (char c : s)
    if ((unsigned char)c >= 0x80 || c == '&')
      return nullptr;
  for (size_t i = s.find("<!"); i != StringRef::npos; i = s.find("<!", i + 2))
    if (!s.substr(i).starts_with("<!--"))
      return nullptr;

  skipSpace();
  if (s.substr(pos).starts_with("<?xml")) {
    size_t end = s.find("?>", pos);
    if (end == StringRef::npos || s.slice(pos + 2, end).contains('?'))
      return nullptr;
    pos = end + 2;
  } else {
    pos = 0;
  }

  SmallVector<XmlElem *, 8> stack;
  XmlElem *root = nullptr;
  for (;;) {
    size_t lt = s.find('<', pos);
    if (lt == StringRef::npos) {
      if (!s.substr(pos).trim().empty() || !stack.empty())
        return nullptr;
      break;
    }
    StringRef text = s.slice(pos, lt);
    bool hasText = !text.trim().empty();
    pos = lt;
    if (s.substr(pos).starts_with("<!--")) {
      size_t end = s.find("-->", pos + 4);
      if (end == StringRef::npos || hasText)
        return nullptr;
      pos = end + 3;
      continue;
    }
    if (s.substr(pos).starts_with("</")) {
      pos += 2;
      StringRef n;
      if (!name(n))
        return nullptr;
      skipSpace();
      if (pos == s.size() || s[pos] != '>' || stack.empty() ||
          stack.back()->name != n)
        return nullptr;
      ++pos;
      XmlElem *e = stack.pop_back_val();
      if (hasText) {
        if (!e->children.empty() || text.contains('>'))
          return nullptr;
        e->text = text;
        e->hasText = true;
      }
      continue;
    }
    if (hasText)
      return nullptr;
    ++pos;
    XmlElem *e = new (alloc.Allocate()) XmlElem;
    if (!name(e->name))
      return nullptr;
    for (;;) {
      size_t before = pos;
      skipSpace();
      if (pos < s.size() && (s[pos] == '/' || s[pos] == '>'))
        break;
      StringRef an;
      if (pos == before || !name(an))
        return nullptr;
      skipSpace();
      if (pos == s.size() || s[pos] != '=')
        return nullptr;
      ++pos;
      skipSpace();
      if (pos == s.size() || (s[pos] != '"' && s[pos] != '\''))
        return nullptr;
      char quote = s[pos++];
      size_t end = s.find(quote, pos);
      if (end == StringRef::npos)
        return nullptr;
      StringRef av = s.slice(pos, end);
      pos = end + 1;
      if (av.find_first_of("<>\"\t\r\n") != StringRef::npos)
        return nullptr;
      if (an == "xmlns") {
        e->xmlns = av;
        e->hasXmlns = true;
      } else if (an.starts_with("xml")) {
        return nullptr;
      } else {
        e->attrs.push_back({an, av});
      }
    }
    bool empty = s[pos] == '/';
    if (empty && (++pos == s.size() || s[pos] != '>'))
      return nullptr;
    ++pos;
    e->ns = e->hasXmlns ? e->xmlns : stack.empty() ? StringRef() : stack.back()->ns;
    if (!stack.empty())
      stack.back()->children.push_back(e);
    else if (!root)
      root = e;
    else
      return nullptr;
    if (!empty)
      stack.push_back(e);
  }
  if (!root || root->name != "assembly" || root->ns != asmV1 ||
      root->attrs.size() != 1 || root->attrs[0].first != "manifestVersion" ||
      root->attrs[0].second != "1.0")
    return nullptr;
  return root;
}

static bool isPlain(const XmlElem &e) {
  return !e.hasXmlns && !e.hasText && e.attrs.empty() && e.children.size() == 1;
}

static bool checkAssemblyIdentity(const XmlElem &e) {
  if (e.name != "assemblyIdentity" || e.ns != asmV1 || e.hasXmlns ||
      e.hasText || !e.children.empty())
    return false;
  return llvm::all_of(e.attrs, [](const std::pair<StringRef, StringRef> &a) {
    return llvm::is_contained(identityAttrs, a.first);
  });
}

// The trustInfo/security/requestedPrivileges/requestedExecutionLevel chain, or
// null.
static const XmlElem *requestedExecutionLevel(const XmlElem &e) {
  if (e.hasText || !e.attrs.empty() || e.children.size() != 1)
    return nullptr;
  const XmlElem &sec = *e.children[0];
  if (sec.name != "security" || !isPlain(sec))
    return nullptr;
  const XmlElem &rp = *sec.children[0];
  if (rp.name != "requestedPrivileges" || rp.ns != asmV3 || rp.hasText ||
      !rp.attrs.empty() || rp.children.size() != 1 ||
      (rp.hasXmlns && e.ns == asmV3))
    return nullptr;
  const XmlElem *rel = rp.children[0];
  if (rel->name != "requestedExecutionLevel" || rel->ns != asmV3 ||
      rel->hasXmlns || rel->hasText || !rel->children.empty() ||
      rel->attrs.size() != 2)
    return nullptr;
  StringRef a0 = rel->attrs[0].first, a1 = rel->attrs[1].first;
  if (!((a0 == "level" && a1 == "uiAccess") ||
        (a0 == "uiAccess" && a1 == "level")))
    return nullptr;
  return rel;
}

static int settingIndex(const XmlElem &e) {
  for (auto [i, s] : llvm::enumerate(settingsOrder))
    if (e.name == s.name && e.ns.size() == settingsPrefix.size() + 4 +
                                              settingsSuffix.size() &&
        e.ns.starts_with(settingsPrefix) && e.ns.ends_with(settingsSuffix) &&
        e.ns.substr(settingsPrefix.size(), 4) == s.year)
      return i;
  return -1;
}

// Checks a top-level element of an input and puts its children in mt.exe's
// order.
static bool checkTopLevel(XmlElem &e) {
  if (e.name == "assemblyIdentity")
    return checkAssemblyIdentity(e);
  if (e.name == "description")
    return e.ns == asmV1 && !e.hasXmlns && e.attrs.empty() &&
           e.children.empty();
  if (e.name == "dependency")
    return e.ns == asmV1 && isPlain(e) &&
           e.children[0]->name == "dependentAssembly" &&
           isPlain(*e.children[0]) &&
           checkAssemblyIdentity(*e.children[0]->children[0]);
  if (e.name == "trustInfo")
    return (e.ns == asmV2 || e.ns == asmV3) && requestedExecutionLevel(e);
  if (e.name == "application") {
    if (e.ns != asmV3 || e.hasText || !e.attrs.empty() ||
        e.children.size() != 1)
      return false;
    XmlElem &ws = *e.children[0];
    if (ws.name != "windowsSettings" || ws.ns != asmV3 || ws.hasXmlns ||
        ws.hasText || !ws.attrs.empty())
      return false;
    uint32_t seen = 0;
    for (XmlElem *c : ws.children) {
      int i = settingIndex(*c);
      if (i < 0 || (seen >> i & 1) || !c->hasXmlns || !c->hasText ||
          !c->attrs.empty() || !c->children.empty())
        return false;
      seen |= 1u << i;
    }
    llvm::sort(ws.children, [](const XmlElem *a, const XmlElem *b) {
      return settingIndex(*a) < settingIndex(*b);
    });
    return true;
  }
  if (e.name == "compatibility") {
    if (e.ns != compatV1 || e.hasText || !e.attrs.empty() ||
        e.children.size() != 1)
      return false;
    XmlElem &app = *e.children[0];
    if (app.name != "application" || app.ns != compatV1 || app.hasXmlns ||
        app.hasText || !app.attrs.empty())
      return false;
    for (XmlElem *c : app.children)
      if ((c->name != "supportedOS" && c->name != "maxversiontested") ||
          c->ns != compatV1 || c->hasXmlns || c->hasText ||
          !c->children.empty() || c->attrs.size() != 1 ||
          c->attrs[0].first != "Id")
        return false;
    llvm::stable_sort(app.children, [](const XmlElem *a, const XmlElem *b) {
      return a->name == "supportedOS" && b->name != "supportedOS";
    });
    return true;
  }
  return false;
}

static void writeXmlElem(raw_ostream &os, const XmlElem &e, bool prefixed) {
  // The prefix of the namespace: ms_asmv3, ms_compatibility or
  // ms_windowsSettings with the year but for 2005.
  StringRef year;
  bool prefix = prefixed && e.ns != asmV1;
  os << '<';
  if (prefix) {
    if (e.ns == asmV3) {
      os << "ms_asmv3";
    } else if (e.ns == compatV1) {
      os << "ms_compatibility";
    } else {
      year = e.ns.substr(settingsPrefix.size(), 4);
      os << "ms_windowsSettings" << (year == "2005" ? "" : year);
    }
    os << ':';
  }
  os << e.name;
  if (prefix) {
    if (e.ns == asmV3)
      os << " xmlns:ms_asmv3";
    else if (e.ns == compatV1)
      os << " xmlns:ms_compatibility";
    else
      os << " xmlns:ms_windowsSettings" << (year == "2005" ? "" : year);
    os << "=\"" << e.ns << '"';
  }
  if (e.hasXmlns)
    os << " xmlns=\"" << e.xmlns << '"';
  for (const std::pair<StringRef, StringRef> &a : e.attrs)
    os << ' ' << a.first << "=\"" << a.second << '"';
  os << '>';
  if (e.hasText)
    os << e.text;
  for (const XmlElem *c : e.children)
    writeXmlElem(os, *c, prefixed);
  os << "</";
  if (prefix) {
    if (e.ns == asmV3)
      os << "ms_asmv3:";
    else if (e.ns == compatV1)
      os << "ms_compatibility:";
    else
      os << "ms_windowsSettings" << (year == "2005" ? "" : year) << ':';
  }
  os << e.name << '>';
}

// mt.exe's output for the default manifest and the inputs, if they are in the
// subset described above.
static std::optional<std::string>
mergeManifestsLikeMt(StringRef defaultXml, ArrayRef<StringRef> inputs) {
  SpecificBumpPtrAllocator<XmlElem> alloc;
  ManifestReader reader(alloc);
  XmlElem *def = reader.read(defaultXml);
  if (!def || def->children.size() > 1)
    return std::nullopt;
  const XmlElem *defTrust = nullptr;
  if (!def->children.empty()) {
    defTrust = def->children[0];
    if (defTrust->name != "trustInfo" || defTrust->ns != asmV3 ||
        !requestedExecutionLevel(*defTrust))
      return std::nullopt;
  }

  XmlElem *top[std::size(topOrder)] = {};
  for (StringRef input : inputs) {
    XmlElem *root = reader.read(input);
    if (!root)
      return std::nullopt;
    for (XmlElem *c : root->children) {
      auto *it = llvm::find(topOrder, c->name);
      if (it == std::end(topOrder) || top[it - topOrder] || !checkTopLevel(*c))
        return std::nullopt;
      top[it - topOrder] = c;
    }
  }
  constexpr size_t trustIdx = 3;
  if (defTrust && top[trustIdx] &&
      requestedExecutionLevel(*defTrust)->attrs !=
          requestedExecutionLevel(*top[trustIdx])->attrs)
    return std::nullopt; // mt.exe reports the conflict

  std::string out = "\xEF\xBB\xBF<?xml version=\"1.0\" encoding=\"UTF-8\" "
                    "standalone=\"yes\"?>\r\n<assembly xmlns=\"";
  raw_string_ostream os(out);
  os << asmV1 << "\" manifestVersion=\"1.0\">";
  bool first = true;
  for (size_t i = 0; i != std::size(topOrder); ++i) {
    const XmlElem *e = top[i];
    if (!e) {
      if (i == trustIdx && defTrust)
        writeXmlElem(os, *defTrust, false);
      continue;
    }
    if (e->ns == asmV1 || (i == trustIdx && e->ns == asmV3)) {
      writeXmlElem(os, *e, false);
    } else {
      writeXmlElem(os, *e, !first);
      first = false;
    }
  }
  os << "</assembly>";
  return out;
}

std::string LinkerDriver::createManifestXml() {
  std::string defaultXml = createDefaultXml();
  if (ctx.config.manifestInput.empty())
    return defaultXml;

  // Merge the inputs as mt.exe would, without running it, when they are in
  // the subset mergeManifestsLikeMt knows.
  SmallVector<std::unique_ptr<MemoryBuffer>, 4> buffers;
  SmallVector<StringRef, 4> inputs;
  for (StringRef filename : ctx.config.manifestInput) {
    ErrorOr<std::unique_ptr<MemoryBuffer>> mb = MemoryBuffer::getFile(filename);
    if (!mb)
      break;
    inputs.push_back((*mb)->getBuffer());
    buffers.push_back(std::move(*mb));
  }
  if (buffers.size() == ctx.config.manifestInput.size()) {
    if (std::optional<std::string> merged =
            mergeManifestsLikeMt(defaultXml, inputs)) {
      // Add the inputs to the /reproduce: tar if needed.
      if (tar)
        for (std::unique_ptr<MemoryBuffer> &mb : buffers)
          takeBuffer(std::move(mb));
      return std::move(*merged);
    }
  }

  if (windows_manifest::isAvailable())
    return createManifestXmlWithInternalMt(defaultXml);

  return createManifestXmlWithExternalMt(defaultXml);
}

std::unique_ptr<WritableMemoryBuffer>
LinkerDriver::createMemoryBufferForManifestRes(size_t manifestSize) {
  size_t resSize = alignTo(
      object::WIN_RES_MAGIC_SIZE + object::WIN_RES_NULL_ENTRY_SIZE +
          sizeof(object::WinResHeaderPrefix) + sizeof(object::WinResIDs) +
          sizeof(object::WinResHeaderSuffix) + manifestSize,
      object::WIN_RES_DATA_ALIGNMENT);
  return WritableMemoryBuffer::getNewMemBuffer(resSize, ctx.config.outputFile +
                                                            ".manifest.res");
}

static void writeResFileHeader(char *&buf) {
  memcpy(buf, COFF::WinResMagic, sizeof(COFF::WinResMagic));
  buf += sizeof(COFF::WinResMagic);
  memset(buf, 0, object::WIN_RES_NULL_ENTRY_SIZE);
  buf += object::WIN_RES_NULL_ENTRY_SIZE;
}

static void writeResEntryHeader(char *&buf, size_t manifestSize,
                                int manifestID) {
  // Write the prefix.
  auto *prefix = reinterpret_cast<object::WinResHeaderPrefix *>(buf);
  prefix->DataSize = manifestSize;
  prefix->HeaderSize = sizeof(object::WinResHeaderPrefix) +
                       sizeof(object::WinResIDs) +
                       sizeof(object::WinResHeaderSuffix);
  buf += sizeof(object::WinResHeaderPrefix);

  // Write the Type/Name IDs.
  auto *iDs = reinterpret_cast<object::WinResIDs *>(buf);
  iDs->setType(RT_MANIFEST);
  iDs->setName(manifestID);
  buf += sizeof(object::WinResIDs);

  // Write the suffix.
  auto *suffix = reinterpret_cast<object::WinResHeaderSuffix *>(buf);
  suffix->DataVersion = 0;
  suffix->MemoryFlags = object::WIN_RES_PURE_MOVEABLE;
  suffix->Language = SUBLANG_ENGLISH_US;
  suffix->Version = 0;
  suffix->Characteristics = 0;
  buf += sizeof(object::WinResHeaderSuffix);
}

// Create a resource file containing a manifest XML.
std::unique_ptr<MemoryBuffer> LinkerDriver::createManifestRes() {
  std::string manifest = createManifestXml();

  std::unique_ptr<WritableMemoryBuffer> res =
      createMemoryBufferForManifestRes(manifest.size());

  char *buf = res->getBufferStart();
  writeResFileHeader(buf);
  writeResEntryHeader(buf, manifest.size(), ctx.config.manifestID);

  // Copy the manifest data into the .res file.
  std::copy(manifest.begin(), manifest.end(), buf);
  return std::move(res);
}

void LinkerDriver::createSideBySideManifest() {
  std::string path = std::string(ctx.config.manifestFile);
  if (path == "")
    path = (ctx.config.outputFile + ".manifest").str();
  std::error_code ec;
  raw_fd_ostream out(path, ec, sys::fs::OF_TextWithCRLF);
  if (ec)
    Fatal(ctx) << "failed to create manifest: " << ec.message();
  out << createManifestXml();
}

// Parse a string in the form of
// "<name>[=<internalname>][,@ordinal[,NONAME]][,DATA][,PRIVATE]"
// or "<name>=<dllname>.<name>".
// Used for parsing /export arguments.
Export LinkerDriver::parseExport(StringRef arg) {
  Export e;
  e.source = ExportSource::Export;

  StringRef rest;
  std::tie(e.name, rest) = arg.split(",");
  if (e.name.empty())
    goto err;

  if (e.name.contains('=')) {
    auto [x, y] = e.name.split("=");

    // If "<name>=<dllname>.<name>".
    if (y.contains(".")) {
      e.name = x;
      e.forwardTo = y;
    } else {
      e.extName = x;
      e.name = y;
      if (e.name.empty())
        goto err;
    }
  }

  // Optional parameters
  // "[,@ordinal[,NONAME]][,DATA][,PRIVATE][,EXPORTAS,exportname]"
  while (!rest.empty()) {
    StringRef tok;
    std::tie(tok, rest) = rest.split(",");
    if (tok.equals_insensitive("noname")) {
      if (e.ordinal == 0)
        goto err;
      e.noname = true;
      continue;
    }
    if (tok.equals_insensitive("data")) {
      e.data = true;
      continue;
    }
    if (tok.equals_insensitive("constant")) {
      e.constant = true;
      continue;
    }
    if (tok.equals_insensitive("private")) {
      e.isPrivate = true;
      continue;
    }
    if (tok.equals_insensitive("exportas")) {
      if (!rest.empty() && !rest.contains(','))
        e.exportAs = rest;
      else
        Err(ctx) << "invalid EXPORTAS value: " << rest;
      break;
    }
    if (tok.starts_with("@")) {
      int32_t ord;
      if (tok.substr(1).getAsInteger(0, ord))
        goto err;
      if (ord <= 0 || 65535 < ord)
        goto err;
      e.ordinal = ord;
      continue;
    }
    goto err;
  }
  return e;

err:
  Fatal(ctx) << "invalid --export: " << arg;
  llvm_unreachable("");
}

// Parses a string in the form of "key=value" and check
// if value matches previous values for the same key.
void LinkerDriver::checkFailIfMismatch(StringRef arg, InputFile *source) {
  auto [k, v] = arg.split('=');
  if (k.empty() || v.empty())
    Fatal(ctx) << "--failifmismatch: invalid argument: " << arg;
  std::pair<StringRef, InputFile *> existing = ctx.config.mustMatch[k];
  if (!existing.first.empty() && v != existing.first) {
    SmallString<128> sourceStr =
        source ? toString(source) : SmallString<128>("cmd-line");
    SmallString<128> existingStr = existing.second
                                       ? toString(existing.second)
                                       : SmallString<128>("cmd-line");
    Fatal(ctx) << "--failifmismatch: mismatch detected for '" << k << "':\n>>> "
               << existingStr << " has value " << existing.first << "\n>>> "
               << sourceStr << " has value " << v;
  }
  ctx.config.mustMatch[k] = {v, source};
}

// Convert Windows resource files (.res files) to a .obj file.
// Does what cvtres.exe does, but in-process and cross-platform.
MemoryBufferRef LinkerDriver::convertResToCOFF(ArrayRef<MemoryBufferRef> mbs,
                                               ArrayRef<ObjFile *> objs) {
  object::WindowsResourceParser parser;

  std::vector<std::string> duplicates;
  for (MemoryBufferRef mb : mbs) {
    std::unique_ptr<object::Binary> bin = check(object::createBinary(mb));
    object::WindowsResource *rf = dyn_cast<object::WindowsResource>(bin.get());
    if (!rf)
      Fatal(ctx) << "cannot compile non-resource file as resource";

    if (auto ec = parser.parse(rf, duplicates))
      Fatal(ctx) << toString(std::move(ec));
  }

  // Note: This processes all .res files before all objs. Ideally they'd be
  // handled in the same order they were linked (to keep the right one, if
  // there are duplicates that are tolerated due to forceMultipleRes).
  for (ObjFile *f : objs) {
    object::ResourceSectionRef rsf;
    if (auto ec = rsf.load(f->getCOFFObj()))
      Fatal(ctx) << toString(f) << ": " << toString(std::move(ec));

    if (auto ec = parser.parse(rsf, f->getName(), duplicates))
      Fatal(ctx) << toString(std::move(ec));
  }

  for (const auto &dupeDiag : duplicates)
    if (ctx.config.forceMultipleRes)
      Warn(ctx) << dupeDiag;
    else
      Err(ctx) << dupeDiag;

  Expected<std::unique_ptr<MemoryBuffer>> e =
      llvm::object::writeWindowsResourceCOFF(ctx.config.machine, parser,
                                             ctx.config.timestamp);
  if (!e)
    Fatal(ctx) << "failed to write .res to COFF: " << toString(e.takeError());

  MemoryBufferRef mbref = **e;
  make<std::unique_ptr<MemoryBuffer>>(std::move(*e)); // take ownership
  return mbref;
}

// Create OptTable

#define OPTTABLE_CODE
#include "Options.inc"

COFFOptTable::COFFOptTable() : OptTable(optionTables()) {}

static const Visibility coffOptions(COFFOption);

// Set color diagnostics according to --color-diagnostics={auto,always,never}
// or --no-color-diagnostics flags.
static void handleColorDiagnostics(COFFLinkerContext &ctx,
                                   opt::InputArgList &args) {
  auto *arg = args.getLastArg(OPT_color_diagnostics);
  if (!arg)
    return;
  StringRef s = arg->getValue();
  if (s == "always")
    ctx.e.errs().enable_colors(true);
  else if (s == "never")
    ctx.e.errs().enable_colors(false);
  else if (s != "auto")
    Err(ctx) << "unknown option: --color-diagnostics=" << s;
}

static cl::TokenizerCallback getQuotingStyle(COFFLinkerContext &ctx,
                                             opt::InputArgList &args) {
  if (auto *arg = args.getLastArg(OPT_rsp_quoting)) {
    StringRef s = arg->getValue();
    if (s != "windows" && s != "posix")
      Err(ctx) << "invalid response file quoting: " << s;
    if (s == "windows")
      return cl::TokenizeWindowsCommandLine;
    return cl::TokenizeGNUCommandLine;
  }
  // Response files for Windows targets use Windows quoting on every host
  // (clang writes its lld-link response files so).
  return cl::TokenizeWindowsCommandLine;
}

ArgParser::ArgParser(COFFLinkerContext &c) : ctx(c) {}

// Parses a given list of options.
opt::InputArgList ArgParser::parse(ArrayRef<const char *> argv) {
  // Make InputArgList from string vectors.
  unsigned missingIndex;
  unsigned missingCount;

  // We need to get the quoting style for response files before parsing all
  // options so we parse here before and ignore all the options but
  // --rsp-quoting.
  opt::InputArgList args = ctx.optTable.ParseArgs(
      argv.drop_front(), missingIndex, missingCount, coffOptions);

  // Expand response files (arguments in the form of @<filename>), and then
  // parse the argument again.
  SmallVector<const char *, 256> expandedArgv(argv.data(),
                                              argv.data() + argv.size());
  cl::ExpandResponseFiles(saver(), getQuotingStyle(ctx, args), expandedArgv);
  args = ctx.optTable.ParseArgs(ArrayRef(expandedArgv).drop_front(),
                                missingIndex, missingCount, coffOptions);

  // Print the real command line if response files are expanded.
  if (args.hasArg(OPT_verbose) && argv.size() != expandedArgv.size()) {
    std::string msg = "Command line:";
    for (const char *s : expandedArgv)
      msg += " " + std::string(s);
    Msg(ctx) << msg;
  }

  // Save the command line after response file expansion so we can write it to
  // the PDB if necessary. Mimic MSVC, which skips input files.
  ctx.config.argv = {argv[0]};
  for (opt::Arg *arg : args) {
    if (arg->getOption().getKind() != opt::Option::InputClass) {
      ctx.config.argv.emplace_back(args.getArgString(arg->getIndex()));
    }
  }

  // Handle --fatal-warnings early since it converts missing argument warnings
  // to errors.
  ctx.e.fatalWarnings =
      args.hasFlag(OPT_fatal_warnings, OPT_no_fatal_warnings, false);

  if (missingCount)
    Fatal(ctx) << args.getArgString(missingIndex) << ": missing argument";

  handleColorDiagnostics(ctx, args);

  for (opt::Arg *arg : args.filtered(OPT_UNKNOWN)) {
    std::string nearest;
    if (ctx.optTable.findNearest(arg->getAsString(args), nearest,
                                 coffOptions) > 1)
      Err(ctx) << "unknown argument '" << arg->getAsString(args) << "'";
    else
      Err(ctx) << "unknown argument '" << arg->getAsString(args)
               << "', did you mean '" << nearest << "'";
  }
  return args;
}

// Tokenizes and parses a given string as command line in .drective section.
ParsedDirectives ArgParser::parseDirectives(StringRef s) {
  ParsedDirectives result;
  SmallVector<const char *, 16> rest;

  // Handle /EXPORT and /INCLUDE in a fast path. These directives can appear for
  // potentially every symbol in the object, so they must be handled quickly.
  SmallVector<StringRef, 16> tokens;
  cl::TokenizeWindowsCommandLineNoCopy(s, saver(), tokens);
  for (StringRef tok : tokens) {
    if (tok.starts_with_insensitive("/export:") ||
        tok.starts_with_insensitive("-export:"))
      result.exports.push_back(tok.substr(strlen("/export:")));
    else if (tok.starts_with_insensitive("/include:") ||
             tok.starts_with_insensitive("-include:"))
      result.includes.push_back(tok.substr(strlen("/include:")));
    else {
      // Copy substrings that are not valid C strings. The tokenizer may have
      // already copied quoted arguments for us, so those do not need to be
      // copied again.
      bool HasNul = tok.end() != s.end() && tok.data()[tok.size()] == '\0';
      rest.push_back(HasNul ? tok.data() : saver().save(tok).data());
    }
  }

  // Make InputArgList from unparsed string vectors.
  unsigned missingIndex;
  unsigned missingCount;

  result.args =
      ctx.directivesTable.ParseArgs(rest, missingIndex, missingCount);

  if (missingCount)
    Fatal(ctx) << result.args.getArgString(missingIndex)
               << ": missing argument";
  return result;
}

void LinkerDriver::printHelp(const char *argv0) {
  ctx.optTable.printHelp(ctx.e.outs(),
                         (std::string(argv0) + " [options] file...").c_str(),
                         "LLVM Linker", /*ShowHidden=*/false,
                         /*ShowAllAliases=*/true, coffOptions);
}

} // namespace coff
} // namespace lld
