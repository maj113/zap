//===- MCContext.h - Machine Code Context -----------------------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef LLVM_MC_MCCONTEXT_H
#define LLVM_MC_MCCONTEXT_H

#include "llvm/ADT/DenseMap.h"
#include "llvm/ADT/STLExtras.h"
#include "llvm/ADT/SetVector.h"
#include "llvm/ADT/SmallString.h"
#include "llvm/ADT/StringMap.h"
#include "llvm/ADT/StringRef.h"
#include "llvm/ADT/Twine.h"
#include "llvm/BinaryFormat/Dwarf.h"
#include "llvm/MC/MCAsmMacro.h"
#include "llvm/MC/MCDwarf.h"
#include "llvm/MC/MCSection.h"
#include "llvm/MC/MCSymbolTableEntry.h"
#include "llvm/MC/SectionKind.h"
#include "llvm/Support/Allocator.h"
#include "llvm/Support/Compiler.h"
#include "llvm/Support/Error.h"
#include "llvm/Support/MD5.h"
#include "llvm/Support/StableArray.h"
#include "llvm/Support/StringSaver.h"
#include "llvm/Support/raw_ostream.h"
#include <algorithm>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace llvm {

class CodeViewContext;
class MCAsmInfo;
class MCInst;
class MCObjectFileInfo;
class MCRegisterInfo;
class MCSection;
class MCSectionCOFF;
class MCSectionELF;
class MCSectionMachO;
class MCStreamer;
class MCSubtargetInfo;
class MCSymbol;
class MCSymbolELF;
class MCTargetOptions;
class MDNode;
template <typename T> class SmallVectorImpl;
class SMDiagnostic;
class SMLoc;
class SourceMgr;
enum class EmitDwarfUnwindType;

/// Context object for machine code objects.  This class owns all of the
/// sections that it creates.
///
class MCContext {
public:
  using SymbolTable = StringMap<MCSymbolTableValue, BumpPtrAllocator &>;
  /// Reports a diagnostic. Context is the pointer given to
  /// setDiagnosticHandler; IsInlineAsm tells whether it comes from inline
  /// assembly, whose buffers LocInfos maps to their location metadata.
  using DiagHandlerTy = void (*)(const void *Context, const SMDiagnostic &,
                                 bool IsInlineAsm, const SourceMgr &,
                                 ArrayRef<const MDNode *> LocInfos);
  enum Environment { IsMachO, IsELF, IsCOFF };

private:
  Environment Env;

  /// The triple for this object.
  Triple TT;

  /// The SourceMgr for this object, if any.
  const SourceMgr *SrcMgr = nullptr;

  /// The SourceMgr for inline assembly, if any.
  std::unique_ptr<SourceMgr> InlineSrcMgr;
  SmallVector<const MDNode *, 0> LocInfos;

  DiagHandlerTy DiagHandler;
  const void *DiagContext = nullptr;

  /// The MCAsmInfo for this target.
  const MCAsmInfo &MAI;

  /// The MCRegisterInfo for this target.
  const MCRegisterInfo *MRI = nullptr;

  /// The MCObjectFileInfo for this target.
  const MCObjectFileInfo *MOFI = nullptr;

  /// The MCSubtargetInfo for this target.
  const MCSubtargetInfo *MSTI = nullptr;

  std::unique_ptr<CodeViewContext> CVContext;

  /// Allocator object used for creating machine code objects.
  ///
  /// We use a bump pointer allocator to avoid the need to track all allocated
  /// objects.
  BumpPtrAllocator Allocator;

  /// For MCFragment instances.
  BumpPtrAllocator FragmentAllocator;

  SpecificBumpPtrAllocator<MCSectionCOFF> COFFAllocator;
  SpecificBumpPtrAllocator<MCSectionELF> ELFAllocator;
  SpecificBumpPtrAllocator<MCSectionMachO> MachOAllocator;

  /// Bindings of names to symbol table values.
  SymbolTable Symbols;

  /// A mapping from a local label number and an instance count to a symbol.
  /// For example, in the assembly
  ///     1:
  ///     2:
  ///     1:
  /// We have three labels represented by the pairs (1, 0), (2, 0) and (1, 1)
  DenseMap<std::pair<unsigned, unsigned>, MCSymbol *> LocalSymbols;

  /// Keeps track of labels that are used in inline assembly.
  StringMap<MCSymbol *, BumpPtrAllocator &> InlineAsmUsedLabelNames;

  /// The current instance number of each directional local label.
  DenseMap<unsigned, unsigned> Instances;
  /// NextInstance() creates the next instance of the directional local label
  /// for the LocalLabelVal and adds it to the map if needed.
  unsigned NextInstance(unsigned LocalLabelVal);
  /// GetInstance() gets the current instance of the directional local label
  /// for the LocalLabelVal and adds it to the map if needed.
  unsigned GetInstance(unsigned LocalLabelVal);

  /// The file name of the log file from the environment variable
  /// AS_SECURE_LOG_FILE.  Which must be set before the .secure_log_unique
  /// directive is used or it is an error.
  std::string SecureLogFile;
  /// The stream that gets written to for the .secure_log_unique directive.
  std::unique_ptr<raw_fd_ostream> SecureLog;
  /// Boolean toggled when .secure_log_unique / .secure_log_reset is seen to
  /// catch errors if .secure_log_unique appears twice without
  /// .secure_log_reset appearing between them.
  bool SecureLogUsed = false;

  /// The compilation directory to use for DW_AT_comp_dir.
  SmallString<128> CompilationDir;

  /// Prefix replacement map for source file information.
  SmallVector<std::pair<std::string, std::string>, 0> DebugPrefixMap;

  /// The main file name if passed in explicitly.
  std::string MainFileName;

  /// The dwarf file and directory tables from the dwarf .file directive.
  /// We now emit a line table for each compile unit. To reduce the prologue
  /// size of each line table, the files and directories used by each compile
  /// unit are separated. The tables live at fixed addresses in LineTableStore;
  /// LineTablesByCU maps a compile unit ID to its table, or null.
  StableArray<MCDwarfLineTable> LineTableStore{1u << 16};
  SmallVector<MCDwarfLineTable *, 1> LineTablesByCU;

  /// The current dwarf line information from the last dwarf .loc directive.
  MCDwarfLoc CurrentDwarfLoc;
  bool DwarfLocSeen = false;

  /// Generate dwarf debugging info for assembly source files.
  bool GenDwarfForAssembly = false;

  /// The current dwarf file number when generate dwarf debugging info for
  /// assembly source files.
  unsigned GenDwarfFileNumber = 0;

  /// Sections for generating the .debug_ranges and .debug_aranges sections.
  SetVector<MCSection *> SectionsForRanges;

  /// The information gathered from labels that will have dwarf label
  /// entries when generating dwarf assembly source files.
  SmallVector<MCGenDwarfLabelEntry, 0> MCGenDwarfLabelEntries;

  /// The string to embed in the debug information for the compile unit, if
  /// non-empty.
  StringRef DwarfDebugFlags;

  /// The string to embed in as the dwarf AT_producer for the compile unit, if
  /// non-empty.
  StringRef DwarfDebugProducer;

  /// The maximum version of dwarf that we should emit.
  uint16_t DwarfVersion = 4;

  /// The format of dwarf that we emit.
  dwarf::DwarfFormat DwarfFormat = dwarf::DWARF32;

  /// Honor temporary labels, this is useful for debugging semantic
  /// differences between temporary and non-temporary labels (primarily on
  /// Darwin).
  bool SaveTempLabels = false;
  bool UseNamesOnTempLabels = false;

  /// The Compile Unit ID that we are currently processing.
  unsigned DwarfCompileUnitID = 0;

  StringMap<MCSectionMachO *> MachOUniquingMap;
  /// Keyed by the section name, a NUL, the COMDAT symbol name, a NUL, then the
  /// selection and the unique ID as raw native-endian words.
  StringMap<MCSectionCOFF *> COFFUniquingMap;
  StringMap<MCSectionELF *> ELFUniquingMap;
  StringMap<bool> RelSecNames;

  /// Copies of MCSubtargetInfo created by getSubtargetCopy(). These must live
  /// as long as the context since fragments reference them.
  SmallVector<std::unique_ptr<MCSubtargetInfo>, 0> SubtargetCopies;

  /// Do automatic reset in destructor
  bool AutoReset;

  bool HadError = false;

  /// Machine code generation runs on several threads
  /// (llvm/CodeGen/ParallelMachineCodeGen.h): symbols, sections and
  /// allocations take this lock.
  bool Concurrent = false;
  mutable std::recursive_mutex ConcurrentLock;
  void *allocateConcurrent(unsigned Size, unsigned Align);

public:
  class ConcurrentGuard {
    const MCContext *Locked = nullptr;

  public:
    explicit ConcurrentGuard(const MCContext &C) {
      if (C.Concurrent) {
        C.ConcurrentLock.lock();
        Locked = &C;
      }
    }
    ConcurrentGuard(const ConcurrentGuard &) = delete;
    ConcurrentGuard &operator=(const ConcurrentGuard &) = delete;
    ~ConcurrentGuard() {
      if (Locked)
        Locked->ConcurrentLock.unlock();
    }
  };

  /// See Concurrent.
  void setConcurrent(bool C) { Concurrent = C; }

private:
  void reportCommon(SMLoc Loc,
                    function_ref<void(SMDiagnostic &, const SourceMgr *)>);

  MCSymbolTableEntry &getSymbolTableEntry(StringRef Name);

  MCSymbol *createSymbolImpl(const MCSymbolTableEntry *Name, bool IsTemporary);
  MCSymbol *createRenamableSymbol(const Twine &Name, bool AlwaysAddSuffix,
                                  bool IsTemporary);

  MCSymbol *getOrCreateDirectionalLocalSymbol(unsigned LocalLabelVal,
                                              unsigned Instance);

  template <typename Symbol>
  Symbol *getOrCreateSectionSymbol(StringRef Section);

  MCSectionELF *createELFSectionImpl(StringRef Section, unsigned Type,
                                     unsigned Flags, unsigned EntrySize,
                                     const MCSymbolELF *Group, bool IsComdat,
                                     unsigned UniqueID,
                                     const MCSymbolELF *LinkedToSym);

  /// Map of currently defined macros.
  StringMap<MCAsmMacro> MacroMap;

  // Symbols must be assigned to a section with a compatible entry size and
  // flags. This map is used to assign unique IDs to sections to distinguish
  // between sections with identical names but incompatible entry sizes and/or
  // flags. This can occur when a symbol is explicitly assigned to a section,
  // e.g. via __attribute__((section("myname"))). The map key is the tuple
  // (section name, flags, entry size).
  DenseMap<std::tuple<StringRef, unsigned, unsigned>, unsigned> ELFEntrySizeMap;

  // This set is used to record the generic mergeable section names seen.
  // These are sections that are created as mergeable e.g. .debug_str. We need
  // to avoid assigning non-mergeable symbols to these sections. It is used
  // to prevent non-mergeable symbols being explicitly assigned  to mergeable
  // sections (e.g. via _attribute_((section("myname")))).
  DenseSet<StringRef> ELFSeenGenericMergeableSections;

public:
  LLVM_ABI explicit MCContext(const Triple &TheTriple, const MCAsmInfo &MAI,
                              const MCRegisterInfo &MRI,
                              const MCSubtargetInfo &MSTI,
                              const SourceMgr *Mgr = nullptr,
                              bool DoAutoReset = true);
  MCContext(const MCContext &) = delete;
  MCContext &operator=(const MCContext &) = delete;
  LLVM_ABI ~MCContext();

  Environment getObjectFileType() const { return Env; }
  bool isELF() const { return Env == IsELF; }
  bool isMachO() const { return Env == IsMachO; }

  const Triple &getTargetTriple() const { return TT; }
  const SourceMgr *getSourceManager() const { return SrcMgr; }

  LLVM_ABI void initInlineSourceManager();
  SourceMgr *getInlineSourceManager() { return InlineSrcMgr.get(); }
  SmallVectorImpl<const MDNode *> &getLocInfos() { return LocInfos; }
  void setDiagnosticHandler(DiagHandlerTy DiagHandler,
                            const void *DiagContext) {
    this->DiagHandler = DiagHandler;
    this->DiagContext = DiagContext;
  }

  void setObjectFileInfo(const MCObjectFileInfo *Mofi) { MOFI = Mofi; }

  const MCAsmInfo &getAsmInfo() const { return MAI; }

  const MCRegisterInfo *getRegisterInfo() const { return MRI; }

  const MCObjectFileInfo *getObjectFileInfo() const { return MOFI; }

  const MCSubtargetInfo *getSubtargetInfo() const { return MSTI; }

  LLVM_ABI const MCTargetOptions &getTargetOptions() const;

  LLVM_ABI CodeViewContext &getCVContext();

  void setUseNamesOnTempLabels(bool Value) { UseNamesOnTempLabels = Value; }

  /// \name Module Lifetime Management
  /// @{

  /// reset - return object to right after construction state to prepare
  /// to process a new module
  LLVM_ABI void reset();

  /// @}

  /// \name Symbol Management
  /// @{

  /// Create a new linker temporary symbol with the specified prefix (Name) or
  /// "tmp". This creates a "l"-prefixed symbol for Mach-O and is identical to
  /// createNamedTempSymbol for other object file formats.
  LLVM_ABI MCSymbol *createLinkerPrivateTempSymbol();
  LLVM_ABI MCSymbol *createLinkerPrivateSymbol(const Twine &Name);

  /// Create a temporary symbol with a unique name. The name will be omitted
  /// in the symbol table if UseNamesOnTempLabels is false (default except
  /// MCAsmStreamer). The overload without Name uses an unspecified name.
  LLVM_ABI MCSymbol *createTempSymbol();
  LLVM_ABI MCSymbol *createTempSymbol(const Twine &Name,
                                      bool AlwaysAddSuffix = true);

  /// Create a temporary symbol with a unique name whose name cannot be
  /// omitted in the symbol table. This is rarely used.
  LLVM_ABI MCSymbol *createNamedTempSymbol();
  LLVM_ABI MCSymbol *createNamedTempSymbol(const Twine &Name);

  /// Get or create a symbol for a basic block. For non-always-emit symbols,
  /// this behaves like createTempSymbol, except that it uses the
  /// InternalSymbolPrefix. When AlwaysEmit is true, behaves like
  /// getOrCreateSymbol, prefixed with InternalSymbolPrefix.
  LLVM_ABI MCSymbol *createBlockSymbol(const Twine &Name,
                                       bool AlwaysEmit = false);

  /// Create a local, non-temporary symbol like an ELF mapping symbol. Calling
  /// the function with the same name will generate new, unique instances.
  LLVM_ABI MCSymbol *createLocalSymbol(StringRef Name);

  /// Create the definition of a directional local symbol for numbered label
  /// (used for "1:" definitions).
  LLVM_ABI MCSymbol *createDirectionalLocalSymbol(unsigned LocalLabelVal);

  /// Create and return a directional local symbol for numbered label (used
  /// for "1b" or 1f" references).
  LLVM_ABI MCSymbol *getDirectionalLocalSymbol(unsigned LocalLabelVal,
                                               bool Before);

  /// Lookup the symbol inside with the specified \p Name.  If it exists,
  /// return it.  If not, create a forward reference and return it.
  ///
  /// \param Name - The symbol name, which must be unique across all symbols.
  LLVM_ABI MCSymbol *getOrCreateSymbol(const Twine &Name);

  /// Variant of getOrCreateSymbol that handles backslash-escaped symbols.
  /// For example, parse "a\"b\\" as a"\.
  LLVM_ABI MCSymbol *parseSymbol(const Twine &Name);

  /// Gets a symbol that will be defined to the final stack offset of a local
  /// variable after codegen.
  ///
  /// \param Idx - The index of a local variable passed to \@llvm.localescape.
  LLVM_ABI MCSymbol *getOrCreateFrameAllocSymbol(const Twine &FuncName,
                                                 unsigned Idx);

  LLVM_ABI MCSymbol *getOrCreateParentFrameOffsetSymbol(const Twine &FuncName);

  LLVM_ABI MCSymbol *getOrCreateLSDASymbol(const Twine &FuncName);

  /// Get the symbol for \p Name, or null.
  LLVM_ABI MCSymbol *lookupSymbol(const Twine &Name) const;

  /// Clone a symbol for the .set directive, replacing it in the symbol table.
  /// Existing references to the original symbol remain unchanged, and the
  /// original symbol is not emitted to the symbol table.
  LLVM_ABI MCSymbol *cloneSymbol(MCSymbol &Sym);

  /// Set value for a symbol.
  LLVM_ABI void setSymbolValue(MCStreamer &Streamer, const Twine &Sym,
                               uint64_t Val);

  /// getSymbols - Get a reference for the symbol table for clients that
  /// want to, for example, iterate over all symbols. 'const' because we
  /// still want any modifications to the table itself to use the MCContext
  /// APIs.
  const SymbolTable &getSymbols() const { return Symbols; }

  /// isInlineAsmLabel - Return true if the name is a label referenced in
  /// inline assembly.
  MCSymbol *getInlineAsmLabel(StringRef Name) const {
    return InlineAsmUsedLabelNames.lookup(Name);
  }

  /// registerInlineAsmLabel - Records that the name is a label referenced in
  /// inline assembly.
  LLVM_ABI void registerInlineAsmLabel(MCSymbol *Sym);

  /// @}

  /// \name Section Management
  /// @{

  /// Return the MCSection for the specified mach-o section.  This requires
  /// the operands to be valid.
  LLVM_ABI MCSectionMachO *getMachOSection(StringRef Segment, StringRef Section,
                                           unsigned TypeAndAttributes,
                                           unsigned Reserved2, SectionKind K,
                                           const char *BeginSymName = nullptr);

  MCSectionMachO *getMachOSection(StringRef Segment, StringRef Section,
                                  unsigned TypeAndAttributes, SectionKind K,
                                  const char *BeginSymName = nullptr) {
    return getMachOSection(Segment, Section, TypeAndAttributes, 0, K,
                           BeginSymName);
  }

  MCSectionELF *getELFSection(const Twine &Section, unsigned Type,
                              unsigned Flags) {
    return getELFSection(Section, Type, Flags, 0, "", false);
  }

  MCSectionELF *getELFSection(const Twine &Section, unsigned Type,
                              unsigned Flags, unsigned EntrySize) {
    return getELFSection(Section, Type, Flags, EntrySize, "", false,
                         MCSection::NonUniqueID, nullptr);
  }

  MCSectionELF *getELFSection(const Twine &Section, unsigned Type,
                              unsigned Flags, unsigned EntrySize,
                              const Twine &Group, bool IsComdat) {
    return getELFSection(Section, Type, Flags, EntrySize, Group, IsComdat,
                         MCSection::NonUniqueID, nullptr);
  }

  LLVM_ABI MCSectionELF *getELFSection(const Twine &Section, unsigned Type,
                                       unsigned Flags, unsigned EntrySize,
                                       const Twine &Group, bool IsComdat,
                                       unsigned UniqueID,
                                       const MCSymbolELF *LinkedToSym);

  LLVM_ABI MCSectionELF *getELFSection(const Twine &Section, unsigned Type,
                                       unsigned Flags, unsigned EntrySize,
                                       const MCSymbolELF *Group, bool IsComdat,
                                       unsigned UniqueID,
                                       const MCSymbolELF *LinkedToSym);

  /// Get a section with the provided group identifier. This section is
  /// named by concatenating \p Prefix with '.' then \p Suffix. The \p Type
  /// describes the type of the section and \p Flags are used to further
  /// configure this named section.
  LLVM_ABI MCSectionELF *getELFNamedSection(const Twine &Prefix,
                                            const Twine &Suffix, unsigned Type,
                                            unsigned Flags,
                                            unsigned EntrySize = 0);

  LLVM_ABI MCSectionELF *
  createELFRelSection(const Twine &Name, unsigned Type, unsigned Flags,
                      unsigned EntrySize, const MCSymbolELF *Group,
                      const MCSectionELF *RelInfoSection);

  LLVM_ABI MCSectionELF *createELFGroupSection(const MCSymbolELF *Group,
                                               bool IsComdat);

  LLVM_ABI void recordELFMergeableSectionInfo(StringRef SectionName,
                                              unsigned Flags, unsigned UniqueID,
                                              unsigned EntrySize);

  LLVM_ABI bool isELFImplicitMergeableSectionNamePrefix(StringRef Name);

  LLVM_ABI bool isELFGenericMergeableSection(StringRef Name);

  /// Return the unique ID of the section with the given name, flags and entry
  /// size, if it exists.
  LLVM_ABI std::optional<unsigned>
  getELFUniqueIDForEntsize(StringRef SectionName, unsigned Flags,
                           unsigned EntrySize);

  LLVM_ABI MCSectionCOFF *
  getCOFFSection(StringRef Section, unsigned Characteristics,
                 StringRef COMDATSymName, int Selection,
                 unsigned UniqueID = MCSection::NonUniqueID);

  LLVM_ABI MCSectionCOFF *getCOFFSection(StringRef Section,
                                         unsigned Characteristics);

  /// Gets or creates a section equivalent to Sec that is associated with the
  /// section containing KeySym. For example, to create a debug info section
  /// associated with an inline function, pass the normal debug info section
  /// as Sec and the function symbol as KeySym.
  LLVM_ABI MCSectionCOFF *
  getAssociativeCOFFSection(MCSectionCOFF *Sec, const MCSymbol *KeySym,
                            unsigned UniqueID = MCSection::NonUniqueID);

  // Create and save a copy of STI and return a reference to the copy.
  LLVM_ABI MCSubtargetInfo &getSubtargetCopy(const MCSubtargetInfo &STI);

  /// @}

  /// \name Dwarf Management
  /// @{

  /// Get the compilation directory for DW_AT_comp_dir
  /// The compilation directory should be set with \c setCompilationDir before
  /// calling this function. If it is unset, an empty string will be returned.
  StringRef getCompilationDir() const { return CompilationDir; }

  /// Set the compilation directory for DW_AT_comp_dir
  void setCompilationDir(StringRef S) { CompilationDir = S.str(); }

  /// Add an entry to the debug prefix map.
  LLVM_ABI void addDebugPrefixMapEntry(const std::string &From,
                                       const std::string &To);

  /// Remap one path in-place as per the debug prefix map.
  LLVM_ABI void remapDebugPath(SmallVectorImpl<char> &Path);

  // Remaps all debug directory paths in-place as per the debug prefix map.
  LLVM_ABI void RemapDebugPaths();

  /// Get the main file name for use in error messages and debug
  /// info. This can be set to ensure we've got the correct file name
  /// after preprocessing or for -save-temps.
  const std::string &getMainFileName() const { return MainFileName; }

  /// Set the main file name and override the default.
  void setMainFileName(StringRef S) { MainFileName = std::string(S); }

  /// Creates an entry in the dwarf file and directory tables. A null Checksum
  /// or Source means the file has none.
  LLVM_ABI Expected<unsigned>
  getDwarfFile(StringRef Directory, StringRef FileName, unsigned FileNumber,
               const MD5::MD5Result *Checksum, const StringRef *Source,
               unsigned CUID);

  LLVM_ABI bool isValidDwarfFileNumber(unsigned FileNumber, unsigned CUID = 0);

  /// The line tables of the compile units that have one, in ID order.
  auto getMCDwarfLineTables() const {
    return make_filter_range(LineTablesByCU,
                             [](const MCDwarfLineTable *T) { return T; });
  }

  MCDwarfLineTable &getMCDwarfLineTable(unsigned CUID) {
    if (CUID >= LineTablesByCU.size())
      LineTablesByCU.resize(CUID + 1);
    MCDwarfLineTable *&T = LineTablesByCU[CUID];
    if (!T)
      T = &LineTableStore.emplace_back();
    return *T;
  }

  const MCDwarfLineTable &getMCDwarfLineTable(unsigned CUID) const {
    assert(CUID < LineTablesByCU.size() && LineTablesByCU[CUID]);
    return *LineTablesByCU[CUID];
  }

  const SmallVectorImpl<MCDwarfFile> &getMCDwarfFiles(unsigned CUID = 0) {
    return getMCDwarfLineTable(CUID).getMCDwarfFiles();
  }

  const SmallVectorImpl<std::string> &getMCDwarfDirs(unsigned CUID = 0) {
    return getMCDwarfLineTable(CUID).getMCDwarfDirs();
  }

  unsigned getDwarfCompileUnitID() { return DwarfCompileUnitID; }

  void setDwarfCompileUnitID(unsigned CUIndex) { DwarfCompileUnitID = CUIndex; }

  /// Specifies the "root" file and directory of the compilation unit.
  /// These are "file 0" and "directory 0" in DWARF v5.
  void setMCLineTableRootFile(unsigned CUID, StringRef CompilationDir,
                              StringRef Filename,
                              const MD5::MD5Result *Checksum,
                              const StringRef *Source) {
    getMCDwarfLineTable(CUID).setRootFile(CompilationDir, Filename, Checksum,
                                          Source);
  }

  /// Reports whether MD5 checksum usage is consistent (all-or-none).
  bool isDwarfMD5UsageConsistent(unsigned CUID) const {
    return getMCDwarfLineTable(CUID).isMD5UsageConsistent();
  }

  /// Saves the information from the currently parsed dwarf .loc directive
  /// and sets DwarfLocSeen.  When the next instruction is assembled an entry
  /// in the line number table with this information and the address of the
  /// instruction will be created.
  void setCurrentDwarfLoc(unsigned FileNum, unsigned Line, unsigned Column,
                          unsigned Flags, unsigned Isa,
                          unsigned Discriminator) {
    CurrentDwarfLoc.setFileNum(FileNum);
    CurrentDwarfLoc.setLine(Line);
    CurrentDwarfLoc.setColumn(Column);
    CurrentDwarfLoc.setFlags(Flags);
    CurrentDwarfLoc.setIsa(Isa);
    CurrentDwarfLoc.setDiscriminator(Discriminator);
    DwarfLocSeen = true;
  }

  void clearDwarfLocSeen() { DwarfLocSeen = false; }

  bool getDwarfLocSeen() { return DwarfLocSeen; }
  const MCDwarfLoc &getCurrentDwarfLoc() { return CurrentDwarfLoc; }

  bool getGenDwarfForAssembly() { return GenDwarfForAssembly; }
  void setGenDwarfForAssembly(bool Value) { GenDwarfForAssembly = Value; }
  unsigned getGenDwarfFileNumber() { return GenDwarfFileNumber; }
  LLVM_ABI EmitDwarfUnwindType emitDwarfUnwindInfo() const;
  LLVM_ABI bool emitCompactUnwindNonCanonical() const;

  void setGenDwarfFileNumber(unsigned FileNumber) {
    GenDwarfFileNumber = FileNumber;
  }

  /// Specifies information about the "root file" for assembler clients
  /// (e.g., llvm-mc). Assumes compilation dir etc. have been set up.
  LLVM_ABI void setGenDwarfRootFile(StringRef FileName, StringRef Buffer);

  const SetVector<MCSection *> &getGenDwarfSectionSyms() {
    return SectionsForRanges;
  }

  bool addGenDwarfSection(MCSection *Sec) {
    return SectionsForRanges.insert(Sec);
  }

  LLVM_ABI void finalizeDwarfSections(MCStreamer &MCOS);

  ArrayRef<MCGenDwarfLabelEntry> getMCGenDwarfLabelEntries() const {
    return MCGenDwarfLabelEntries;
  }

  void addMCGenDwarfLabelEntry(const MCGenDwarfLabelEntry &E) {
    MCGenDwarfLabelEntries.push_back(E);
  }

  void setDwarfDebugFlags(StringRef S) { DwarfDebugFlags = S; }
  StringRef getDwarfDebugFlags() { return DwarfDebugFlags; }

  void setDwarfDebugProducer(StringRef S) { DwarfDebugProducer = S; }
  StringRef getDwarfDebugProducer() { return DwarfDebugProducer; }

  void setDwarfFormat(dwarf::DwarfFormat f) { DwarfFormat = f; }
  dwarf::DwarfFormat getDwarfFormat() const { return DwarfFormat; }

  void setDwarfVersion(uint16_t v) { DwarfVersion = v; }
  uint16_t getDwarfVersion() const { return DwarfVersion; }

  /// @}

  StringRef getSecureLogFile() { return SecureLogFile; }
  raw_fd_ostream *getSecureLog() { return SecureLog.get(); }

  void setSecureLog(std::unique_ptr<raw_fd_ostream> Value) {
    SecureLog = std::move(Value);
  }

  bool getSecureLogUsed() { return SecureLogUsed; }
  void setSecureLogUsed(bool Value) { SecureLogUsed = Value; }

  void *allocate(unsigned Size, unsigned Align = 8) {
    if (Concurrent)
      return allocateConcurrent(Size, Align);
    return Allocator.Allocate(Size, Align);
  }

  void deallocate(void *Ptr) {}

  /// Allocates a copy of the given string on the allocator managed by this
  /// context and returns the result.
  StringRef allocateString(StringRef s) {
    ConcurrentGuard Guard(*this);
    return StringSaver(Allocator).save(s);
  }

  bool hadError() { return HadError; }
  LLVM_ABI void diagnose(const SMDiagnostic &SMD);
  LLVM_ABI void reportError(SMLoc L, const Twine &Msg);
  LLVM_ABI void reportWarning(SMLoc L, const Twine &Msg);

  MCAsmMacro *lookupMacro(StringRef Name) {
    StringMap<MCAsmMacro>::iterator I = MacroMap.find(Name);
    return (I == MacroMap.end()) ? nullptr : &I->getValue();
  }

  void defineMacro(StringRef Name, MCAsmMacro Macro) {
    MacroMap.insert(std::make_pair(Name, std::move(Macro)));
  }

  void undefineMacro(StringRef Name) { MacroMap.erase(Name); }
};

} // end namespace llvm

// operator new and delete aren't allowed inside namespaces.
// The throw specifications are mandated by the standard.
/// Placement new for using the MCContext's allocator.
///
/// This placement form of operator new uses the MCContext's allocator for
/// obtaining memory. It is a non-throwing new, which means that it returns
/// null on error. (If that is what the allocator does. The current does, so if
/// this ever changes, this operator will have to be changed, too.)
/// Usage looks like this (assuming there's an MCContext 'Context' in scope):
/// \code
/// // Default alignment (8)
/// IntegerLiteral *Ex = new (Context) IntegerLiteral(arguments);
/// // Specific alignment
/// IntegerLiteral *Ex2 = new (Context, 4) IntegerLiteral(arguments);
/// \endcode
/// Please note that you cannot use delete on the pointer; it must be
/// deallocated using an explicit destructor call followed by
/// \c Context.Deallocate(Ptr).
///
/// \param Bytes The number of bytes to allocate. Calculated by the compiler.
/// \param C The MCContext that provides the allocator.
/// \param Alignment The alignment of the allocated memory (if the underlying
///                  allocator supports it).
/// \return The allocated memory. Could be NULL.
inline void *operator new(size_t Bytes, llvm::MCContext &C,
                          size_t Alignment = 8) noexcept {
  return C.allocate(Bytes, Alignment);
}
/// Placement delete companion to the new above.
///
/// This operator is just a companion to the new above. There is no way of
/// invoking it directly; see the new operator for more details. This operator
/// is called implicitly by the compiler if a placement new expression using
/// the MCContext throws in the object constructor.
inline void operator delete(void *Ptr, llvm::MCContext &C, size_t) noexcept {
  C.deallocate(Ptr);
}

/// This placement form of operator new[] uses the MCContext's allocator for
/// obtaining memory. It is a non-throwing new[], which means that it returns
/// null on error.
/// Usage looks like this (assuming there's an MCContext 'Context' in scope):
/// \code
/// // Default alignment (8)
/// char *data = new (Context) char[10];
/// // Specific alignment
/// char *data = new (Context, 4) char[10];
/// \endcode
/// Please note that you cannot use delete on the pointer; it must be
/// deallocated using an explicit destructor call followed by
/// \c Context.Deallocate(Ptr).
///
/// \param Bytes The number of bytes to allocate. Calculated by the compiler.
/// \param C The MCContext that provides the allocator.
/// \param Alignment The alignment of the allocated memory (if the underlying
///                  allocator supports it).
/// \return The allocated memory. Could be NULL.
inline void *operator new[](size_t Bytes, llvm::MCContext &C,
                            size_t Alignment = 8) noexcept {
  return C.allocate(Bytes, Alignment);
}

/// Placement delete[] companion to the new[] above.
///
/// This operator is just a companion to the new[] above. There is no way of
/// invoking it directly; see the new[] operator for more details. This operator
/// is called implicitly by the compiler if a placement new[] expression using
/// the MCContext throws in the object constructor.
inline void operator delete[](void *Ptr, llvm::MCContext &C) noexcept {
  C.deallocate(Ptr);
}

#endif // LLVM_MC_MCCONTEXT_H
