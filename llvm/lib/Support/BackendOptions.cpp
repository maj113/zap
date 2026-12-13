//===----------------------------------------------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "llvm/Support/BackendOptions.h"
#include "DebugOptions.h"
#include "llvm/Support/Debug.h"
#include "llvm/Support/Error.h"
#include "llvm/Support/MemAlloc.h"
#include <cstddef>
#include <cstdlib>
#include <cstring>

using namespace llvm;

BackendOptions llvm::BackendOpts;

namespace {

enum class Kind : uint8_t {
  Bool,          // -<name>[=<bool>]
  BoolOrDefault, // -<name>[=<bool>]
  Unsigned,      // -<name>=<n> or -<name> <n>
  Outliner,      // -<name>[=<mode>]
  SymbolList,    // -<name>=<a,b,...> or -<name> <a,b,...>
  DebugFlag,     // -debug[=<bool>]: DebugFlag
  DebugOnly,     // -debug-only=<type[:level],...> or -debug-only <...>
};

struct Entry {
  StringLiteral Name;
  Kind K;
  uint8_t Offset;
};

} // namespace

#define ENTRY(NAME, KIND, MEMBER)                                              \
  Entry { NAME, Kind::KIND, offsetof(BackendOptions, MEMBER) }

static constexpr Entry Table[] = {
    ENTRY("enable-machine-outliner", Outliner, EnableMachineOutliner),
    ENTRY("machine-outliner-reruns", Unsigned, MachineOutlinerReruns),
    ENTRY("enable-shrink-wrap", BoolOrDefault, EnableShrinkWrap),
    ENTRY("align-loops", Unsigned, AlignLoops),
    ENTRY("enable-ipra", BoolOrDefault, EnableIPRA),
    ENTRY("machine-codegen-threads", Unsigned, MachineCodeGenThreads),
    ENTRY("x86-internal-cc", Bool, X86InternalCC),
    ENTRY("x86-ipra-nocsr", Bool, X86IPRANoCSR),
    ENTRY("x86-function-alignment", Unsigned, X86FunctionAlignment),
    ENTRY("x86-minsize-jump-table-entries", Unsigned,
          X86MinSizeJumpTableEntries),
    ENTRY("x86-vex-only-callees", BoolOrDefault, X86VexOnlyCallees),
    ENTRY("x86-vex-only-symbols", SymbolList, X86VexOnlySymbols),
    ENTRY("homogeneous-prolog-epilog", Bool, HomogeneousPrologEpilog),
    ENTRY("aarch64-outliner-ipra-regsave", Bool, AArch64OutlinerIPRARegSave),
    ENTRY("aarch64-ipra-nocsr", Bool, AArch64IPRANoCSR),
#ifndef NDEBUG
    // The LLVM_DEBUG output of builds with assertions; Offset is unused for
    // the debug kinds.
    ENTRY("debug", DebugFlag, DebugBufferSize),
    ENTRY("debug-only", DebugOnly, DebugBufferSize),
    ENTRY("debug-buffer-size", Unsigned, DebugBufferSize),
#endif
};

#undef ENTRY

// The values CommandLine's parser<bool> accepted; a bare flag is true.
static bool parseBool(StringRef S, bool &B) {
  if (S.empty() || S == "true" || S == "TRUE" || S == "True" || S == "1")
    B = true;
  else if (S == "false" || S == "FALSE" || S == "False" || S == "0")
    B = false;
  else
    return false;
  return true;
}

static bool parseOutliner(StringRef S, RunOutliner &R) {
  if (S.empty() || S == "always")
    R = RunOutliner::AlwaysOutline;
  else if (S == "optimistic-pgo")
    R = RunOutliner::OptimisticPGO;
  else if (S == "conservative-pgo")
    R = RunOutliner::ConservativePGO;
  else if (S == "never")
    R = RunOutliner::NeverOutline;
  else
    return false;
  return true;
}

// Appends the comma-separated Names to List, which owns its heap copy for the
// life of the process.
static void appendSymbols(StringRef &List, StringRef Names) {
  size_t Old = List.size();
  size_t Size = Old ? Old + 1 + Names.size() : Names.size();
  char *P = static_cast<char *>(safe_malloc(Size ? Size : 1));
  if (Old) {
    std::memcpy(P, List.data(), Old);
    P[Old] = ',';
  }
  std::memcpy(P + Size - Names.size(), Names.data(), Names.size());
  std::free(const_cast<char *>(List.data()));
  List = StringRef(P, Size);
}

Error llvm::parseBackendOption(ArrayRef<const char *> Args,
                               unsigned &Consumed) {
  Consumed = 0;
  StringRef Arg = Args[0];
  if (!Arg.consume_front("-"))
    return Error::success();
  Arg.consume_front("-");
  auto [Name, Value] = Arg.split('=');
  bool HasValue = Name.size() != Arg.size();

  const Entry *E = nullptr;
  for (const Entry &X : Table)
    if (X.Name == Name) {
      E = &X;
      break;
    }
  if (!E)
    return Error::success();

  Consumed = 1;
  if (!HasValue && (E->K == Kind::Unsigned || E->K == Kind::SymbolList ||
                    E->K == Kind::DebugOnly)) {
    if (Args.size() < 2)
      return createStringError("for the -%s option: requires a value",
                               E->Name.data());
    Value = Args[1];
    Consumed = 2;
  }

  // Value is empty for a bare flag, which parses as true or "always".
  void *Member = reinterpret_cast<char *>(&BackendOpts) + E->Offset;
  bool B;
  switch (E->K) {
  case Kind::Bool:
    if (!parseBool(Value, B))
      break;
    *static_cast<bool *>(Member) = B;
    return Error::success();
  case Kind::BoolOrDefault:
    if (!parseBool(Value, B))
      break;
    *static_cast<BoolOrDefault *>(Member) =
        B ? BoolOrDefault::True : BoolOrDefault::False;
    return Error::success();
  case Kind::Unsigned:
    if (Value.getAsInteger(0, *static_cast<unsigned *>(Member)))
      break;
    return Error::success();
  case Kind::Outliner: {
    RunOutliner R;
    if (!parseOutliner(Value, R))
      break;
    *static_cast<RunOutliner *>(Member) = R;
    return Error::success();
  }
  case Kind::SymbolList:
    appendSymbols(*static_cast<StringRef *>(Member), Value);
    return Error::success();
  case Kind::DebugFlag:
    if (!parseBool(Value, B))
      break;
    DebugFlag = B;
    return Error::success();
  case Kind::DebugOnly:
    addDebugOnlyTypes(Value);
    return Error::success();
  }
  return createStringError("for the -%s option: invalid value '%s'",
                           E->Name.data(), Value.str().c_str());
}
