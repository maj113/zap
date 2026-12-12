//===-LTO.cpp - LLVM Link Time Optimizer ---------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// This file implements functions and classes used to support LTO.
//
//===----------------------------------------------------------------------===//

#include "llvm/LTO/LTO.h"
#include "llvm/ADT/ArrayRef.h"
#include "llvm/ADT/SmallPtrSet.h"
#include "llvm/ADT/SmallSet.h"
#include "llvm/ADT/StringExtras.h"
#include "llvm/Analysis/IndirectCallPromotionAnalysis.h"
#include "llvm/Analysis/TargetLibraryInfo.h"
#include "llvm/Bitcode/BitcodeReader.h"
#include "llvm/IR/AutoUpgrade.h"
#include "llvm/IR/Constants.h"
#include "llvm/IR/GlobalAlias.h"
#include "llvm/IR/GlobalIFunc.h"
#include "llvm/IR/GlobalValue.h"
#include "llvm/IR/Instructions.h"
#include "llvm/IR/Metadata.h"
#include "llvm/IR/RuntimeLibcalls.h"
#include "llvm/LTO/LTOBackend.h"
#include "llvm/Linker/IRMover.h"
#include "llvm/Object/IRObjectFile.h"
#include "llvm/Object/ModuleSymbolTable.h"
#include "llvm/ProfileData/InstrProf.h"
#include "llvm/Support/CommandLine.h"
#include "llvm/Support/Error.h"
#include "llvm/Support/raw_ostream.h"
#include "llvm/Transforms/IPO/WholeProgramDevirt.h"

#include <set>

using namespace llvm;
using namespace lto;
using namespace object;

#define DEBUG_TYPE "lto"

namespace llvm {
/// Enable global value internalization in LTO.
cl::opt<bool> EnableLTOInternalization(
    "enable-lto-internalization", cl::init(true), cl::Hidden,
    cl::desc("Enable global value internalization in LTO"));
} // namespace llvm

// Requires a destructor for std::vector<InputModule>.
InputFile::~InputFile() = default;

Expected<std::unique_ptr<InputFile>> InputFile::create(MemoryBufferRef Object) {
  std::unique_ptr<InputFile> File(new InputFile);

  Expected<IRSymtabFile> FOrErr = readIRSymtab(Object);
  if (!FOrErr)
    return FOrErr.takeError();

  File->TargetTriple = FOrErr->TheReader.getTargetTriple();
  File->SourceFileName = FOrErr->TheReader.getSourceFileName();
  File->COFFLinkerOpts = FOrErr->TheReader.getCOFFLinkerOpts();
  File->DependentLibraries = FOrErr->TheReader.getDependentLibraries();
  File->ComdatTable = FOrErr->TheReader.getComdatTable();
  File->MbRef =
      Object; // Save a memory buffer reference to an input file object.

  for (unsigned I = 0; I != FOrErr->Mods.size(); ++I) {
    size_t Begin = File->Symbols.size();
    for (const irsymtab::Reader::SymbolRef &Sym :
         FOrErr->TheReader.module_symbols(I))
      // Skip symbols that are irrelevant to LTO. Note that this condition needs
      // to match the one in Skip() in LTO::addRegularLTO().
      if (Sym.isGlobal() && !Sym.isFormatSpecific())
        File->Symbols.push_back(Sym);
    File->ModuleSymIndices.push_back({Begin, File->Symbols.size()});
  }

  File->Mods = FOrErr->Mods;
  File->Strtab = std::move(FOrErr->Strtab);
  return std::move(File);
}

bool InputFile::Symbol::isLibcall(
    const TargetLibraryInfo &TLI,
    const RTLIB::RuntimeLibcallsInfo &Libcalls) const {
  if (TLI.has(TLI.getLibFunc(IRName)))
    return true;
  return Libcalls.getSupportedLibcallImpl(IRName) != RTLIB::Unsupported;
}

StringRef InputFile::getName() const {
  return Mods[0].getModuleIdentifier();
}

BitcodeModule &InputFile::getSingleBitcodeModule() {
  assert(Mods.size() == 1 && "Expect only one bitcode module");
  return Mods[0];
}

BitcodeModule &InputFile::getPrimaryBitcodeModule() { return Mods[0]; }

LTO::RegularLTOState::RegularLTOState(unsigned ParallelCodeGenParallelismLevel,
                                      const Config &Conf)
    : ParallelCodeGenParallelismLevel(ParallelCodeGenParallelismLevel),
      Ctx(Conf), CombinedModule(std::make_unique<Module>("ld-temp.o", Ctx)),
      Mover(std::make_unique<IRMover>(*CombinedModule)) {}

LTO::LTO(Config Conf, unsigned ParallelCodeGenParallelismLevel)
    : Conf(std::move(Conf)),
      RegularLTO(ParallelCodeGenParallelismLevel, this->Conf) {
  if (this->Conf.KeepSymbolNameCopies) {
    Alloc = std::make_unique<BumpPtrAllocator>();
    GlobalResolutionSymbolSaver = std::make_unique<llvm::StringSaver>(*Alloc);
  }
}

LTO::~LTO() = default;

// Add the symbols in the given module to the GlobalResolutions map.
void LTO::addModuleToGlobalRes(ArrayRef<InputFile::Symbol> Syms,
                               ArrayRef<SymbolResolution> Res,
                               const Triple &TT) {
  auto *ResI = Res.begin();
  auto *ResE = Res.end();
  (void)ResE;
  RTLIB::RuntimeLibcallsInfo Libcalls(TT);
  TargetLibraryInfoImpl TLII(TT);
  TargetLibraryInfo TLI(TLII);
  for (const InputFile::Symbol &Sym : Syms) {
    assert(ResI != ResE);
    SymbolResolution Res = *ResI++;

    StringRef SymbolName = Sym.getName();
    // Keep copies of symbols if the client of LTO says so.
    if (GlobalResolutionSymbolSaver && !GlobalResolutions.contains(SymbolName))
      SymbolName = GlobalResolutionSymbolSaver->save(SymbolName);

    auto &GlobalRes = GlobalResolutions[SymbolName];
    GlobalRes.UnnamedAddr &= Sym.isUnnamedAddr();
    if (Res.Prevailing) {
      assert(!GlobalRes.Prevailing &&
             "Multiple prevailing defs are not allowed");
      GlobalRes.Prevailing = true;
      GlobalRes.IRName = std::string(Sym.getIRName());
    } else if (!GlobalRes.Prevailing && GlobalRes.IRName.empty()) {
      // Sometimes it can be two copies of symbol in a module and prevailing
      // symbol can have no IR name. That might happen if symbol is defined in
      // module level inline asm block. In case we have multiple modules with
      // the same symbol we want to use IR name of the prevailing symbol.
      // Otherwise, if we haven't seen a prevailing symbol, set the name so that
      // we can later use it to check if there is any prevailing copy in IR.
      GlobalRes.IRName = std::string(Sym.getIRName());
    }

    // In rare occasion, the symbol used to initialize GlobalRes has a different
    // IRName from the inspected Symbol. This can happen on macOS + iOS, when a
    // symbol is referenced through its mangled name, say @"\01_symbol" while
    // the IRName is @symbol (the prefix underscore comes from MachO mangling).
    // In that case, we have the same actual Symbol that can get two different
    // GUID, leading to some invalid internalization. Workaround this by marking
    // the GlobalRes external.
    if (GlobalRes.IRName != Sym.getIRName()) {
      GlobalRes.External = true;
      GlobalRes.VisibleOutsideLTOUnit = true;
    }

    bool IsLibcall = Sym.isLibcall(TLI, Libcalls);

    // Mark the symbol external if we know it is re-defined by the linker with
    // -defsym or -wrap options, or used elsewhere, e.g. it is visible to a
    // regular object or is referenced from llvm.compiler.used/llvm.used.
    if (Res.LinkerRedefined || Res.VisibleToRegularObj || Sym.isUsed() ||
        IsLibcall)
      GlobalRes.External = true;

    GlobalRes.VisibleOutsideLTOUnit |=
        (Res.VisibleToRegularObj || Sym.isUsed() || IsLibcall);

    GlobalRes.ExportDynamic |= Res.ExportDynamic;
  }
}

static void writeToResolutionFile(raw_ostream &OS, InputFile *Input,
                                  ArrayRef<SymbolResolution> Res) {
  StringRef Path = Input->getName();
  OS << Path << '\n';
  auto ResI = Res.begin();
  for (const InputFile::Symbol &Sym : Input->symbols()) {
    assert(ResI != Res.end());
    SymbolResolution Res = *ResI++;

    OS << "-r=" << Path << ',' << Sym.getName() << ',';
    if (Res.Prevailing)
      OS << 'p';
    if (Res.FinalDefinitionInLinkageUnit)
      OS << 'l';
    if (Res.VisibleToRegularObj)
      OS << 'x';
    if (Res.LinkerRedefined)
      OS << 'r';
    OS << '\n';
  }
  OS.flush();
  assert(ResI == Res.end());
}

Error LTO::add(std::unique_ptr<InputFile> Input,
               ArrayRef<SymbolResolution> Res) {
  assert(!CalledGetMaxTasks);

  if (Conf.ResolutionFile)
    writeToResolutionFile(*Conf.ResolutionFile, Input.get(), Res);

  if (RegularLTO.CombinedModule->getTargetTriple().empty())
    RegularLTO.CombinedModule->setTargetTriple(
        Triple(Input->getTargetTriple()));

  ArrayRef<SymbolResolution> InputRes = Res;
  for (unsigned I = 0; I != Input->Mods.size(); ++I) {
    if (auto Err = addModule(*Input, InputRes, I, Res).moveInto(Res))
      return Err;
  }

  assert(Res.empty());
  return Error::success();
}

void LTO::setBitcodeLibFuncs(ArrayRef<StringRef> BitcodeLibFuncs) {
  assert(this->BitcodeLibFuncs.empty() &&
         "bitcode libfuncs were set twice; maybe accidentally clobbered?");
  this->BitcodeLibFuncs.append(BitcodeLibFuncs.begin(), BitcodeLibFuncs.end());
}

Expected<ArrayRef<SymbolResolution>>
LTO::addModule(InputFile &Input, ArrayRef<SymbolResolution> InputRes,
               unsigned ModI, ArrayRef<SymbolResolution> Res) {
  auto ModSyms = Input.module_symbols(ModI);
  addModuleToGlobalRes(ModSyms, Res, Triple(Input.getTargetTriple()));

  RegularLTO.EmptyCombinedModule = false;
  auto ModOrErr =
      addRegularLTO(Input, InputRes, Input.Mods[ModI], ModSyms, Res);
  if (!ModOrErr)
    return ModOrErr.takeError();
  RegularLTO.Pending.push_back(std::move(ModOrErr->first));
  return ModOrErr->second;
}

uint32_t LTO::LiveGraph::node(GlobalValue::GUID GUID) {
  auto [It, Inserted] = Ids.try_emplace(GUID, Nodes.size());
  if (Inserted) {
    Guids.push_back(GUID);
    Nodes.emplace_back();
  }
  return It->second;
}

bool LTO::LiveGraph::isLive(GlobalValue::GUID GUID) const {
  if (!Stripped)
    return true;
  auto It = Ids.find(GUID);
  if (It == Ids.end())
    return true;
  const Node &N = Nodes[It->second];
  return N.FirstDef == UINT32_MAX || N.Live;
}

// Records the definitions of M with what each references: for a function, the
// globals among the operands of the function (personality, prefix and prologue
// data) and its instructions, through constants, with direct callees (but
// intrinsics), !callees and !implicit.ref targets and the targets of indirect
// call and vtable value profiles; for a variable, the globals in its
// initializer; for an alias, its aliasee. llvm.used, llvm.compiler.used, the
// constructor, destructor and annotation lists, the resolvers of ifuncs and
// the locals defined by module asm are live roots. These are the edges and
// roots of the fork's module summaries, which dead stripping walked.
Error LTO::LiveGraph::addDefinitions(Module &M,
                                     const ModuleSymbolTable &SymTab) {
  auto Define = [&](const GlobalValue &GV) {
    Node &N = Nodes[node(GV.getGUIDOrFallback())];
    Defs.push_back({N.FirstDef, static_cast<uint32_t>(Refs.size()), 0,
                    GV.getLinkage(), isa<GlobalAlias>(GV)});
    N.FirstDef = Defs.size() - 1;
  };
  auto Ref = [&](GlobalValue::GUID GUID) { Refs.push_back(node(GUID)); };

  SmallPtrSet<const User *, 8> Visited;
  SmallVector<const User *, 32> Worklist;
  auto RefOperands = [&](const User *Cur) {
    if (Visited.insert(Cur).second)
      Worklist.push_back(Cur);
    while (!Worklist.empty()) {
      const User *U = Worklist.pop_back_val();
      const auto *CB = dyn_cast<CallBase>(U);
      for (const Use &OI : U->operands()) {
        const auto *Operand = dyn_cast<User>(OI);
        if (!Operand || isa<BlockAddress>(Operand))
          continue;
        if (const auto *GV = dyn_cast<GlobalValue>(Operand)) {
          // Callees are call edges, added by the caller below.
          if (CB && CB->isCallee(&OI))
            continue;
          if (const auto *GI = dyn_cast<GlobalIFunc>(GV);
              GI && GI->hasLocalLinkage())
            continue;
          Ref(GV->getGUIDOrFallback());
          continue;
        }
        if (Visited.insert(Operand).second)
          Worklist.push_back(Operand);
      }
    }
    if (const auto *I = dyn_cast<Instruction>(Cur)) {
      uint64_t TotalCount = 0;
      for (const InstrProfValueData &V : getValueProfDataFromInst(
               *I, IPVK_VTableTarget,
               getMaxNumVTableAnnotations(I->getContext()), TotalCount))
        Ref(V.Value);
    }
  };

  ICallPromotionAnalysis ICallAnalysis;
  for (Function &F : M) {
    if (F.isDeclaration())
      continue;
    if (Error Err = F.materialize())
      return Err;
    Define(F);
    Visited.clear();
    RefOperands(&F);
    if (F.hasMetadata(LLVMContext::MD_implicit_ref)) {
      SmallVector<MDNode *, 4> MDs;
      F.getMetadata(LLVMContext::MD_implicit_ref, MDs);
      for (MDNode *MD : MDs)
        for (const MDOperand &Op : MD->operands())
          if (auto *VAM = dyn_cast_or_null<ValueAsMetadata>(Op.get()))
            if (auto *GV = dyn_cast<GlobalValue>(VAM->getValue()))
              Ref(GV->getGUIDOrFallback());
    }
    for (const BasicBlock &BB : F) {
      for (const Instruction &I : BB) {
        RefOperands(&I);
        const auto *CB = dyn_cast<CallBase>(&I);
        if (!CB)
          continue;
        const auto *CI = dyn_cast<CallInst>(&I);
        const Value *CalledValue = CB->getCalledOperand();
        const Function *CalledFunction = CB->getCalledFunction();
        if (!CalledFunction) {
          CalledValue = CalledValue->stripPointerCasts();
          CalledFunction = dyn_cast<Function>(CalledValue);
        }
        if (const auto *GA = dyn_cast<GlobalAlias>(CalledValue))
          CalledFunction = dyn_cast<Function>(GA->getAliaseeObject());
        if (CalledFunction) {
          if (!CI || !CalledFunction->isIntrinsic())
            Ref(cast<GlobalValue>(CalledValue)->getGUIDOrFallback());
          continue;
        }
        if ((CI && CI->isInlineAsm()) || isa<Constant>(CalledValue))
          continue;
        if (MDNode *MD = I.getMetadata(LLVMContext::MD_callees))
          for (const MDOperand &Op : MD->operands())
            if (auto *Callee = mdconst::extract_or_null<Function>(Op))
              Ref(Callee->getGUIDOrFallback());
        uint64_t TotalCount;
        uint32_t NumCandidates;
        for (const InstrProfValueData &V :
             ICallAnalysis.getPromotionCandidatesForInstruction(
                 &I, TotalCount, NumCandidates))
          Ref(V.Value);
      }
    }
    Defs.back().RefsEnd = Refs.size();
  }

  for (GlobalVariable &V : M.globals()) {
    if (V.isDeclaration())
      continue;
    Define(V);
    Visited.clear();
    RefOperands(&V);
    Defs.back().RefsEnd = Refs.size();
    if (V.getName() == "llvm.used" || V.getName() == "llvm.compiler.used" ||
        V.getName() == "llvm.global_ctors" ||
        V.getName() == "llvm.global_dtors" ||
        V.getName() == "llvm.global.annotations")
      Nodes[node(V.getGUIDOrFallback())].Live = true;
  }

  for (GlobalAlias &A : M.aliases()) {
    const GlobalObject *Aliasee = A.getAliaseeObject();
    if (!Aliasee || isa<GlobalIFunc>(Aliasee))
      continue;
    Define(A);
    Ref(Aliasee->getGUIDOrFallback());
    Defs.back().RefsEnd = Refs.size();
  }

  for (const GlobalIFunc &I : M.ifuncs())
    I.applyAlongResolverPath([&](const GlobalValue &GV) {
      Nodes[node(GV.getGUIDOrFallback())].Live = true;
    });

  // A local defined by module asm and declared in IR is live, without edges.
  for (ModuleSymbolTable::Symbol Sym : SymTab.symbols()) {
    auto *AS = dyn_cast_if_present<ModuleSymbolTable::AsmSymbol *>(Sym);
    if (!AS || (AS->second & (object::BasicSymbolRef::SF_Weak |
                              object::BasicSymbolRef::SF_Global)))
      continue;
    if (GlobalValue *GV = M.getNamedValue(AS->first)) {
      Node &N = Nodes[node(GV->getGUIDOrFallback())];
      Defs.push_back({N.FirstDef, static_cast<uint32_t>(Refs.size()),
                      static_cast<uint32_t>(Refs.size()),
                      GlobalValue::InternalLinkage, false});
      N.FirstDef = Defs.size() - 1;
      N.Live = true;
    }
  }
  return Error::success();
}

// Marks what the preserved symbols (prevailing and visible outside the LTO
// unit) reach. A symbol whose prevailing copy is outside the LTO unit stays
// dead when reached by a reference, unless a copy here is available_externally,
// linkonce_odr or weak_odr; an aliasee is always live.
void LTO::computeLiveness() {
  DenseMap<GlobalValue::GUID, bool> Prevailing;
  bool AnyPreserved = false;
  for (auto &Res : GlobalResolutions) {
    if (Res.second.IRName.empty())
      continue;
    GlobalValue::GUID GUID = Res.second.getGUID();
    Prevailing[GUID] = Res.second.Prevailing;
    if (!Res.second.VisibleOutsideLTOUnit || !Res.second.Prevailing)
      continue;
    AnyPreserved = true;
    if (auto It = Liveness.Ids.find(GUID); It != Liveness.Ids.end())
      Liveness.Nodes[It->second].Live = true;
  }
  // Nothing preserved: keep everything.
  if (!AnyPreserved)
    return;

  std::vector<LiveGraph::Node> &Nodes = Liveness.Nodes;
  SmallVector<uint32_t, 128> Worklist;
  for (uint32_t Id = 0; Id != Nodes.size(); ++Id)
    if (Nodes[Id].Live && Nodes[Id].FirstDef != UINT32_MAX)
      Worklist.push_back(Id);

  auto Visit = [&](uint32_t Id, bool IsAliasee) {
    LiveGraph::Node &N = Nodes[Id];
    if (N.FirstDef == UINT32_MAX || N.Live)
      return;
    auto It = Prevailing.find(Liveness.Guids[Id]);
    if (It != Prevailing.end() && !It->second && !IsAliasee) {
      bool KeepAliveLinkage = false, Interposable = false;
      for (uint32_t D = N.FirstDef; D != UINT32_MAX; D = Liveness.Defs[D].Next) {
        GlobalValue::LinkageTypes L = Liveness.Defs[D].Linkage;
        if (L == GlobalValue::AvailableExternallyLinkage ||
            L == GlobalValue::WeakODRLinkage ||
            L == GlobalValue::LinkOnceODRLinkage)
          KeepAliveLinkage = true;
        else if (GlobalValue::isInterposableLinkage(L))
          Interposable = true;
      }
      if (!KeepAliveLinkage)
        return;
      if (Interposable)
        report_fatal_error("Interposable and available_externally/linkonce_odr/"
                           "weak_odr symbol");
    }
    N.Live = true;
    Worklist.push_back(Id);
  };
  while (!Worklist.empty()) {
    uint32_t Id = Worklist.pop_back_val();
    for (uint32_t D = Nodes[Id].FirstDef; D != UINT32_MAX;
         D = Liveness.Defs[D].Next) {
      const LiveGraph::Def &Def = Liveness.Defs[D];
      for (uint32_t R = Def.RefsBegin; R != Def.RefsEnd; ++R)
        Visit(Liveness.Refs[R], Def.Alias);
    }
  }
  Liveness.Stripped = true;
}

// Checks whether the given global value is in a non-prevailing comdat
// (comdat containing values the linker indicated were not prevailing,
// which we then dropped to available_externally), and if so, removes
// it from the comdat. This is called for all global values to ensure the
// comdat is empty rather than leaving an incomplete comdat. It is needed for
// regular LTO modules, in case we are in a mixed-LTO mode (both regular
// and thin LTO modules) compilation. Since the regular LTO module will be
// linked first in the final native link, we want to make sure the linker
// doesn't select any of these incomplete comdats that would be left
// in the regular LTO module without this cleanup.
static void
handleNonPrevailingComdat(GlobalValue &GV,
                          std::set<const Comdat *> &NonPrevailingComdats) {
  Comdat *C = GV.getComdat();
  if (!C)
    return;

  if (!NonPrevailingComdats.count(C))
    return;

  // Additionally need to drop all global values from the comdat to
  // available_externally, to satisfy the COMDAT requirement that all members
  // are discarded as a unit. The non-local linkage global values avoid
  // duplicate definition linker errors.
  GV.setLinkage(GlobalValue::AvailableExternallyLinkage);

  if (auto GO = dyn_cast<GlobalObject>(&GV))
    GO->setComdat(nullptr);
}

// Add a regular LTO object to the link.
// The resulting module needs to be linked into the combined LTO module with
// linkRegularLTO.
Expected<
    std::pair<LTO::RegularLTOState::AddedModule, ArrayRef<SymbolResolution>>>
LTO::addRegularLTO(InputFile &Input, ArrayRef<SymbolResolution> InputRes,
                   BitcodeModule BM, ArrayRef<InputFile::Symbol> Syms,
                   ArrayRef<SymbolResolution> Res) {
  RegularLTOState::AddedModule Mod;
  Expected<std::unique_ptr<Module>> MOrErr =
      BM.getLazyModule(RegularLTO.Ctx, /*ShouldLazyLoadMetadata*/ true,
                       /*IsImporting*/ false);
  if (!MOrErr)
    return MOrErr.takeError();
  Module &M = **MOrErr;
  Mod.M = std::move(*MOrErr);

  if (Error Err = M.materializeMetadata())
    return std::move(Err);

  if (NamedMDNode *AliasesMD = M.getNamedMetadata("aliases")) {
    // Delete aliases entries for non-prevailing symbols of this input file.
    DenseSet<StringRef> Prevailing;
    for (auto [I, R] : zip(Input.symbols(), InputRes))
      if (R.Prevailing && !I.getIRName().empty())
        Prevailing.insert(I.getIRName());
    std::vector<MDNode *> AliasGroups;
    for (MDNode *AliasGroup : AliasesMD->operands()) {
      std::vector<Metadata *> Aliases;
      for (Metadata *Alias : AliasGroup->operands()) {
        if (isa<MDString>(Alias) &&
            Prevailing.count(cast<MDString>(Alias)->getString()))
          Aliases.push_back(Alias);
      }
      if (Aliases.size() > 1)
        AliasGroups.push_back(MDTuple::get(RegularLTO.Ctx, Aliases));
    }
    AliasesMD->clearOperands();
    for (MDNode *G : AliasGroups)
      AliasesMD->addOperand(G);
  }

  UpgradeDebugInfo(M);

  ModuleSymbolTable SymTab;
  SymTab.addModule(&M);
  if (Error Err = Liveness.addDefinitions(M, SymTab))
    return std::move(Err);

  for (GlobalVariable &GV : M.globals())
    if (GV.hasAppendingLinkage())
      Mod.Keep.push_back(&GV);

  DenseSet<GlobalObject *> AliasedGlobals;
  for (auto &GA : M.aliases())
    if (GlobalObject *GO = GA.getAliaseeObject())
      AliasedGlobals.insert(GO);

  // In this function we need IR GlobalValues matching the symbols in Syms
  // (which is not backed by a module), so we need to enumerate them in the same
  // order. The symbol enumeration order of a ModuleSymbolTable intentionally
  // matches the order of an irsymtab, but when we read the irsymtab in
  // InputFile::create we omit some symbols that are irrelevant to LTO. The
  // Skip() function skips the same symbols from the module as InputFile does
  // from the symbol table.
  auto MsymI = SymTab.symbols().begin(), MsymE = SymTab.symbols().end();
  auto Skip = [&]() {
    while (MsymI != MsymE) {
      auto Flags = SymTab.getSymbolFlags(*MsymI);
      if ((Flags & object::BasicSymbolRef::SF_Global) &&
          !(Flags & object::BasicSymbolRef::SF_FormatSpecific))
        return;
      ++MsymI;
    }
  };
  Skip();

  std::set<const Comdat *> NonPrevailingComdats;
  SmallSet<StringRef, 2> NonPrevailingAsmSymbols;
  for (const InputFile::Symbol &Sym : Syms) {
    assert(!Res.empty());
    const SymbolResolution &R = Res.consume_front();

    assert(MsymI != MsymE);
    ModuleSymbolTable::Symbol Msym = *MsymI++;
    Skip();

    if (GlobalValue *GV = dyn_cast_if_present<GlobalValue *>(Msym)) {
      if (R.Prevailing) {
        if (Sym.isUndefined())
          continue;
        Mod.Keep.push_back(GV);
        // For symbols re-defined with linker -wrap and -defsym options,
        // set the linkage to weak to inhibit IPO. The linkage will be
        // restored by the linker.
        if (R.LinkerRedefined)
          GV->setLinkage(GlobalValue::WeakAnyLinkage);

        GlobalValue::LinkageTypes OriginalLinkage = GV->getLinkage();
        if (GlobalValue::isLinkOnceLinkage(OriginalLinkage))
          GV->setLinkage(GlobalValue::getWeakLinkage(
              GlobalValue::isLinkOnceODRLinkage(OriginalLinkage)));
      } else if (isa<GlobalObject>(GV) &&
                 (GV->hasLinkOnceODRLinkage() || GV->hasWeakODRLinkage() ||
                  GV->hasAvailableExternallyLinkage()) &&
                 !AliasedGlobals.count(cast<GlobalObject>(GV))) {
        // Any of the above three types of linkage indicates that the
        // chosen prevailing symbol will have the same semantics as this copy of
        // the symbol, so we may be able to link it with available_externally
        // linkage. We will decide later whether to do that when we link this
        // module (in linkRegularLTO), based on whether it is undefined.
        Mod.Keep.push_back(GV);
        GV->setLinkage(GlobalValue::AvailableExternallyLinkage);
        if (GV->hasComdat())
          NonPrevailingComdats.insert(GV->getComdat());
        cast<GlobalObject>(GV)->setComdat(nullptr);
      }

      // Set the 'local' flag based on the linker resolution for this symbol.
      if (R.FinalDefinitionInLinkageUnit) {
        GV->setDSOLocal(true);
        if (GV->hasDLLImportStorageClass())
          GV->setDLLStorageClass(GlobalValue::DLLStorageClassTypes::
                                 DefaultStorageClass);
      }
    } else if (auto *AS =
                   dyn_cast_if_present<ModuleSymbolTable::AsmSymbol *>(Msym)) {
      // Collect non-prevailing symbols.
      if (!R.Prevailing)
        NonPrevailingAsmSymbols.insert(AS->first);
    } else {
      llvm_unreachable("unknown symbol type");
    }

    // Common resolution: collect the maximum size/alignment over all commons.
    // We also record if we see an instance of a common as prevailing, so that
    // if none is prevailing we can ignore it later.
    if (Sym.isCommon()) {
      // FIXME: We should figure out what to do about commons defined by asm.
      // For now they aren't reported correctly by ModuleSymbolTable.
      auto &CommonRes = RegularLTO.Commons[std::string(Sym.getIRName())];
      CommonRes.Size = std::max(CommonRes.Size, Sym.getCommonSize());
      if (uint32_t SymAlignValue = Sym.getCommonAlignment()) {
        CommonRes.Alignment =
            std::max(Align(SymAlignValue), CommonRes.Alignment);
      }
      CommonRes.Prevailing |= R.Prevailing;
    }
  }

  if (!M.getComdatSymbolTable().empty())
    for (GlobalValue &GV : M.global_values())
      handleNonPrevailingComdat(GV, NonPrevailingComdats);

  // Prepend ".lto_discard <sym>, <sym>*" directive to each module inline asm
  // block.
  if (M.hasModuleInlineAsm()) {
    std::string NewIA = ".lto_discard";
    if (!NonPrevailingAsmSymbols.empty()) {
      // Don't dicard a symbol if there is a live .symver for it.
      ModuleSymbolTable::CollectAsmSymvers(
          M, [&](StringRef Name, StringRef Alias) {
            if (!NonPrevailingAsmSymbols.count(Alias))
              NonPrevailingAsmSymbols.erase(Name);
          });
      NewIA += " " + llvm::join(NonPrevailingAsmSymbols, ", ");
    }
    NewIA += "\n";
    M.prependModuleInlineAsm({NewIA, M.getModuleInlineAsm().front().Props});
  }

  assert(MsymI == MsymE);
  return std::make_pair(std::move(Mod), Res);
}

Error LTO::linkRegularLTO(RegularLTOState::AddedModule &Mod) {
  std::vector<GlobalValue *> Keep;
  for (GlobalValue *GV : Mod.Keep) {
    if (!Liveness.isLive(GV->getGUIDOrFallback()))
      continue;
    if (!GV->hasAvailableExternallyLinkage()) {
      Keep.push_back(GV);
      continue;
    }

    // Only link available_externally definitions if we don't already have a
    // definition.
    GlobalValue *CombinedGV =
        RegularLTO.CombinedModule->getNamedValue(GV->getName());
    if (CombinedGV && !CombinedGV->isDeclaration())
      continue;

    Keep.push_back(GV);
  }

  return RegularLTO.Mover->move(std::move(Mod.M), Keep, nullptr,
                                /* IsPerformingImport */ false);
}

unsigned LTO::getMaxTasks() const {
  CalledGetMaxTasks = true;
  return RegularLTO.ParallelCodeGenParallelismLevel;
}

Error LTO::run(AddStreamFn AddStream) {
  for (auto &Res : GlobalResolutions) {
    // Normally resolution have IR name of symbol. We can do nothing here
    // otherwise. See comments in GlobalResolution struct for more details.
    if (Res.second.IRName.empty())
      continue;
    if (Res.second.ExportDynamic)
      DynamicExportSymbols.insert(Res.second.getGUID());
  }

  computeLiveness();
  for (RegularLTOState::AddedModule &Mod : RegularLTO.Pending)
    if (Error Err = linkRegularLTO(Mod))
      return Err;
  RegularLTO.Pending.clear();
  return runRegularLTO(AddStream);
}

Error LTO::runRegularLTO(AddStreamFn AddStream) {
  // Make sure commons have the right size/alignment: we kept the largest from
  // all the prevailing when adding the inputs, and we apply it here.
  const DataLayout &DL = RegularLTO.CombinedModule->getDataLayout();
  for (auto &I : RegularLTO.Commons) {
    if (!I.second.Prevailing)
      // Don't do anything if no instance of this common was prevailing.
      continue;
    GlobalVariable *OldGV = RegularLTO.CombinedModule->getNamedGlobal(I.first);
    if (OldGV && OldGV->getGlobalSize(DL) == I.second.Size) {
      // Don't create a new global if the type is already correct, just make
      // sure the alignment is correct.
      OldGV->setAlignment(I.second.Alignment);
      continue;
    }
    ArrayType *Ty =
        ArrayType::get(Type::getInt8Ty(RegularLTO.Ctx), I.second.Size);
    auto *GV = new GlobalVariable(*RegularLTO.CombinedModule, Ty, false,
                                  GlobalValue::CommonLinkage,
                                  ConstantAggregateZero::get(Ty), "");
    GV->setAlignment(I.second.Alignment);
    if (OldGV) {
      OldGV->replaceAllUsesWith(GV);
      GV->takeName(OldGV);
      OldGV->eraseFromParent();
    } else {
      GV->setName(I.first);
    }
  }

  bool WholeProgramVisibilityEnabledInLTO =
      Conf.HasWholeProgramVisibility &&
      // If validation is enabled, upgrade visibility only when all vtables
      // have typeinfos.
      (!Conf.ValidateAllVtablesHaveTypeInfos || Conf.AllVtablesHaveTypeInfos);

  // This returns true when the name is local or not defined. Locals are
  // expected to be handled separately.
  auto IsVisibleToRegularObj = [&](StringRef name) {
    auto It = GlobalResolutions.find(name);
    return (It == GlobalResolutions.end() ||
            It->second.VisibleOutsideLTOUnit || !It->second.Prevailing);
  };

  // If allowed, upgrade public vcall visibility metadata to linkage unit
  // visibility before whole program devirtualization in the optimizer.
  updateVCallVisibilityInModule(
      *RegularLTO.CombinedModule, WholeProgramVisibilityEnabledInLTO,
      DynamicExportSymbols, Conf.ValidateAllVtablesHaveTypeInfos,
      IsVisibleToRegularObj);
  updatePublicTypeTestCalls(*RegularLTO.CombinedModule,
                            WholeProgramVisibilityEnabledInLTO);

  if (Conf.PreOptModuleHook &&
      !Conf.PreOptModuleHook(0, *RegularLTO.CombinedModule))
    return Error::success();

  for (const auto &R : GlobalResolutions) {
    GlobalValue *GV =
        RegularLTO.CombinedModule->getNamedValue(R.second.IRName);
    if (!R.second.isPrevailingIRSymbol())
      continue;

    // Skip declarations, which are not allowed to have internal linkage.
    if (!GV || GV->hasLocalLinkage() || GV->isDeclaration())
      continue;

    GV->setUnnamedAddr(R.second.UnnamedAddr ? GlobalValue::UnnamedAddr::Global
                                            : GlobalValue::UnnamedAddr::None);
    if (EnableLTOInternalization && !R.second.External)
      GV->setLinkage(GlobalValue::InternalLinkage);
  }

  if (Conf.PostInternalizeModuleHook &&
      !Conf.PostInternalizeModuleHook(0, *RegularLTO.CombinedModule))
    return Error::success();

  if (!RegularLTO.EmptyCombinedModule || Conf.AlwaysEmitRegularLTOObj) {
    if (Error Err = backend(
            Conf, AddStream, RegularLTO.ParallelCodeGenParallelismLevel,
            *RegularLTO.CombinedModule, BitcodeLibFuncs))
      return Err;
  }

  return Error::success();
}

SmallVector<const char *> LTO::getRuntimeLibcallSymbols(const Triple &TT) {
  RTLIB::RuntimeLibcallsInfo Libcalls(TT);
  SmallVector<const char *> LibcallSymbols;
  LibcallSymbols.reserve(Libcalls.getNumAvailableLibcallImpls());

  for (RTLIB::LibcallImpl Impl : RTLIB::libcall_impls()) {
    if (Libcalls.isAvailable(Impl))
      LibcallSymbols.push_back(Libcalls.getLibcallImplName(Impl).data());
  }

  return LibcallSymbols;
}

SmallVector<StringRef> LTO::getLibFuncSymbols(const Triple &TT,
                                              StringSaver &Saver) {
  auto TLII = std::make_unique<TargetLibraryInfoImpl>(TT);
  TargetLibraryInfo TLI(*TLII);
  SmallVector<StringRef> LibFuncSymbols;
  LibFuncSymbols.reserve(LibFunc::NumLibFuncs);
  for (unsigned I = LibFunc::Begin_LibFunc; I != LibFunc::End_LibFunc; ++I) {
    LibFunc F = static_cast<LibFunc>(I);
    if (TLI.has(F))
      LibFuncSymbols.push_back(Saver.save(TLI.getName(F)).data());
  }
  return LibFuncSymbols;
}
