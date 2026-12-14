//===-- llvm/BinaryFormat/Dwarf.cpp - Dwarf Framework ------------*- C++-*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// This file contains support for generic dwarf information.
//
//===----------------------------------------------------------------------===//

#include "llvm/BinaryFormat/Dwarf.h"
#include "llvm/ADT/StringSwitch.h"
#include "llvm/Support/ErrorHandling.h"
#include "llvm/TargetParser/Triple.h"

using namespace llvm;
using namespace dwarf;

StringRef llvm::dwarf::TagString(unsigned Tag) {
  switch (Tag) {
  default:
    return StringRef();
#define HANDLE_DW_TAG(ID, NAME, VERSION, VENDOR, KIND)                         \
  case DW_TAG_##NAME:                                                          \
    return "DW_TAG_" #NAME;
#include "llvm/BinaryFormat/Dwarf.def"
  }
}

std::optional<SourceLanguage> llvm::dwarf::toDW_LANG(SourceLanguageName name,
                                                     uint32_t version) {
  switch (name) {
  case DW_LNAME_Ada: // YYYY
    if (version <= 1983)
      return DW_LANG_Ada83;
    if (version <= 1995)
      return DW_LANG_Ada95;
    if (version <= 2005)
      return DW_LANG_Ada2005;
    if (version <= 2012)
      return DW_LANG_Ada2012;
    return {};
  case DW_LNAME_BLISS:
    return DW_LANG_BLISS;
  case DW_LNAME_C: // YYYYMM, K&R 000000
    if (version == 0)
      return DW_LANG_C;
    if (version <= 198912)
      return DW_LANG_C89;
    if (version <= 199901)
      return DW_LANG_C99;
    if (version <= 201112)
      return DW_LANG_C11;
    if (version <= 201710)
      return DW_LANG_C17;
    if (version <= 202311)
      return DW_LANG_C23;
    return {};
  case DW_LNAME_C_plus_plus: // YYYYMM
    if (version == 0)
      return DW_LANG_C_plus_plus;
    if (version <= 199711)
      return DW_LANG_C_plus_plus;
    if (version <= 200310)
      return DW_LANG_C_plus_plus_03;
    if (version <= 201103)
      return DW_LANG_C_plus_plus_11;
    if (version <= 201402)
      return DW_LANG_C_plus_plus_14;
    if (version <= 201703)
      return DW_LANG_C_plus_plus_17;
    if (version <= 202002)
      return DW_LANG_C_plus_plus_20;
    if (version <= 202302)
      return DW_LANG_C_plus_plus_23;
    return {};
  case DW_LNAME_Cobol: // YYYY
    if (version <= 1974)
      return DW_LANG_Cobol74;
    if (version <= 1985)
      return DW_LANG_Cobol85;
    return {};
  case DW_LNAME_Crystal:
    return DW_LANG_Crystal;
  case DW_LNAME_D:
    return DW_LANG_D;
  case DW_LNAME_Dylan:
    return DW_LANG_Dylan;
  case DW_LNAME_Fortran: // YYYY
    if (version <= 1977)
      return DW_LANG_Fortran77;
    if (version <= 1990)
      return DW_LANG_Fortran90;
    if (version <= 1995)
      return DW_LANG_Fortran95;
    if (version <= 2003)
      return DW_LANG_Fortran03;
    if (version <= 2008)
      return DW_LANG_Fortran08;
    if (version <= 2018)
      return DW_LANG_Fortran18;
    if (version <= 2023)
      return DW_LANG_Fortran23;
    return {};
  case DW_LNAME_Go:
    return DW_LANG_Go;
  case DW_LNAME_Haskell:
    return DW_LANG_Haskell;
  case DW_LNAME_HIP:
    return DW_LANG_HIP;
  case DW_LNAME_Odin:
    return DW_LANG_Odin;
  case DW_LNAME_P4:
    return DW_LANG_P4;
  case DW_LNAME_Java:
    return DW_LANG_Java;
  case DW_LNAME_Julia:
    return DW_LANG_Julia;
  case DW_LNAME_Kotlin:
    return DW_LANG_Kotlin;
  case DW_LNAME_Modula2:
    return DW_LANG_Modula2;
  case DW_LNAME_Modula3:
    return DW_LANG_Modula3;
  case DW_LNAME_ObjC:
    return DW_LANG_ObjC;
  case DW_LNAME_ObjC_plus_plus:
    return DW_LANG_ObjC_plus_plus;
  case DW_LNAME_OCaml:
    return DW_LANG_OCaml;
  case DW_LNAME_OpenCL_C:
    return DW_LANG_OpenCL;
  case DW_LNAME_Pascal:
    return DW_LANG_Pascal83;
  case DW_LNAME_PLI:
    return DW_LANG_PLI;
  case DW_LNAME_Python:
    return DW_LANG_Python;
  case DW_LNAME_RenderScript:
    return DW_LANG_RenderScript;
  case DW_LNAME_Rust:
    return DW_LANG_Rust;
  case DW_LNAME_Swift:
    return DW_LANG_Swift;
  case DW_LNAME_UPC:
    return DW_LANG_UPC;
  case DW_LNAME_Zig:
    return DW_LANG_Zig;
  case DW_LNAME_Assembly:
    return DW_LANG_Assembly;
  case DW_LNAME_C_sharp:
    return DW_LANG_C_sharp;
  case DW_LNAME_Mojo:
    return DW_LANG_Mojo;
  case DW_LNAME_GLSL:
    return DW_LANG_GLSL;
  case DW_LNAME_GLSL_ES:
    return DW_LANG_GLSL_ES;
  case DW_LNAME_HLSL:
    return DW_LANG_HLSL;
  case DW_LNAME_OpenCL_CPP:
    return DW_LANG_OpenCL_CPP;
  case DW_LNAME_CPP_for_OpenCL:
    return {};
  case DW_LNAME_SYCL:
    return DW_LANG_SYCL;
  case DW_LNAME_Ruby:
    return DW_LANG_Ruby;
  case DW_LNAME_Move:
    return DW_LANG_Move;
  case DW_LNAME_Hylo:
    return DW_LANG_Hylo;
  case DW_LNAME_Metal:
    return DW_LANG_Metal;
  case DW_LNAME_V:
    return DW_LANG_V;
  case DW_LNAME_Algol68:
    return DW_LANG_Algol68;
  case DW_LNAME_Nim:
    return DW_LANG_Nim;
  case DW_LNAME_Erlang:
    return DW_LANG_Erlang;
  case DW_LNAME_Elixir:
    return DW_LANG_Elixir;
  case DW_LNAME_Gleam:
    return DW_LANG_Gleam;
  case DW_LNAME_Roc:
    return DW_LANG_Roc;
  }
  return {};
}

std::optional<std::pair<SourceLanguageName, uint32_t>>
llvm::dwarf::toDW_LNAME(SourceLanguage language) {
  switch (language) {
  case DW_LANG_Ada83:
    return {{DW_LNAME_Ada, 1983}};
  case DW_LANG_Ada95:
    return {{DW_LNAME_Ada, 1995}};
  case DW_LANG_Ada2005:
    return {{DW_LNAME_Ada, 2005}};
  case DW_LANG_Ada2012:
    return {{DW_LNAME_Ada, 2012}};
  case DW_LANG_BLISS:
    return {{DW_LNAME_BLISS, 0}};
  case DW_LANG_C:
    return {{DW_LNAME_C, 0}};
  case DW_LANG_C89:
    return {{DW_LNAME_C, 198912}};
  case DW_LANG_C99:
    return {{DW_LNAME_C, 199901}};
  case DW_LANG_C11:
    return {{DW_LNAME_C, 201112}};
  case DW_LANG_C17:
    return {{DW_LNAME_C, 201710}};
  case DW_LANG_C23:
    return {{DW_LNAME_C, 202311}};
  case DW_LANG_C_plus_plus:
    return {{DW_LNAME_C_plus_plus, 0}};
  case DW_LANG_C_plus_plus_03:
    return {{DW_LNAME_C_plus_plus, 200310}};
  case DW_LANG_C_plus_plus_11:
    return {{DW_LNAME_C_plus_plus, 201103}};
  case DW_LANG_C_plus_plus_14:
    return {{DW_LNAME_C_plus_plus, 201402}};
  case DW_LANG_C_plus_plus_17:
    return {{DW_LNAME_C_plus_plus, 201703}};
  case DW_LANG_C_plus_plus_20:
    return {{DW_LNAME_C_plus_plus, 202002}};
  case DW_LANG_C_plus_plus_23:
    return {{DW_LNAME_C_plus_plus, 202302}};
  case DW_LANG_Cobol74:
    return {{DW_LNAME_Cobol, 1974}};
  case DW_LANG_Cobol85:
    return {{DW_LNAME_Cobol, 1985}};
  case DW_LANG_Crystal:
    return {{DW_LNAME_Crystal, 0}};
  case DW_LANG_D:
    return {{DW_LNAME_D, 0}};
  case DW_LANG_Dylan:
    return {{DW_LNAME_Dylan, 0}};
  case DW_LANG_Fortran77:
    return {{DW_LNAME_Fortran, 1977}};
  case DW_LANG_Fortran90:
    return {{DW_LNAME_Fortran, 1990}};
  case DW_LANG_Fortran95:
    return {{DW_LNAME_Fortran, 1995}};
  case DW_LANG_Fortran03:
    return {{DW_LNAME_Fortran, 2003}};
  case DW_LANG_Fortran08:
    return {{DW_LNAME_Fortran, 2008}};
  case DW_LANG_Fortran18:
    return {{DW_LNAME_Fortran, 2018}};
  case DW_LANG_Fortran23:
    return {{DW_LNAME_Fortran, 2023}};
  case DW_LANG_Go:
    return {{DW_LNAME_Go, 0}};
  case DW_LANG_Haskell:
    return {{DW_LNAME_Haskell, 0}};
  case DW_LANG_HIP:
    return {{DW_LNAME_HIP, 0}};
  case DW_LANG_Odin:
    return {{DW_LNAME_Odin, 0}};
  case DW_LANG_P4:
    return {{DW_LNAME_P4, 0}};
  case DW_LANG_Java:
    return {{DW_LNAME_Java, 0}};
  case DW_LANG_Julia:
    return {{DW_LNAME_Julia, 0}};
  case DW_LANG_Kotlin:
    return {{DW_LNAME_Kotlin, 0}};
  case DW_LANG_Modula2:
    return {{DW_LNAME_Modula2, 0}};
  case DW_LANG_Modula3:
    return {{DW_LNAME_Modula3, 0}};
  case DW_LANG_ObjC:
    return {{DW_LNAME_ObjC, 0}};
  case DW_LANG_ObjC_plus_plus:
    return {{DW_LNAME_ObjC_plus_plus, 0}};
  case DW_LANG_OCaml:
    return {{DW_LNAME_OCaml, 0}};
  case DW_LANG_OpenCL:
    return {{DW_LNAME_OpenCL_C, 0}};
  case DW_LANG_Pascal83:
    return {{DW_LNAME_Pascal, 1983}};
  case DW_LANG_PLI:
    return {{DW_LNAME_PLI, 0}};
  case DW_LANG_Python:
    return {{DW_LNAME_Python, 0}};
  case DW_LANG_RenderScript:
  case DW_LANG_GOOGLE_RenderScript:
    return {{DW_LNAME_RenderScript, 0}};
  case DW_LANG_Rust:
    return {{DW_LNAME_Rust, 0}};
  case DW_LANG_Swift:
    return {{DW_LNAME_Swift, 0}};
  case DW_LANG_UPC:
    return {{DW_LNAME_UPC, 0}};
  case DW_LANG_Zig:
    return {{DW_LNAME_Zig, 0}};
  case DW_LANG_Assembly:
  case DW_LANG_Mips_Assembler:
    return {{DW_LNAME_Assembly, 0}};
  case DW_LANG_C_sharp:
    return {{DW_LNAME_C_sharp, 0}};
  case DW_LANG_Mojo:
    return {{DW_LNAME_Mojo, 0}};
  case DW_LANG_GLSL:
    return {{DW_LNAME_GLSL, 0}};
  case DW_LANG_GLSL_ES:
    return {{DW_LNAME_GLSL_ES, 0}};
  case DW_LANG_HLSL:
    return {{DW_LNAME_HLSL, 0}};
  case DW_LANG_OpenCL_CPP:
    return {{DW_LNAME_OpenCL_CPP, 0}};
  case DW_LANG_SYCL:
    return {{DW_LNAME_SYCL, 0}};
  case DW_LANG_Ruby:
    return {{DW_LNAME_Ruby, 0}};
  case DW_LANG_Move:
    return {{DW_LNAME_Move, 0}};
  case DW_LANG_Hylo:
    return {{DW_LNAME_Hylo, 0}};
  case DW_LANG_Metal:
    return {{DW_LNAME_Metal, 0}};
  case DW_LANG_V:
    return {{DW_LNAME_V, 0}};
  case DW_LANG_Algol68:
    return {{DW_LNAME_Algol68, 1968}};
  case DW_LANG_Nim:
    return {{DW_LNAME_Nim, 0}};
  case DW_LANG_Erlang:
    return {{DW_LNAME_Erlang, 0}};
  case DW_LANG_Elixir:
    return {{DW_LNAME_Elixir, 0}};
  case DW_LANG_Gleam:
    return {{DW_LNAME_Gleam, 0}};
  case DW_LANG_Roc:
    return {{DW_LNAME_Roc, 0}};
  case DW_LANG_BORLAND_Delphi:
  case DW_LANG_CPP_for_OpenCL:
  case DW_LANG_lo_user:
  case DW_LANG_hi_user:
    return {};
  }
  return {};
}

bool llvm::dwarf::isCPlusPlus(SourceLanguage S) {
  switch (S) {
  case DW_LANG_C_plus_plus:
  case DW_LANG_C_plus_plus_03:
  case DW_LANG_C_plus_plus_11:
  case DW_LANG_C_plus_plus_14:
  case DW_LANG_C_plus_plus_17:
  case DW_LANG_C_plus_plus_20:
  case DW_LANG_C_plus_plus_23:
    return true;
  default:
    return false;
  }
}

bool llvm::dwarf::isFortran(SourceLanguage S) {
  switch (S) {
  case DW_LANG_Fortran77:
  case DW_LANG_Fortran90:
  case DW_LANG_Fortran95:
  case DW_LANG_Fortran03:
  case DW_LANG_Fortran08:
  case DW_LANG_Fortran18:
  case DW_LANG_Fortran23:
    return true;
  default:
    return false;
  }
}

bool llvm::dwarf::isC(SourceLanguage S) {
  switch (S) {
  case DW_LANG_C11:
  case DW_LANG_C17:
  case DW_LANG_C23:
  case DW_LANG_C89:
  case DW_LANG_C99:
  case DW_LANG_C:
  case DW_LANG_ObjC:
    return true;
  default:
    return false;
  }
}

StringRef llvm::dwarf::ChildrenString(unsigned Children) {
  switch (Children) {
  case DW_CHILDREN_no:
    return "DW_CHILDREN_no";
  case DW_CHILDREN_yes:
    return "DW_CHILDREN_yes";
  }
  return StringRef();
}

StringRef llvm::dwarf::AttributeString(unsigned Attribute) {
  switch (Attribute) {
  default:
    return StringRef();
#define HANDLE_DW_AT(ID, NAME, VERSION, VENDOR)                                \
  case DW_AT_##NAME:                                                           \
    return "DW_AT_" #NAME;
#include "llvm/BinaryFormat/Dwarf.def"
  }
}

unsigned llvm::dwarf::AttributeVersion(dwarf::Attribute Attribute) {
  switch (Attribute) {
  default:
    return 0;
#define HANDLE_DW_AT(ID, NAME, VERSION, VENDOR)                                \
  case DW_AT_##NAME:                                                           \
    return VERSION;
#include "llvm/BinaryFormat/Dwarf.def"
  }
}

StringRef llvm::dwarf::FormEncodingString(unsigned Encoding) {
  switch (Encoding) {
  default:
    return StringRef();
#define HANDLE_DW_FORM(ID, NAME, VERSION, VENDOR)                              \
  case DW_FORM_##NAME:                                                         \
    return "DW_FORM_" #NAME;
#include "llvm/BinaryFormat/Dwarf.def"
  }
}

unsigned llvm::dwarf::FormVendor(dwarf::Form Form) {
  switch (Form) {
  default:
    return 0;
#define HANDLE_DW_FORM(ID, NAME, VERSION, VENDOR)                              \
  case DW_FORM_##NAME:                                                         \
    return DWARF_VENDOR_##VENDOR;
#include "llvm/BinaryFormat/Dwarf.def"
  }
}

unsigned llvm::dwarf::FormVersion(dwarf::Form Form) {
  switch (Form) {
  default:
    return 0;
#define HANDLE_DW_FORM(ID, NAME, VERSION, VENDOR)                              \
  case DW_FORM_##NAME:                                                         \
    return VERSION;
#include "llvm/BinaryFormat/Dwarf.def"
  }
}

StringRef llvm::dwarf::OperationEncodingString(unsigned Encoding) {
  switch (Encoding) {
  default:
    return StringRef();
#define HANDLE_DW_OP(ID, NAME, OPERANDS, ARITY, VERSION, VENDOR)               \
  case DW_OP_##NAME:                                                           \
    return "DW_OP_" #NAME;
#include "llvm/BinaryFormat/Dwarf.def"
  case DW_OP_LLVM_convert:
    return "DW_OP_LLVM_convert";
  case DW_OP_LLVM_fragment:
    return "DW_OP_LLVM_fragment";
  case DW_OP_LLVM_tag_offset:
    return "DW_OP_LLVM_tag_offset";
  case DW_OP_LLVM_entry_value:
    return "DW_OP_LLVM_entry_value";
  case DW_OP_LLVM_implicit_pointer:
    return "DW_OP_LLVM_implicit_pointer";
  case DW_OP_LLVM_arg:
    return "DW_OP_LLVM_arg";
  case DW_OP_LLVM_extract_bits_sext:
    return "DW_OP_LLVM_extract_bits_sext";
  case DW_OP_LLVM_extract_bits_zext:
    return "DW_OP_LLVM_extract_bits_zext";
  }
}

StringRef llvm::dwarf::AttributeEncodingString(unsigned Encoding) {
  switch (Encoding) {
  default:
    return StringRef();
#define HANDLE_DW_ATE(ID, NAME, VERSION, VENDOR)                               \
  case DW_ATE_##NAME:                                                          \
    return "DW_ATE_" #NAME;
#include "llvm/BinaryFormat/Dwarf.def"
  }
}

StringRef llvm::dwarf::AccessibilityString(unsigned Access) {
  switch (Access) {
  // Accessibility codes
  case DW_ACCESS_public:
    return "DW_ACCESS_public";
  case DW_ACCESS_protected:
    return "DW_ACCESS_protected";
  case DW_ACCESS_private:
    return "DW_ACCESS_private";
  }
  return StringRef();
}

StringRef llvm::dwarf::EnumKindString(unsigned EnumKind) {
  switch (EnumKind) {
  default:
    return StringRef();
#define HANDLE_DW_APPLE_ENUM_KIND(ID, NAME)                                    \
  case DW_APPLE_ENUM_KIND_##NAME:                                              \
    return "DW_APPLE_ENUM_KIND_" #NAME;
#include "llvm/BinaryFormat/Dwarf.def"
  }
}

StringRef llvm::dwarf::LanguageString(unsigned Language) {
  switch (Language) {
  default:
    return StringRef();
#define HANDLE_DW_LANG(ID, NAME, LOWER_BOUND, VERSION, VENDOR)                 \
  case DW_LANG_##NAME:                                                         \
    return "DW_LANG_" #NAME;
#include "llvm/BinaryFormat/Dwarf.def"
  }
}

llvm::StringRef llvm::dwarf::SourceLanguageNameString(SourceLanguageName Lang) {
  switch (Lang) {
#define HANDLE_DW_LNAME(ID, NAME, DESC, LOWER_BOUND)                           \
  case DW_LNAME_##NAME:                                                        \
    return "DW_LNAME_" #NAME;
#include "llvm/BinaryFormat/Dwarf.def"
  }

  return {};
}

StringRef llvm::dwarf::LanguageDialectString(unsigned LanguageDialect) {
  switch (LanguageDialect) {
  default:
    return StringRef();
#define HANDLE_DW_LLVM_LANG_DIALECT(ID, NAME)                                  \
  case DW_LLVM_LANG_DIALECT_##NAME:                                            \
    return "DW_LLVM_LANG_DIALECT_" #NAME;
#include "llvm/BinaryFormat/Dwarf.def"
  }
}

StringRef llvm::dwarf::ConventionString(unsigned CC) {
  switch (CC) {
  default:
    return StringRef();
#define HANDLE_DW_CC(ID, NAME)                                                 \
  case DW_CC_##NAME:                                                           \
    return "DW_CC_" #NAME;
#include "llvm/BinaryFormat/Dwarf.def"
  }
}

StringRef llvm::dwarf::LNStandardString(unsigned Standard) {
  switch (Standard) {
  default:
    return StringRef();
#define HANDLE_DW_LNS(ID, NAME)                                                \
  case DW_LNS_##NAME:                                                          \
    return "DW_LNS_" #NAME;
#include "llvm/BinaryFormat/Dwarf.def"
  }
}

StringRef llvm::dwarf::MacinfoString(unsigned Encoding) {
  switch (Encoding) {
  // Macinfo Type Encodings
  case DW_MACINFO_define:
    return "DW_MACINFO_define";
  case DW_MACINFO_undef:
    return "DW_MACINFO_undef";
  case DW_MACINFO_start_file:
    return "DW_MACINFO_start_file";
  case DW_MACINFO_end_file:
    return "DW_MACINFO_end_file";
  case DW_MACINFO_vendor_ext:
    return "DW_MACINFO_vendor_ext";
  case DW_MACINFO_invalid:
    return "DW_MACINFO_invalid";
  }
  return StringRef();
}

StringRef llvm::dwarf::MacroString(unsigned Encoding) {
  switch (Encoding) {
  default:
    return StringRef();
#define HANDLE_DW_MACRO(ID, NAME)                                              \
  case DW_MACRO_##NAME:                                                        \
    return "DW_MACRO_" #NAME;
#include "llvm/BinaryFormat/Dwarf.def"
  }
}

StringRef llvm::dwarf::GnuMacroString(unsigned Encoding) {
  switch (Encoding) {
  default:
    return StringRef();
#define HANDLE_DW_MACRO_GNU(ID, NAME)                                          \
  case DW_MACRO_GNU_##NAME:                                                    \
    return "DW_MACRO_GNU_" #NAME;
#include "llvm/BinaryFormat/Dwarf.def"
  }
}

StringRef llvm::dwarf::RangeListEncodingString(unsigned Encoding) {
  switch (Encoding) {
  default:
    return StringRef();
#define HANDLE_DW_RLE(ID, NAME)                                                \
  case DW_RLE_##NAME:                                                          \
    return "DW_RLE_" #NAME;
#include "llvm/BinaryFormat/Dwarf.def"
  }
}

StringRef llvm::dwarf::LocListEncodingString(unsigned Encoding) {
  switch (Encoding) {
  default:
    return StringRef();
#define HANDLE_DW_LLE(ID, NAME)                                                \
  case DW_LLE_##NAME:                                                          \
    return "DW_LLE_" #NAME;
#include "llvm/BinaryFormat/Dwarf.def"
  }
}

StringRef llvm::dwarf::AtomTypeString(unsigned AT) {
  switch (AT) {
  case dwarf::DW_ATOM_null:
    return "DW_ATOM_null";
  case dwarf::DW_ATOM_die_offset:
    return "DW_ATOM_die_offset";
  case DW_ATOM_cu_offset:
    return "DW_ATOM_cu_offset";
  case DW_ATOM_die_tag:
    return "DW_ATOM_die_tag";
  case DW_ATOM_type_flags:
  case DW_ATOM_type_type_flags:
    return "DW_ATOM_type_flags";
  case DW_ATOM_qual_name_hash:
    return "DW_ATOM_qual_name_hash";
  }
  return StringRef();
}

StringRef llvm::dwarf::GDBIndexEntryKindString(GDBIndexEntryKind Kind) {
  switch (Kind) {
  case GIEK_NONE:
    return "NONE";
  case GIEK_TYPE:
    return "TYPE";
  case GIEK_VARIABLE:
    return "VARIABLE";
  case GIEK_FUNCTION:
    return "FUNCTION";
  case GIEK_OTHER:
    return "OTHER";
  case GIEK_UNUSED5:
    return "UNUSED5";
  case GIEK_UNUSED6:
    return "UNUSED6";
  case GIEK_UNUSED7:
    return "UNUSED7";
  }
  llvm_unreachable("Unknown GDBIndexEntryKind value");
}

StringRef
llvm::dwarf::GDBIndexEntryLinkageString(GDBIndexEntryLinkage Linkage) {
  switch (Linkage) {
  case GIEL_EXTERNAL:
    return "EXTERNAL";
  case GIEL_STATIC:
    return "STATIC";
  }
  llvm_unreachable("Unknown GDBIndexEntryLinkage value");
}

StringRef llvm::dwarf::IndexString(unsigned Idx) {
  switch (Idx) {
  default:
    return StringRef();
#define HANDLE_DW_IDX(ID, NAME)                                                \
  case DW_IDX_##NAME:                                                          \
    return "DW_IDX_" #NAME;
#include "llvm/BinaryFormat/Dwarf.def"
  }
}

std::optional<uint8_t> llvm::dwarf::getFixedFormByteSize(dwarf::Form Form,
                                                         FormParams Params) {
  switch (Form) {
  case DW_FORM_addr:
    if (Params)
      return Params.AddrSize;
    return std::nullopt;

  case DW_FORM_block:          // ULEB128 length L followed by L bytes.
  case DW_FORM_block1:         // 1 byte length L followed by L bytes.
  case DW_FORM_block2:         // 2 byte length L followed by L bytes.
  case DW_FORM_block4:         // 4 byte length L followed by L bytes.
  case DW_FORM_string:         // C-string with null terminator.
  case DW_FORM_sdata:          // SLEB128.
  case DW_FORM_udata:          // ULEB128.
  case DW_FORM_ref_udata:      // ULEB128.
  case DW_FORM_indirect:       // ULEB128.
  case DW_FORM_exprloc:        // ULEB128 length L followed by L bytes.
  case DW_FORM_strx:           // ULEB128.
  case DW_FORM_addrx:          // ULEB128.
  case DW_FORM_loclistx:       // ULEB128.
  case DW_FORM_rnglistx:       // ULEB128.
  case DW_FORM_GNU_addr_index: // ULEB128.
  case DW_FORM_GNU_str_index:  // ULEB128.
    return std::nullopt;

  case DW_FORM_ref_addr:
    if (Params)
      return Params.getRefAddrByteSize();
    return std::nullopt;

  case DW_FORM_flag:
  case DW_FORM_data1:
  case DW_FORM_ref1:
  case DW_FORM_strx1:
  case DW_FORM_addrx1:
    return 1;

  case DW_FORM_data2:
  case DW_FORM_ref2:
  case DW_FORM_strx2:
  case DW_FORM_addrx2:
    return 2;

  case DW_FORM_strx3:
  case DW_FORM_addrx3:
    return 3;

  case DW_FORM_data4:
  case DW_FORM_ref4:
  case DW_FORM_ref_sup4:
  case DW_FORM_strx4:
  case DW_FORM_addrx4:
    return 4;

  case DW_FORM_strp:
  case DW_FORM_GNU_ref_alt:
  case DW_FORM_GNU_strp_alt:
  case DW_FORM_line_strp:
  case DW_FORM_sec_offset:
  case DW_FORM_strp_sup:
    if (Params)
      return Params.getDwarfOffsetByteSize();
    return std::nullopt;

  case DW_FORM_data8:
  case DW_FORM_ref8:
  case DW_FORM_ref_sig8:
  case DW_FORM_ref_sup8:
    return 8;

  case DW_FORM_flag_present:
    return 0;

  case DW_FORM_data16:
    return 16;

  case DW_FORM_implicit_const:
    // The implicit value is stored in the abbreviation as a SLEB128, and
    // there no data in debug info.
    return 0;

  default:
    break;
  }
  return std::nullopt;
}

bool llvm::dwarf::isValidFormForVersion(Form F, unsigned Version,
                                        bool ExtensionsOk) {
  if (FormVendor(F) == DWARF_VENDOR_DWARF) {
    unsigned FV = FormVersion(F);
    return FV > 0 && FV <= Version;
  }
  return ExtensionsOk;
}

StringRef llvm::dwarf::RLEString(unsigned RLE) {
  switch (RLE) {
  default:
    return StringRef();
#define HANDLE_DW_RLE(ID, NAME)                                                \
  case DW_RLE_##NAME:                                                          \
    return "DW_RLE_" #NAME;
#include "llvm/BinaryFormat/Dwarf.def"
  }
}

StringRef (*const llvm::dwarf::EnumTraits<Tag>::StringFn)(unsigned) = TagString;
StringRef (*const llvm::dwarf::EnumTraits<Attribute>::StringFn)(unsigned) =
    AttributeString;
StringRef (*const llvm::dwarf::EnumTraits<Form>::StringFn)(unsigned) =
    FormEncodingString;
StringRef (*const llvm::dwarf::EnumTraits<LocationAtom>::StringFn)(unsigned) =
    OperationEncodingString;
StringRef (*const llvm::dwarf::EnumTraits<LineNumberOps>::StringFn)(unsigned) =
    LNStandardString;
StringRef (*const llvm::dwarf::EnumTraits<Index>::StringFn)(unsigned) =
    IndexString;
