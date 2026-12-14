//===-- Demangle.cpp - Common demangling functions ------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
///
/// \file This file contains definitions of common demangling functions.
///
//===----------------------------------------------------------------------===//

#include "llvm/Demangle/Demangle.h"
#include "llvm/Demangle/StringViewExtras.h"
#include "llvm/Demangle/Utility.h"
#include <cctype>
#include <cstdlib>
#include <string_view>

using llvm::itanium_demangle::OutputBuffer;
using llvm::itanium_demangle::starts_with;

static bool isItaniumEncoding(std::string_view S);
static bool isRustEncoding(std::string_view S);
static bool isDLangEncoding(std::string_view S);

// llvm::nonMicrosoftDemangle, appending to OB (the leading dot even when the
// rest does not demangle).
static bool demangleNonMicrosoft(std::string_view MangledName,
                                 OutputBuffer &OB, bool CanHaveLeadingDot,
                                 bool ParseParams) {
  // Do not consider the dot prefix as part of the demangled symbol name.
  if (CanHaveLeadingDot && MangledName.size() > 0 && MangledName[0] == '.') {
    MangledName.remove_prefix(1);
    OB += '.';
  }
  if (isItaniumEncoding(MangledName))
    return llvm::itaniumDemangle(MangledName, OB, ParseParams);
  char *Demangled = nullptr;
  if (isRustEncoding(MangledName))
    Demangled = llvm::rustDemangle(MangledName);
  else if (isDLangEncoding(MangledName))
    Demangled = llvm::dlangDemangle(MangledName);
  if (!Demangled)
    return false;
  OB += std::string_view(Demangled);
  std::free(Demangled);
  return true;
}

llvm::DemangleBuffer::~DemangleBuffer() { std::free(Data); }

std::string_view llvm::demangle(std::string_view MangledName,
                                DemangleBuffer &Buffer) {
  // The same attempts as demangle(MangledName), each from an empty buffer.
  OutputBuffer OB(Buffer.Data, Buffer.Capacity);
  if (!demangleNonMicrosoft(MangledName, OB, /*CanHaveLeadingDot=*/true,
                            /*ParseParams=*/true)) {
    OB.setCurrentPosition(0);
    if (!starts_with(MangledName, '_') ||
        !demangleNonMicrosoft(MangledName.substr(1), OB,
                              /*CanHaveLeadingDot=*/false,
                              /*ParseParams=*/true)) {
      OB.setCurrentPosition(0);
      if (char *Demangled = microsoftDemangle(MangledName, nullptr, nullptr)) {
        OB += std::string_view(Demangled);
        std::free(Demangled);
      } else {
        OB += MangledName;
      }
    }
  }
  Buffer.Data = OB.getBuffer();
  Buffer.Capacity = OB.getBufferCapacity();
  return std::string_view(Buffer.Data, OB.getCurrentPosition());
}

std::string llvm::demangle(std::string_view MangledName) {
  DemangleBuffer Buffer;
  return std::string(demangle(MangledName, Buffer));
}

static bool isItaniumEncoding(std::string_view S) {
  if (starts_with(S, "__alloc_token_")) {
    S.remove_prefix(sizeof("__alloc_token_") - 1);
    if (!S.empty() && std::isdigit(S[0])) {
      while (!S.empty() && std::isdigit(S[0]))
        S.remove_prefix(1);
      if (starts_with(S, "_"))
        S.remove_prefix(1);
    }
  }
  // Itanium demangler supports prefixes with 1-4 underscores.
  const size_t Pos = S.find_first_not_of('_');
  return Pos > 0 && Pos <= 4 && S[Pos] == 'Z';
}

static bool isRustEncoding(std::string_view S) { return starts_with(S, "_R"); }

static bool isDLangEncoding(std::string_view S) { return starts_with(S, "_D"); }

bool llvm::nonMicrosoftDemangle(std::string_view MangledName,
                                std::string &Result, bool CanHaveLeadingDot,
                                bool ParseParams) {
  OutputBuffer OB;
  bool Demangled =
      demangleNonMicrosoft(MangledName, OB, CanHaveLeadingDot, ParseParams);
  // A leading dot replaces Result; the rest is appended.
  std::string_view Text(OB.getBuffer(), OB.getCurrentPosition());
  if (CanHaveLeadingDot && MangledName.size() > 0 && MangledName[0] == '.')
    Result = Text;
  else
    Result += Text;
  std::free(OB.getBuffer());
  return Demangled;
}
