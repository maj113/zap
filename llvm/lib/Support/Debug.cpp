//===-- Debug.cpp - An easy way to add debug output to your code ----------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// This file implements a handy way of adding debugging information to your
// code, without it being enabled all of the time, and without having to add
// command line options to enable it.
//
// In particular, just wrap your code with the LLVM_DEBUG() macro, and it will
// be enabled automatically if you specify '-debug' on the command-line.
// Alternatively, you can also use the SET_DEBUG_TYPE("foo") macro to specify
// that your debug code belongs to class "foo".  Then, on the command line, you
// can specify '-debug-only=foo' to enable JUST the debug information for the
// foo class.
//
// When compiling without assertions, the -debug-* options and all code in
// LLVM_DEBUG() statements disappears, so it does not affect the runtime of the
// code; only dbgs() stays.
//
//===----------------------------------------------------------------------===//

#include "llvm/Support/Debug.h"
#include "llvm/Support/raw_ostream.h"

using namespace llvm;

raw_ostream &llvm::dbgs() { return errs(); }

#ifndef NDEBUG

#include "llvm/ADT/SmallVector.h"
#include "llvm/ADT/StringExtras.h"
#include "llvm/Support/ManagedStatic.h"
#include <optional>
#include <utility>
#include <vector>

#include "DebugOptions.h"

/// Parse a debug type string into a pair of the debug type and the debug level.
/// The expected format is "type[:level]", where the level is an optional
/// integer.
static std::pair<std::string, std::optional<int>>
parseDebugType(StringRef DbgType) {
  std::optional<int> Level;
  size_t ColonPos = DbgType.find(':');
  if (ColonPos != StringRef::npos) {
    StringRef LevelStr = DbgType.substr(ColonPos + 1);
    DbgType = DbgType.take_front(ColonPos);
    if (LevelStr.empty())
      Level = 0;
    else {
      int parsedLevel;
      if (to_integer(LevelStr, parsedLevel, 10))
        Level = parsedLevel;
    }
  }
  return std::make_pair(DbgType.str(), Level);
}

namespace llvm {
/// Exported boolean set by the -debug option.
bool DebugFlag = false;

/// The current debug type and an optional debug level.
/// The debug level is the verbosity of the debug output.
/// 0 is a special level that acts as an opt-out for this specific debug type.
/// If provided, the debug output is enabled only if the user specified a level
/// at least as high as the provided level.
static ManagedStatic<std::vector<std::pair<std::string, std::optional<int>>>>
    CurrentDebugType;

/// Return true if the specified string is the debug type
/// specified on the command line, or if none was specified on the command line
/// with the -debug-only=X option.
bool isCurrentDebugType(const char *DebugType, int Level) {
  if (CurrentDebugType->empty())
    return true;
  // Track if there is at least one debug type with a level, this is used
  // to allow to opt-out of some DebugType and leaving all the others enabled.
  bool HasEnabledDebugType = false;
  // See if DebugType is in list. Note: do not use find() as that forces us to
  // unnecessarily create an std::string instance.
  for (auto &D : *CurrentDebugType) {
    HasEnabledDebugType =
        HasEnabledDebugType || (!D.second.has_value() || D.second.value() > 0);
    if (D.first != DebugType)
      continue;
    if (!D.second.has_value())
      return true;
    return D.second >= Level;
  }
  return !HasEnabledDebugType;
}

void addDebugOnlyTypes(StringRef Types) {
  if (Types.empty())
    return;
  DebugFlag = true;
  SmallVector<StringRef, 8> DbgTypes;
  Types.split(DbgTypes, ',', -1, false);
  for (StringRef DbgType : DbgTypes)
    CurrentDebugType->push_back(parseDebugType(DbgType));
}

} // namespace llvm

#endif // NDEBUG
