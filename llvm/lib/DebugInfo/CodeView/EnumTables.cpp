//===- EnumTables.cpp - Enum to string conversion tables ------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "llvm/DebugInfo/CodeView/EnumTables.h"
#include "llvm/ADT/Enum.h"
#include <type_traits>

using namespace llvm;
using namespace codeview;

#define CV_ENUM_CLASS_ENT(enum_class, enum)                                    \
  {{#enum}, std::underlying_type_t<enum_class>(enum_class::enum)}

#define CV_ENUM_ENT(ns, enum) {{#enum}, ns::enum}

namespace llvm {
namespace codeview {

EnumStrings<SymbolKind> getSymbolTypeNames() {
  constexpr EnumStringDef<SymbolKind> SymbolTypeNameDefs[] = {
#define CV_SYMBOL(enum, val) {{#enum}, enum},
#include "llvm/DebugInfo/CodeView/CodeViewSymbols.def"
#undef CV_SYMBOL
  };
  static constexpr auto SymbolTypeNames =
      BUILD_ENUM_STRINGS(SymbolTypeNameDefs);
  return SymbolTypeNames;
}

EnumStrings<TypeLeafKind> getTypeLeafNames() {
  constexpr EnumStringDef<TypeLeafKind> TypeLeafNameDefs[] = {
#define CV_TYPE(name, val) {{#name}, name},
#include "llvm/DebugInfo/CodeView/CodeViewTypes.def"
#undef CV_TYPE
  };
  static constexpr auto TypeLeafNames = BUILD_ENUM_STRINGS(TypeLeafNameDefs);
  return TypeLeafNames;
}

EnumStrings<uint16_t> getClassOptionNames() {
  constexpr EnumStringDef<uint16_t> ClassOptionNameDefs[] = {
      CV_ENUM_CLASS_ENT(ClassOptions, Packed),
      CV_ENUM_CLASS_ENT(ClassOptions, HasConstructorOrDestructor),
      CV_ENUM_CLASS_ENT(ClassOptions, HasOverloadedOperator),
      CV_ENUM_CLASS_ENT(ClassOptions, Nested),
      CV_ENUM_CLASS_ENT(ClassOptions, ContainsNestedClass),
      CV_ENUM_CLASS_ENT(ClassOptions, HasOverloadedAssignmentOperator),
      CV_ENUM_CLASS_ENT(ClassOptions, HasConversionOperator),
      CV_ENUM_CLASS_ENT(ClassOptions, ForwardReference),
      CV_ENUM_CLASS_ENT(ClassOptions, Scoped),
      CV_ENUM_CLASS_ENT(ClassOptions, HasUniqueName),
      CV_ENUM_CLASS_ENT(ClassOptions, Sealed),
      CV_ENUM_CLASS_ENT(ClassOptions, Intrinsic),
  };
  static constexpr auto ClassOptionNames =
      BUILD_ENUM_STRINGS(ClassOptionNameDefs);
  return ClassOptionNames;
}

EnumStrings<uint8_t> getMemberAccessNames() {
  constexpr EnumStringDef<uint8_t> MemberAccessNameDefs[] = {
      CV_ENUM_CLASS_ENT(MemberAccess, None),
      CV_ENUM_CLASS_ENT(MemberAccess, Private),
      CV_ENUM_CLASS_ENT(MemberAccess, Protected),
      CV_ENUM_CLASS_ENT(MemberAccess, Public),
  };
  static constexpr auto MemberAccessNames =
      BUILD_ENUM_STRINGS(MemberAccessNameDefs);
  return MemberAccessNames;
}

EnumStrings<uint16_t> getMethodOptionNames() {
  constexpr EnumStringDef<uint16_t> MethodOptionNameDefs[] = {
      CV_ENUM_CLASS_ENT(MethodOptions, Pseudo),
      CV_ENUM_CLASS_ENT(MethodOptions, NoInherit),
      CV_ENUM_CLASS_ENT(MethodOptions, NoConstruct),
      CV_ENUM_CLASS_ENT(MethodOptions, CompilerGenerated),
      CV_ENUM_CLASS_ENT(MethodOptions, Sealed),
  };
  static constexpr auto MethodOptionNames =
      BUILD_ENUM_STRINGS(MethodOptionNameDefs);
  return MethodOptionNames;
}

EnumStrings<uint16_t> getMemberKindNames() {
  constexpr EnumStringDef<uint16_t> MemberKindNameDefs[] = {
      CV_ENUM_CLASS_ENT(MethodKind, Vanilla),
      CV_ENUM_CLASS_ENT(MethodKind, Virtual),
      CV_ENUM_CLASS_ENT(MethodKind, Static),
      CV_ENUM_CLASS_ENT(MethodKind, Friend),
      CV_ENUM_CLASS_ENT(MethodKind, IntroducingVirtual),
      CV_ENUM_CLASS_ENT(MethodKind, PureVirtual),
      CV_ENUM_CLASS_ENT(MethodKind, PureIntroducingVirtual),
  };
  static constexpr auto MemberKindNames =
      BUILD_ENUM_STRINGS(MemberKindNameDefs);
  return MemberKindNames;
}

EnumStrings<uint8_t> getPtrKindNames() {
  constexpr EnumStringDef<uint8_t> PtrKindNameDefs[] = {
      CV_ENUM_CLASS_ENT(PointerKind, Near16),
      CV_ENUM_CLASS_ENT(PointerKind, Far16),
      CV_ENUM_CLASS_ENT(PointerKind, Huge16),
      CV_ENUM_CLASS_ENT(PointerKind, BasedOnSegment),
      CV_ENUM_CLASS_ENT(PointerKind, BasedOnValue),
      CV_ENUM_CLASS_ENT(PointerKind, BasedOnSegmentValue),
      CV_ENUM_CLASS_ENT(PointerKind, BasedOnAddress),
      CV_ENUM_CLASS_ENT(PointerKind, BasedOnSegmentAddress),
      CV_ENUM_CLASS_ENT(PointerKind, BasedOnType),
      CV_ENUM_CLASS_ENT(PointerKind, BasedOnSelf),
      CV_ENUM_CLASS_ENT(PointerKind, Near32),
      CV_ENUM_CLASS_ENT(PointerKind, Far32),
      CV_ENUM_CLASS_ENT(PointerKind, Near64),
  };
  static constexpr auto PtrKindNames = BUILD_ENUM_STRINGS(PtrKindNameDefs);
  return PtrKindNames;
}

EnumStrings<uint8_t> getPtrModeNames() {
  constexpr EnumStringDef<uint8_t> PtrModeNameDefs[] = {
      CV_ENUM_CLASS_ENT(PointerMode, Pointer),
      CV_ENUM_CLASS_ENT(PointerMode, LValueReference),
      CV_ENUM_CLASS_ENT(PointerMode, PointerToDataMember),
      CV_ENUM_CLASS_ENT(PointerMode, PointerToMemberFunction),
      CV_ENUM_CLASS_ENT(PointerMode, RValueReference),
  };
  static constexpr auto PtrModeNames = BUILD_ENUM_STRINGS(PtrModeNameDefs);
  return PtrModeNames;
}

EnumStrings<uint16_t> getPtrMemberRepNames() {
  constexpr EnumStringDef<uint16_t> PtrMemberRepNameDefs[] = {
      CV_ENUM_CLASS_ENT(PointerToMemberRepresentation, Unknown),
      CV_ENUM_CLASS_ENT(PointerToMemberRepresentation, SingleInheritanceData),
      CV_ENUM_CLASS_ENT(PointerToMemberRepresentation, MultipleInheritanceData),
      CV_ENUM_CLASS_ENT(PointerToMemberRepresentation, VirtualInheritanceData),
      CV_ENUM_CLASS_ENT(PointerToMemberRepresentation, GeneralData),
      CV_ENUM_CLASS_ENT(PointerToMemberRepresentation,
                        SingleInheritanceFunction),
      CV_ENUM_CLASS_ENT(PointerToMemberRepresentation,
                        MultipleInheritanceFunction),
      CV_ENUM_CLASS_ENT(PointerToMemberRepresentation,
                        VirtualInheritanceFunction),
      CV_ENUM_CLASS_ENT(PointerToMemberRepresentation, GeneralFunction),
  };
  static constexpr auto PtrMemberRepNames =
      BUILD_ENUM_STRINGS(PtrMemberRepNameDefs);
  return PtrMemberRepNames;
}

EnumStrings<uint16_t> getTypeModifierNames() {
  constexpr EnumStringDef<uint16_t> TypeModifierNameDefs[] = {
      CV_ENUM_CLASS_ENT(ModifierOptions, Const),
      CV_ENUM_CLASS_ENT(ModifierOptions, Volatile),
      CV_ENUM_CLASS_ENT(ModifierOptions, Unaligned),
  };
  static constexpr auto TypeModifierNames =
      BUILD_ENUM_STRINGS(TypeModifierNameDefs);
  return TypeModifierNames;
}

EnumStrings<uint8_t> getCallingConventions() {
  constexpr EnumStringDef<uint8_t> CallingConventionDefs[] = {
      CV_ENUM_CLASS_ENT(CallingConvention, NearC),
      CV_ENUM_CLASS_ENT(CallingConvention, FarC),
      CV_ENUM_CLASS_ENT(CallingConvention, NearPascal),
      CV_ENUM_CLASS_ENT(CallingConvention, FarPascal),
      CV_ENUM_CLASS_ENT(CallingConvention, NearFast),
      CV_ENUM_CLASS_ENT(CallingConvention, FarFast),
      CV_ENUM_CLASS_ENT(CallingConvention, NearStdCall),
      CV_ENUM_CLASS_ENT(CallingConvention, FarStdCall),
      CV_ENUM_CLASS_ENT(CallingConvention, NearSysCall),
      CV_ENUM_CLASS_ENT(CallingConvention, FarSysCall),
      CV_ENUM_CLASS_ENT(CallingConvention, ThisCall),
      CV_ENUM_CLASS_ENT(CallingConvention, MipsCall),
      CV_ENUM_CLASS_ENT(CallingConvention, Generic),
      CV_ENUM_CLASS_ENT(CallingConvention, AlphaCall),
      CV_ENUM_CLASS_ENT(CallingConvention, PpcCall),
      CV_ENUM_CLASS_ENT(CallingConvention, SHCall),
      CV_ENUM_CLASS_ENT(CallingConvention, ArmCall),
      CV_ENUM_CLASS_ENT(CallingConvention, AM33Call),
      CV_ENUM_CLASS_ENT(CallingConvention, TriCall),
      CV_ENUM_CLASS_ENT(CallingConvention, SH5Call),
      CV_ENUM_CLASS_ENT(CallingConvention, M32RCall),
      CV_ENUM_CLASS_ENT(CallingConvention, ClrCall),
      CV_ENUM_CLASS_ENT(CallingConvention, Inline),
      CV_ENUM_CLASS_ENT(CallingConvention, NearVector),
      CV_ENUM_CLASS_ENT(CallingConvention, Swift),
  };
  static constexpr auto CallingConventions =
      BUILD_ENUM_STRINGS(CallingConventionDefs);
  return CallingConventions;
}

EnumStrings<uint8_t> getFunctionOptionEnum() {
  constexpr EnumStringDef<uint8_t> FunctionOptionEnumDefs[] = {
      CV_ENUM_CLASS_ENT(FunctionOptions, CxxReturnUdt),
      CV_ENUM_CLASS_ENT(FunctionOptions, Constructor),
      CV_ENUM_CLASS_ENT(FunctionOptions, ConstructorWithVirtualBases),
  };
  static constexpr auto FunctionOptionEnum =
      BUILD_ENUM_STRINGS(FunctionOptionEnumDefs);
  return FunctionOptionEnum;
}

EnumStrings<uint16_t> getLabelTypeEnum() {
  constexpr EnumStringDef<uint16_t> LabelTypeEnumDefs[] = {
      CV_ENUM_CLASS_ENT(LabelType, Near),
      CV_ENUM_CLASS_ENT(LabelType, Far),
  };
  static constexpr auto LabelTypeEnum = BUILD_ENUM_STRINGS(LabelTypeEnumDefs);
  return LabelTypeEnum;
}

} // end namespace codeview
} // end namespace llvm
