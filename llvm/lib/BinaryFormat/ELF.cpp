//===- llvm/BinaryFormat/ELF.cpp - The ELF format ---------------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "llvm/BinaryFormat/ELF.h"
#include "llvm/ADT/Enum.h"
#include <string>

using namespace llvm;
using namespace ELF;

constexpr EnumStringDef<uint16_t> ElfMachineArchDefs[] = {
#define ELF_MACHINE(em, num, arch, gnuname) {{arch}, em},
#include "llvm/BinaryFormat/ELF.def"
};
constexpr auto ElfMachineArchs = BUILD_ENUM_STRINGS(ElfMachineArchDefs);

/// Convert an architecture name into ELF's e_machine value.
uint16_t ELF::convertArchNameToEMachine(StringRef Arch) {
  std::string LowerArch = Arch.lower();
  if (const auto *E = EnumStrings(ElfMachineArchs).fromString(LowerArch))
    return E->value();
  return EM_NONE;
}

uint16_t ELF::convertTripleArchTypeToEMachine(Triple::ArchType ArchType) {
  switch (ArchType) {
  default:
    return EM_NONE;
  case Triple::aarch64:
  case Triple::aarch64_be:
  case Triple::aarch64_32:
    return EM_AARCH64;
  case Triple::x86:
    return EM_386;
  case Triple::x86_64:
    return EM_X86_64;
  }
}

/// Convert an ELF's e_machine value into an architecture name.
StringRef ELF::convertEMachineToArchName(uint16_t EMachine) {
  if (StringRef S = EnumStrings(ElfMachineArchs).toString(EMachine); !S.empty())
    return S;
  return "None";
}
