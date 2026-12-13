//===--- GlobalDecl.cpp - Global declaration holder -------------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// GlobalDecl.h is included very widely, so these members are defined here to
// keep the OpenMP declaration hierarchy out of it.
//
//===----------------------------------------------------------------------===//

#include "clang/AST/GlobalDecl.h"

#include "clang/AST/DeclOpenMP.h"

using namespace clang;

GlobalDecl::GlobalDecl(const OMPDeclareReductionDecl *D) { Init(D); }
GlobalDecl::GlobalDecl(const OMPDeclareMapperDecl *D) { Init(D); }

