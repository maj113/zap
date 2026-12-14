//===--- Builtins.cpp - Builtin function implementation -------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
//  This file implements various things for builtin functions.
//
//===----------------------------------------------------------------------===//

#include "clang/Basic/Builtins.h"
#include "BuiltinTargetFeatures.h"
#include "clang/Basic/CharInfo.h"
#include "clang/Basic/IdentifierTable.h"
#include "clang/Basic/LangOptions.h"
#include "clang/Basic/TargetInfo.h"
#include "llvm/ADT/SmallString.h"
#include "llvm/ADT/StringMap.h"
#include "llvm/ADT/StringRef.h"
#include "llvm/Support/Arena.h"
#include "llvm/Support/Job.h"
#include <cstring>
using namespace clang;

const char *HeaderDesc::getName() const {
  switch (ID) {
#define HEADER(ID, NAME)                                                       \
  case ID:                                                                     \
    return NAME;
#include "clang/Basic/BuiltinHeaders.def"
#undef HEADER
  };
  llvm_unreachable("Unknown HeaderDesc::HeaderID enum");
}

static constexpr unsigned NumBuiltins = Builtin::FirstTSBuiltin;

#define GET_BUILTIN_STR_TABLE
#include "clang/Basic/Builtins.inc"
#undef GET_BUILTIN_STR_TABLE

static constexpr Builtin::Info BuiltinInfos[] = {
    Builtin::Info{}, // No-builtin info entry.
#define GET_BUILTIN_INFOS
#include "clang/Basic/Builtins.inc"
#undef GET_BUILTIN_INFOS
};
static_assert(std::size(BuiltinInfos) == NumBuiltins);

std::pair<const Builtin::InfosShard &, const Builtin::Info &>
Builtin::Context::getShardAndInfo(unsigned ID) const {
  assert((ID < (Builtin::FirstTSBuiltin + NumTargetBuiltins)) &&
         "Invalid builtin ID!");

  ArrayRef<InfosShard> Shards = BuiltinShards;
  if (ID >= Builtin::FirstTSBuiltin) {
    Shards = TargetShards;
    ID -= Builtin::FirstTSBuiltin;
  }

  // Loop over the shards to find the one matching this ID. We don't expect to
  // have many shards and so its better to search linearly than with a binary
  // search.
  for (const auto &Shard : Shards) {
    if (ID < Shard.Infos.size()) {
      return {Shard, Shard.Infos[ID]};
    }

    ID -= Shard.Infos.size();
  }
  llvm_unreachable("Invalid target builtin shard structure!");
}

/// Return a non-owning StringRef of the builtin's name, reconstructed into Buf.
static StringRef getBuiltinNameInto(const Builtin::InfosShard &Shard,
                                    const Builtin::Info &BuiltinInfo,
                                    SmallVectorImpl<char> &Buf) {
  StringRef Name = (*Shard.Strings)[BuiltinInfo.Offsets.Name];
  if (Shard.NamePrefix.empty())
    return Name;
  Buf.assign(Shard.NamePrefix.begin(), Shard.NamePrefix.end());
  Buf.append(Name.begin(), Name.end());
  return StringRef(Buf.data(), Buf.size());
}

SmallString<64>
Builtin::Info::getName(const Builtin::InfosShard &Shard) const {
  SmallString<64> Result(Shard.NamePrefix);
  Result += (*Shard.Strings)[Offsets.Name];
  return Result;
}

/// Return the identifier name for the specified builtin,
/// e.g. "__builtin_abs".
SmallString<64> Builtin::Context::getName(unsigned ID) const {
  const auto &[Shard, I] = getShardAndInfo(ID);
  return I.getName(Shard);
}

SmallString<64> Builtin::Context::getQuotedName(unsigned ID) const {
  const auto &[Shard, I] = getShardAndInfo(ID);
  SmallString<64> Result("'");
  Result += Shard.NamePrefix;
  Result += (*Shard.Strings)[I.Offsets.Name];
  Result += '\'';
  return Result;
}

const char *Builtin::Context::getTypeString(unsigned ID) const {
  const auto &[Shard, I] = getShardAndInfo(ID);
  return (*Shard.Strings)[I.Offsets.Type].data();
}

const char *Builtin::Context::getAttributesString(unsigned ID) const {
  const auto &[Shard, I] = getShardAndInfo(ID);
  return (*Shard.Strings)[I.Offsets.Attributes].data();
}

const char *Builtin::Context::getRequiredFeatures(unsigned ID) const {
  const auto &[Shard, I] = getShardAndInfo(ID);
  return (*Shard.Strings)[I.Offsets.Features].data();
}

Builtin::Context::Context() : BuiltinShards{{&BuiltinStrings, BuiltinInfos}} {}

void Builtin::Context::InitializeTarget(const TargetInfo &Target) {
  assert(TargetShards.empty() && "Already initialized target?");
  assert(NumTargetBuiltins == 0 && "Already initialized target?");
  TargetShards = Target.getTargetBuiltins();
  for (const auto &Shard : TargetShards)
    NumTargetBuiltins += Shard.Infos.size();
}

bool Builtin::Context::isBuiltinFunc(llvm::StringRef FuncName) {
  bool InStdNamespace = FuncName.consume_front("std-");
  for (const auto &Shard : {InfosShard{&BuiltinStrings, BuiltinInfos}})
    if (llvm::StringRef FuncNameSuffix = FuncName;
        FuncNameSuffix.consume_front(Shard.NamePrefix))
      for (const auto &I : Shard.Infos)
        if (const char *Name = Shard.Strings->getCString(I.Offsets.Name);
            !strncmp(Name, FuncNameSuffix.data(), FuncNameSuffix.size()) &&
            !Name[FuncNameSuffix.size()] &&
            (bool)strchr((*Shard.Strings)[I.Offsets.Attributes].data(), 'z') ==
                InStdNamespace)
          return strchr((*Shard.Strings)[I.Offsets.Attributes].data(), 'f') !=
                 nullptr;

  return false;
}

/// Is this builtin supported according to the given language options?
static bool builtinIsSupported(const llvm::StringTable &Strings,
                               const Builtin::Info &BuiltinInfo,
                               const LangOptions &LangOpts) {
  auto AttributesStr = Strings[BuiltinInfo.Offsets.Attributes];

  /* Builtins Unsupported */
  if (LangOpts.NoBuiltin && strchr(AttributesStr.data(), 'f') != nullptr)
    return false;
  /* CorBuiltins Unsupported */
  if (!LangOpts.Coroutines && (BuiltinInfo.Langs & COR_LANG))
    return false;
  /* MathBuiltins Unsupported */
  if (LangOpts.NoMathBuiltin && BuiltinInfo.Header.ID == HeaderDesc::MATH_H)
    return false;
  /* GnuMode Unsupported */
  if (!LangOpts.GNUMode && (BuiltinInfo.Langs & GNU_LANG))
    return false;
  /* MSMode Unsupported */
  if (!LangOpts.MicrosoftExt && (BuiltinInfo.Langs & MS_LANG))
    return false;
  /* CPlusPlus Unsupported */
  if (!LangOpts.CPlusPlus && BuiltinInfo.Langs == CXX_LANG)
    return false;
  /* consteval Unsupported */
  if (!LangOpts.CPlusPlus20 && strchr(AttributesStr.data(), 'G') != nullptr)
    return false;
  /* C23 unsupported */
  if (!LangOpts.C23 && BuiltinInfo.Langs == C23_LANG)
    return false;
  /* C2y unsupported */
  if (!LangOpts.C2y && BuiltinInfo.Langs == C2Y_LANG)
    return false;
  /* Reflection unsupported */
  if (!LangOpts.Reflection && (BuiltinInfo.Langs & REFLECTION_LANG))
    return false;
  return true;
}

static bool isBuiltinConstForTriple(unsigned BuiltinID, llvm::Triple Trip) {
  // There's a special case with the fma builtins where they are always const
  // if the target environment is GNU or the target is OS is Windows and we're
  // targeting the MSVCRT.dll environment.
  // FIXME: This list can be become outdated. Need to find a way to get it some
  // other way.
  switch (BuiltinID) {
  case Builtin::BI__builtin_fma:
  case Builtin::BI__builtin_fmaf:
  case Builtin::BI__builtin_fmal:
  case Builtin::BI__builtin_fmaf16:
  case Builtin::BIfma:
  case Builtin::BIfmaf:
  case Builtin::BIfmal: {
    if (Trip.isGNUEnvironment() || Trip.isWindowsMSVCEnvironment())
      return true;
    break;
  }
  default:
    break;
  }

  return false;
}

bool Builtin::Context::shouldGenerateFPMathIntrinsic(
    unsigned BuiltinID, llvm::Triple Trip, std::optional<bool> ErrnoOverwritten,
    bool MathErrnoEnabled, bool HasOptNoneAttr,
    bool IsOptimizationEnabled) const {

  // True if we are compiling at -O2 and errno has been disabled
  // using the '#pragma float_control(precise, off)', and
  // attribute opt-none hasn't been seen.
  bool ErrnoOverridenToFalseWithOpt = ErrnoOverwritten.has_value() &&
                                      !ErrnoOverwritten.value() &&
                                      !HasOptNoneAttr && IsOptimizationEnabled;

  // There are LLVM math intrinsics/instructions corresponding to math library
  // functions except the LLVM op will never set errno while the math library
  // might. Also, math builtins have the same semantics as their math library
  // twins. Thus, we can transform math library and builtin calls to their
  // LLVM counterparts if the call is marked 'const' (known to never set errno).
  // In case FP exceptions are enabled, the experimental versions of the
  // intrinsics model those.
  bool ConstAlways =
      isConst(BuiltinID) || isBuiltinConstForTriple(BuiltinID, Trip);

  bool ConstWithoutErrnoAndExceptions =
      isConstWithoutErrnoAndExceptions(BuiltinID);
  bool ConstWithoutExceptions = isConstWithoutExceptions(BuiltinID);

  // ConstAttr is enabled in fast-math mode. In fast-math mode, math-errno is
  // disabled.
  // Math intrinsics are generated only when math-errno is disabled. Any pragmas
  // or attributes that affect math-errno should prevent or allow math
  // intrinsics to be generated. Intrinsics are generated:
  //   1- In fast math mode, unless math-errno is overriden
  //      via '#pragma float_control(precise, on)', or via an
  //      'attribute__((optnone))'.
  //   2- If math-errno was enabled on command line but overriden
  //      to false via '#pragma float_control(precise, off))' and
  //      'attribute__((optnone))' hasn't been used.
  //   3- If we are compiling with optimization and errno has been disabled
  //      via '#pragma float_control(precise, off)', and
  //      'attribute__((optnone))' hasn't been used.

  bool ConstWithoutErrnoOrExceptions =
      ConstWithoutErrnoAndExceptions || ConstWithoutExceptions;
  bool GenerateIntrinsics =
      (ConstAlways && !HasOptNoneAttr) ||
      (!MathErrnoEnabled &&
       !(ErrnoOverwritten.has_value() && ErrnoOverwritten.value()) &&
       !HasOptNoneAttr);
  if (!GenerateIntrinsics) {
    GenerateIntrinsics =
        ConstWithoutErrnoOrExceptions && !ConstWithoutErrnoAndExceptions;
    if (!GenerateIntrinsics)
      GenerateIntrinsics =
          ConstWithoutErrnoOrExceptions &&
          (!MathErrnoEnabled &&
           !(ErrnoOverwritten.has_value() && ErrnoOverwritten.value()) &&
           !HasOptNoneAttr);
    if (!GenerateIntrinsics)
      GenerateIntrinsics =
          ConstWithoutErrnoOrExceptions && ErrnoOverridenToFalseWithOpt;
  }

  return GenerateIntrinsics;
}

namespace {
/// A shard's builtin names (prefix and name, one after another) and their
/// hashes (StringMapImpl::hash).
struct ShardNames {
  const Builtin::Info *Infos = nullptr; // The shard's table and prefix: the
  size_t NumInfos = 0;                  // key.
  const char *Prefix = nullptr;
  const char *Text = nullptr;
  const uint32_t *Ends = nullptr; // Where each name ends in Text.
  const uint32_t *Hashes = nullptr;

  StringRef name(size_t I) const {
    uint32_t Begin = I ? Ends[I - 1] : 0;
    return StringRef(Text + Begin, Ends[I] - Begin);
  }
};
} // namespace

/// In a compile worker (llvm/Support/Job.h), the names and hashes of Shard's
/// builtins, which the worker computes once: the shards are the targets'
/// static tables. Null in a process without a job context.
static const ShardNames *workerShardNames(const Builtin::InfosShard &Shard) {
  if (!llvm::sys::currentJob())
    return nullptr;
  constexpr unsigned MaxShards = 64;
  static ShardNames Known[MaxShards];
  static unsigned NumKnown;
  static llvm::Arena Storage(size_t(256) << 20);
  for (unsigned K = 0; K != NumKnown; ++K)
    if (Known[K].Infos == Shard.Infos.data() &&
        Known[K].NumInfos == Shard.Infos.size() &&
        Known[K].Prefix == Shard.NamePrefix.data())
      return &Known[K];
  if (NumKnown == MaxShards)
    return nullptr;

  size_t N = Shard.Infos.size(), Bytes = 0;
  for (const Builtin::Info &I : Shard.Infos)
    Bytes += Shard.NamePrefix.size() +
             strlen(Shard.Strings->getCString(I.Offsets.Name));
  char *Text = static_cast<char *>(Storage.allocate(Bytes + 1, 1));
  auto *Ends = static_cast<uint32_t *>(
      Storage.allocate(sizeof(uint32_t) * (N + 1), alignof(uint32_t)));
  auto *Hashes = static_cast<uint32_t *>(
      Storage.allocate(sizeof(uint32_t) * (N + 1), alignof(uint32_t)));
  uint32_t At = 0;
  for (size_t K = 0; K != N; ++K) {
    uint32_t Begin = At;
    memcpy(Text + At, Shard.NamePrefix.data(), Shard.NamePrefix.size());
    At += Shard.NamePrefix.size();
    const char *Name =
        Shard.Strings->getCString(Shard.Infos[K].Offsets.Name);
    size_t Length = strlen(Name);
    memcpy(Text + At, Name, Length);
    At += Length;
    Ends[K] = At;
    Hashes[K] =
        llvm::StringMapImpl::hash(StringRef(Text + Begin, At - Begin));
  }
  ShardNames &Names = Known[NumKnown++];
  Names.Infos = Shard.Infos.data();
  Names.NumInfos = N;
  Names.Prefix = Shard.NamePrefix.data();
  Names.Text = Text;
  Names.Ends = Ends;
  Names.Hashes = Hashes;
  return &Names;
}

/// initializeBuiltins - Mark the identifiers for all the builtins with their
/// appropriate builtin ID # and mark any non-portable builtin identifiers as
/// such.
void Builtin::Context::initializeBuiltins(IdentifierTable &Table,
                                          const LangOptions &LangOpts) {
  {
    unsigned ID = 0;
    llvm::SmallString<256> NameBuf;
    // In a compile worker, the shard's names and hashes, computed once.
    const ShardNames *Names = nullptr;
    // A shard's names share its prefix, which stays at the start of NameBuf
    // while the shard's builtins are added.
    auto StartShard = [&NameBuf, &Names](const InfosShard &Shard) {
      Names = workerShardNames(Shard);
      NameBuf.assign(Shard.NamePrefix.begin(), Shard.NamePrefix.end());
    };
    auto NameOf = [&NameBuf](const InfosShard &Shard,
                             const Info &I) -> StringRef {
      StringRef Name = Shard.Strings->getCString(I.Offsets.Name);
      if (Shard.NamePrefix.empty())
        return Name;
      NameBuf.truncate(Shard.NamePrefix.size());
      NameBuf.append(Name.begin(), Name.end());
      return NameBuf.str();
    };
    // The identifier of the shard's K-th builtin, I.
    auto Identifier = [&](const InfosShard &Shard, const Info &I,
                          size_t K) -> IdentifierInfo & {
      if (Names)
        return Table.getWithHash(Names->name(K), Names->Hashes[K]);
      return Table.get(NameOf(Shard, I));
    };
    // Step #1: mark all target-independent builtins with their ID's.
    for (const auto &Shard : BuiltinShards) {
      StartShard(Shard);
      for (size_t K = 0, E = Shard.Infos.size(); K != E; ++K, ++ID) {
        const Info &I = Shard.Infos[K];
        // If this is a real builtin (ID != 0) and is supported, add it.
        if (ID != 0 && builtinIsSupported(*Shard.Strings, I, LangOpts))
          Identifier(Shard, I, K).setBuiltinID(ID);
      }
    }
    assert(ID == FirstTSBuiltin && "Should have added all non-target IDs!");

    // Step #2: Register target-specific builtins.
    for (const auto &Shard : TargetShards) {
      StartShard(Shard);
      for (size_t K = 0, E = Shard.Infos.size(); K != E; ++K, ++ID) {
        const Info &I = Shard.Infos[K];
        if (builtinIsSupported(*Shard.Strings, I, LangOpts))
          Identifier(Shard, I, K).setBuiltinID(ID);
      }
    }
  }

  // Step #4: Unregister any builtins specified by -fno-builtin-foo.
  for (llvm::StringRef Name : LangOpts.NoBuiltinFuncs) {
    bool InStdNamespace = Name.consume_front("std-");
    auto NameIt = Table.find(Name);
    if (NameIt != Table.end()) {
      unsigned ID = NameIt->second->getBuiltinID();
      if (ID != Builtin::NotBuiltin && isPredefinedLibFunction(ID) &&
          isInStdNamespace(ID) == InStdNamespace) {
        NameIt->second->clearBuiltinID();
      }
    }
  }
}

/// The number at Pos in a builtin's attributes string, an optional '-' and
/// decimal digits; Pos moves past it.
static int readNumber(const char *&Pos) {
  bool Negative = *Pos == '-';
  if (Negative)
    ++Pos;
  int Value = 0;
  for (; isDigit(*Pos); ++Pos)
    Value = Value * 10 + (*Pos - '0');
  return Negative ? -Value : Value;
}

unsigned Builtin::Context::getRequiredVectorWidth(unsigned ID) const {
  const char *WidthPos = ::strchr(getAttributesString(ID), 'V');
  if (!WidthPos)
    return 0;

  ++WidthPos;
  assert(*WidthPos == ':' &&
         "Vector width specifier must be followed by a ':'");
  ++WidthPos;

  unsigned Width = readNumber(WidthPos);
  assert(*WidthPos == ':' && "Vector width specific must end with a ':'");
  return Width;
}

bool Builtin::Context::isLike(unsigned ID, unsigned &FormatIdx,
                              bool &HasVAListArg, const char *Fmt) const {
  assert(Fmt && "Not passed a format string");
  assert(::strlen(Fmt) == 2 &&
         "Format string needs to be two characters long");
  assert(toUppercase(Fmt[0]) == Fmt[1] &&
         "Format string is not in the form \"xX\"");

  const char *Like = ::strpbrk(getAttributesString(ID), Fmt);
  if (!Like)
    return false;

  HasVAListArg = (*Like == Fmt[1]);

  ++Like;
  assert(*Like == ':' && "Format specifier must be followed by a ':'");
  ++Like;

  assert(::strchr(Like, ':') && "Format specifier must end with a ':'");
  FormatIdx = readNumber(Like);
  return true;
}

bool Builtin::Context::isPrintfLike(unsigned ID, unsigned &FormatIdx,
                                    bool &HasVAListArg) {
  return isLike(ID, FormatIdx, HasVAListArg, "pP");
}

bool Builtin::Context::isScanfLike(unsigned ID, unsigned &FormatIdx,
                                   bool &HasVAListArg) {
  return isLike(ID, FormatIdx, HasVAListArg, "sS");
}

static void parseCommaSeparatedIndices(const char *CurrPos,
                                       llvm::SmallVectorImpl<int> &Indxs) {
  assert(*CurrPos == '<' && "Expected '<' to start index list");
  ++CurrPos;

  int PosIdx = readNumber(CurrPos);
  assert(PosIdx >= 0 && "Index is supposed to be positive!");
  Indxs.push_back(PosIdx);

  while (*CurrPos == ',') {
    ++CurrPos;
    Indxs.push_back(readNumber(CurrPos));
  }

  assert(*CurrPos == '>' && "Index list must end with '>'");
}

bool Builtin::Context::isNonNull(unsigned ID, llvm::SmallVectorImpl<int> &Indxs,
                                 Info::NonNullMode &Mode) const {

  const char *AttrPos = ::strchr(getAttributesString(ID), 'N');
  if (!AttrPos)
    return false;

  ++AttrPos;
  assert(*AttrPos == ':' && "Format specifier must be followed by a ':'");
  ++AttrPos;
  if (*AttrPos == '0')
    Mode = Info::NonNullMode::NonOptimizing;
  else if (*AttrPos == '1')
    Mode = Info::NonNullMode::Optimizing;
  else
    llvm_unreachable("Unrecognized NonNull optimization mode");
  ++AttrPos; // skip mode
  assert(*AttrPos == ':' && "Mode must be followed by a ':'");
  ++AttrPos;

  parseCommaSeparatedIndices(AttrPos, Indxs);

  return true;
}

bool Builtin::Context::performsCallback(unsigned ID,
                                        SmallVectorImpl<int> &Encoding) const {
  const char *CalleePos = ::strchr(getAttributesString(ID), 'C');
  if (!CalleePos)
    return false;

  ++CalleePos;
  parseCommaSeparatedIndices(CalleePos, Encoding);

  return true;
}

bool Builtin::Context::canBeRedeclared(unsigned ID) const {
  return ID == Builtin::NotBuiltin || ID == Builtin::BI__va_start ||
         ID == Builtin::BI__builtin_assume_aligned ||
         (!hasReferenceArgsOrResult(ID) && !hasCustomTypechecking(ID)) ||
         isInStdNamespace(ID);
}

bool Builtin::evaluateRequiredTargetFeatures(
    StringRef RequiredFeatures, const llvm::StringMap<bool> &TargetFetureMap) {
  // Return true if the builtin doesn't have any required features.
  if (RequiredFeatures.empty())
    return true;
  assert(!RequiredFeatures.contains(' ') && "Space in feature list");

  TargetFeatures TF(TargetFetureMap);
  return TF.hasRequiredFeatures(RequiredFeatures);
}
