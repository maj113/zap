//===-LTO.h - LLVM Link Time Optimizer ------------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// This file declares the classes a linker uses to drive full (regular) LTO:
// every bitcode input is linked into one combined module, which is optimized
// and code generated, optionally split into parallel code generation tasks.
//
//===----------------------------------------------------------------------===//

#ifndef LLVM_LTO_LTO_H
#define LLVM_LTO_LTO_H

#include "llvm/ADT/DenseMap.h"
#include "llvm/ADT/DenseSet.h"
#include "llvm/Bitcode/BitcodeReader.h"
#include "llvm/IR/RuntimeLibcalls.h"
#include "llvm/LTO/Config.h"
#include "llvm/Object/IRSymtab.h"
#include "llvm/Object/ModuleSymbolTable.h"
#include "llvm/Support/Caching.h"
#include "llvm/Support/Compiler.h"
#include "llvm/Support/Error.h"
#include "llvm/Support/StringSaver.h"
#include <cstdint>
#include <map>
#include <memory>

namespace llvm {

class IRMover;
class LLVMContext;
class MemoryBufferRef;
class Module;
class TargetLibraryInfo;

namespace lto {

class LTO;
struct SymbolResolution;

/// An input file. This is a symbol table wrapper that only exposes the
/// information that an LTO client should need in order to do symbol resolution.
class InputFile {
public:
  struct Symbol;

private:
  // FIXME: Remove LTO class friendship once we have bitcode symbol tables.
  friend LTO;
  InputFile() = default;

  std::vector<BitcodeModule> Mods;
  SmallVector<char, 0> Strtab;
  std::vector<Symbol> Symbols;

  // [begin, end) for each module
  std::vector<std::pair<size_t, size_t>> ModuleSymIndices;

  StringRef TargetTriple, SourceFileName, COFFLinkerOpts;
  std::vector<StringRef> DependentLibraries;
  std::vector<std::pair<StringRef, Comdat::SelectionKind>> ComdatTable;

  MemoryBufferRef MbRef;
  StringRef ArchivePath;
  StringRef MemberName;

public:
  LLVM_ABI ~InputFile();

  /// Create an InputFile.
  LLVM_ABI static Expected<std::unique_ptr<InputFile>>
  create(MemoryBufferRef Object);

  /// The purpose of this struct is to only expose the symbol information that
  /// an LTO client should need in order to do symbol resolution.
  struct Symbol : irsymtab::Symbol {
    friend LTO;

  public:
    Symbol(const irsymtab::Symbol &S) : irsymtab::Symbol(S) {}

    using irsymtab::Symbol::isUndefined;
    using irsymtab::Symbol::isCommon;
    using irsymtab::Symbol::isWeak;
    using irsymtab::Symbol::isIndirect;
    using irsymtab::Symbol::getName;
    using irsymtab::Symbol::getIRName;
    using irsymtab::Symbol::getVisibility;
    using irsymtab::Symbol::canBeOmittedFromSymbolTable;
    using irsymtab::Symbol::isTLS;
    using irsymtab::Symbol::getComdatIndex;
    using irsymtab::Symbol::getCommonSize;
    using irsymtab::Symbol::getCommonAlignment;
    using irsymtab::Symbol::getCOFFWeakExternalFallback;
    using irsymtab::Symbol::getSectionName;
    using irsymtab::Symbol::isExecutable;
    using irsymtab::Symbol::isUsed;

    // Returns whether this symbol is a library call that LTO code generation
    // may emit references to. Such symbols must be considered external, as
    // removing them or modifying their interfaces would invalidate the code
    // generator's knowledge about them.
    LLVM_ABI bool isLibcall(const TargetLibraryInfo &TLI,
                            const RTLIB::RuntimeLibcallsInfo &Libcalls) const;
  };

  /// A range over the symbols in this InputFile.
  ArrayRef<Symbol> symbols() const { return Symbols; }

  /// Returns linker options specified in the input file.
  StringRef getCOFFLinkerOpts() const { return COFFLinkerOpts; }

  /// Returns dependent library specifiers from the input file.
  ArrayRef<StringRef> getDependentLibraries() const { return DependentLibraries; }

  /// Returns the path to the InputFile.
  LLVM_ABI StringRef getName() const;

  /// Returns the input file's target triple.
  StringRef getTargetTriple() const { return TargetTriple; }

  /// Returns the source file path specified at compile time.
  StringRef getSourceFileName() const { return SourceFileName; }

  // Returns a table with all the comdats used by this file.
  ArrayRef<std::pair<StringRef, Comdat::SelectionKind>> getComdatTable() const {
    return ComdatTable;
  }

  // Returns the only BitcodeModule from InputFile.
  LLVM_ABI BitcodeModule &getSingleBitcodeModule();
  // Returns the primary BitcodeModule from InputFile.
  LLVM_ABI BitcodeModule &getPrimaryBitcodeModule();
  // Returns the memory buffer reference for this input file.
  MemoryBufferRef getFileBuffer() const { return MbRef; }

  // Store an archive path and a member name.
  void setArchivePathAndName(StringRef Path, StringRef Name) {
    ArchivePath = Path;
    MemberName = Name;
  }
  StringRef getArchivePath() const { return ArchivePath; }
  StringRef getMemberName() const { return MemberName; }

private:
  ArrayRef<Symbol> module_symbols(unsigned I) const {
    const auto &Indices = ModuleSymIndices[I];
    return {Symbols.data() + Indices.first, Symbols.data() + Indices.second};
  }
};

/// This class implements a resolution-based interface to LLVM's LTO
/// functionality. It supports full (regular) LTO: every module is linked into a
/// single combined module that is optimized and code generated, optionally in
/// several parallel code generation partitions.
///
/// This class is intended to be used by a linker as follows:
/// - Use InputFile::create() to create an InputFile for each input file.
/// - Use InputFile::symbols() to iterate over the symbols, resolve them, and
///   pass each lto::InputFile with its symbol resolutions to add().
/// - Call getMaxTasks() to get an upper bound on the number of native object
///   files that LTO may add to the link.
/// - Call run(). It uses the supplied AddStream function to add up to
///   getMaxTasks() native object files to the link.
class LLVM_ABI LTO {
  friend InputFile;

public:
  /// Create an LTO object. The combined module is split into
  /// \p ParallelCodeGenParallelismLevel code generation tasks.
  LTO(Config Conf, unsigned ParallelCodeGenParallelismLevel = 1);
  ~LTO();

  /// Add an input file to the LTO link, using the provided symbol resolutions.
  /// The symbol resolutions must appear in the enumeration order given by
  /// InputFile::symbols().
  Error add(std::unique_ptr<InputFile> Obj, ArrayRef<SymbolResolution> Res);

  /// Set the list of functions implemented in bitcode that were not extracted
  /// from an archive. Such functions may not be referenced, as they have
  /// lost their opportunity to be defined.
  void setBitcodeLibFuncs(ArrayRef<StringRef> BitcodeLibFuncs);

  /// Returns an upper bound on the number of tasks that the client may expect.
  /// This may only be called after all IR object files have been added. For a
  /// full description of tasks see LTOBackend.h.
  unsigned getMaxTasks() const;

  /// Runs the LTO pipeline. This function calls the supplied AddStream
  /// function to add native object files to the link. The client receives at
  /// most one callback for each task identifier.
  Error run(AddStreamFn AddStream);

  /// Wait for cleanup work started by run() to finish. Full LTO has no
  /// asynchronous cleanup; this exists so linkers can sequence it uniformly.
  void waitForCleanup() {}

  /// Static method that returns a list of libcall symbols that can be generated
  /// by LTO but might not be visible from bitcode symbol table.
  static SmallVector<const char *> getRuntimeLibcallSymbols(const Triple &TT);

  /// Static method that returns a list of library function symbols that can be
  /// generated by LTO but might not be visible from bitcode symbol table.
  /// Unlike the runtime libcalls, the linker can report to the code generator
  /// which of these are actually available in the link, and the code generator
  /// can then only reference that set of symbols.
  static SmallVector<StringRef> getLibFuncSymbols(const Triple &TT,
                                                  llvm::StringSaver &Saver);

private:
  Config Conf;

  struct RegularLTOState {
    LLVM_ABI RegularLTOState(unsigned ParallelCodeGenParallelismLevel,
                             const Config &Conf);
    struct CommonResolution {
      uint64_t Size = 0;
      Align Alignment;
      /// Record if at least one instance of the common was marked as prevailing
      bool Prevailing = false;
    };
    std::map<std::string, CommonResolution> Commons;

    unsigned ParallelCodeGenParallelismLevel;
    LTOLLVMContext Ctx;
    std::unique_ptr<Module> CombinedModule;
    std::unique_ptr<IRMover> Mover;

    // A module that has been added to the link and is ready to be moved into
    // the combined module.
    struct AddedModule {
      std::unique_ptr<Module> M;
      std::vector<GlobalValue *> Keep;
    };
    // The added modules, linked in order by run() once liveness is known.
    std::vector<AddedModule> Pending;
    bool EmptyCombinedModule = true;
  } RegularLTO;

  // Link-time dead stripping: every definition of every added module with the
  // globals it references, keyed by GUID. run() marks what the preserved
  // symbols reach; the rest is not linked into the combined module.
  struct LiveGraph {
    struct Node {
      uint32_t FirstDef = UINT32_MAX;
      bool Live = false;
    };
    struct Def {
      uint32_t Next;
      uint32_t RefsBegin, RefsEnd;
      GlobalValue::LinkageTypes Linkage;
      bool Alias;
    };
    DenseMap<GlobalValue::GUID, uint32_t> Ids;
    std::vector<GlobalValue::GUID> Guids;
    std::vector<Node> Nodes;
    std::vector<Def> Defs;
    std::vector<uint32_t> Refs;
    bool Stripped = false;

    uint32_t node(GlobalValue::GUID GUID);
    Error addDefinitions(Module &M, const ModuleSymbolTable &SymTab);
    bool isLive(GlobalValue::GUID GUID) const;
  } Liveness;
  void computeLiveness();

  // The global resolution for a particular (mangled) symbol name. This is in
  // particular necessary to track whether each symbol can be internalized.
  // Because any input file may introduce a new reference, we cannot make any
  // final internalization decisions until all input files have been added and
  // the client has called run().
  struct GlobalResolution {
    /// The unmangled name of the global.
    std::string IRName;

    /// Keep track if the symbol is visible outside of the LTO unit (i.e. in a
    /// regular object, or used through llvm.used or as a libcall).
    bool VisibleOutsideLTOUnit = false;

    /// The symbol was exported dynamically, and therefore could be referenced
    /// by a shared library not visible to the linker.
    bool ExportDynamic = false;

    bool UnnamedAddr = true;

    /// True if module contains the prevailing definition.
    bool Prevailing = false;

    /// Returns true if module contains the prevailing definition and symbol is
    /// an IR symbol. For example when module-level inline asm block is used,
    /// symbol can be prevailing in module but have no IR name.
    bool isPrevailingIRSymbol() const { return Prevailing && !IRName.empty(); }

    /// True if the global may not be internalized: it is redefined by the
    /// linker, visible to a regular object, used, a libcall, or seen with two
    /// different IR names.
    bool External = false;

    GlobalValue::GUID getGUID() const {
      return GlobalValue::getGUIDAssumingExternalLinkage(
          GlobalValue::getGlobalIdentifier(
              IRName, GlobalValue::LinkageTypes::ExternalLinkage, ""));
    }
  };

  // GlobalResolutionSymbolSaver allocator.
  std::unique_ptr<llvm::BumpPtrAllocator> Alloc;

  // Symbol saver for global resolution map.
  std::unique_ptr<llvm::StringSaver> GlobalResolutionSymbolSaver;

  // Global mapping from mangled symbol names to resolutions.
  DenseMap<StringRef, GlobalResolution> GlobalResolutions;

  void addModuleToGlobalRes(ArrayRef<InputFile::Symbol> Syms,
                            ArrayRef<SymbolResolution> Res, const Triple &TT);

  // These functions take a range of symbol resolutions and consume the
  // resolutions used by a single input module. Functions return ranges refering
  // to the resolutions for the remaining modules in the InputFile.
  Expected<ArrayRef<SymbolResolution>>
  addModule(InputFile &Input, ArrayRef<SymbolResolution> InputRes,
            unsigned ModI, ArrayRef<SymbolResolution> Res);

  Expected<std::pair<RegularLTOState::AddedModule, ArrayRef<SymbolResolution>>>
  addRegularLTO(InputFile &Input, ArrayRef<SymbolResolution> InputRes,
                BitcodeModule BM, ArrayRef<InputFile::Symbol> Syms,
                ArrayRef<SymbolResolution> Res);
  Error linkRegularLTO(RegularLTOState::AddedModule &Mod);

  Error runRegularLTO(AddStreamFn AddStream);

  mutable bool CalledGetMaxTasks = false;

  // Identify symbols exported dynamically, and that therefore could be
  // referenced by a shared library not visible to the linker.
  DenseSet<GlobalValue::GUID> DynamicExportSymbols;

  // LibFuncs that were implemented in bitcode but were not extracted
  // from their libraries. Such functions cannot safely be called, since
  // they have lost their opportunity to be defined.
  SmallVector<StringRef> BitcodeLibFuncs;
};

/// The resolution for a symbol. The linker must provide a SymbolResolution for
/// each global symbol based on its internal resolution of that symbol.
struct SymbolResolution {
  SymbolResolution()
      : Prevailing(0), FinalDefinitionInLinkageUnit(0), VisibleToRegularObj(0),
        ExportDynamic(0), LinkerRedefined(0) {}

  /// The linker has chosen this definition of the symbol.
  unsigned Prevailing : 1;

  /// The definition of this symbol is unpreemptable at runtime and is known to
  /// be in this linkage unit.
  unsigned FinalDefinitionInLinkageUnit : 1;

  /// The definition of this symbol is visible outside of the LTO unit.
  unsigned VisibleToRegularObj : 1;

  /// The symbol was exported dynamically, and therefore could be referenced
  /// by a shared library not visible to the linker.
  unsigned ExportDynamic : 1;

  /// Linker redefined version of the symbol which appeared in -wrap or -defsym
  /// linker option.
  unsigned LinkerRedefined : 1;
};

} // namespace lto
} // namespace llvm

#endif
