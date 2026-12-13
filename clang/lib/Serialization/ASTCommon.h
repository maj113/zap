//===- ASTCommon.h - Common stuff for ASTReader/ASTWriter -*- C++ -*-=========//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
//  This file defines common functions that both ASTReader and ASTWriter use.
//
//===----------------------------------------------------------------------===//

#ifndef LLVM_CLANG_LIB_SERIALIZATION_ASTCOMMON_H
#define LLVM_CLANG_LIB_SERIALIZATION_ASTCOMMON_H

#include "clang/AST/ASTContext.h"
#include "clang/AST/DeclFriend.h"
#include "clang/Basic/LLVM.h"
#include "clang/Serialization/ASTBitCodes.h"

namespace clang {

namespace serialization {

enum class DeclUpdateKind {
  CXXAddedImplicitMember,
  CXXAddedAnonymousNamespace,
  CXXAddedFunctionDefinition,
  CXXAddedVarDefinition,
  CXXPointOfInstantiation,
  CXXInstantiatedClassDefinition,
  CXXInstantiatedDefaultArgument,
  CXXInstantiatedDefaultMemberInitializer,
  CXXResolvedDtorDelete,
  CXXResolvedExceptionSpec,
  CXXDeducedReturnType,
  DeclMarkedUsed,
  ManglingNumber,
  StaticLocalNumber,
  AddedAttrToRecord,
  CXXResolvedDtorGlobDelete,
  CXXResolvedDtorArrayDelete,
  CXXResolvedDtorGlobArrayDelete
};

TypeIdx TypeIdxFromBuiltin(const BuiltinType *BT);

unsigned ComputeHash(Selector Sel);

/// Retrieve the "definitive" declaration that provides all of the
/// visible entries for the given declaration context, if there is one.
///
/// The "definitive" declaration is the only place where we need to look to
/// find information about the declarations within the given declaration
/// context. For example, C++ and Objective-C classes, C structs/unions, and
/// Objective-C protocols, categories, and extensions are all defined in a
/// single place in the source code, so they have definitive declarations
/// associated with them. C++ namespaces, on the other hand, can have
/// multiple definitions.
const DeclContext *getDefinitiveDeclContext(const DeclContext *DC);

/// Determine whether the given declaration kind is redeclarable.
bool isRedeclarableDeclKind(unsigned Kind);

} // namespace serialization

} // namespace clang

#endif
