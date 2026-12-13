//===--- SemaModule.cpp - Semantic Analysis for Modules -------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
//  This file implements the module-related helpers that Sema keeps.
//
//===----------------------------------------------------------------------===//

#include "clang/AST/ASTConsumer.h"
#include "clang/Lex/HeaderSearch.h"
#include "clang/Lex/Preprocessor.h"
#include "clang/Sema/SemaInternal.h"

using namespace clang;
using namespace sema;

void Sema::createImplicitModuleImportForErrorRecovery(SourceLocation Loc,
                                                      Module *Mod) {
  // Bail if we're not allowed to implicitly import a module here.
  if (isSFINAEContext() || !getLangOpts().ModulesErrorRecovery ||
      VisibleModules.isVisible(Mod))
    return;

  // Create the implicit import declaration.
  TranslationUnitDecl *TU = getASTContext().getTranslationUnitDecl();
  ImportDecl *ImportD = ImportDecl::CreateImplicit(getASTContext(), TU,
                                                   Loc, Mod, Loc);
  TU->addDecl(ImportD);
  Consumer.HandleImplicitImportDecl(ImportD);

  // Make the module visible.
  getModuleLoader().makeModuleVisible(Mod, Module::AllVisible, Loc);
  VisibleModules.setVisible(Mod, Loc);
}

bool Sema::isFromSameSingleIncludeHeader(const Decl *PrevD,
                                         SourceLocation NewLoc) {
  if (!PrevD->isFromASTFile())
    return false;
  SourceLocation PrevLoc = PrevD->getLocation();
  if (!PrevLoc.isValid() || !NewLoc.isValid())
    return false;
  SourceManager &SM = getSourceManager();
  auto [PrevFileID, PrevOffset] = SM.getDecomposedExpansionLoc(PrevLoc);
  auto [NewFileID, NewOffset] = SM.getDecomposedExpansionLoc(NewLoc);
  if (PrevOffset != NewOffset)
    return false;
  OptionalFileEntryRef PrevFileRef = SM.getFileEntryRefForID(PrevFileID),
                       NewFileRef = SM.getFileEntryRefForID(NewFileID);
  if (*PrevFileRef != *NewFileRef)
    return false;
  const HeaderFileInfo *HFI =
      getPreprocessor().getHeaderSearchInfo().getExistingFileInfo(*PrevFileRef);
  return (HFI->isPragmaOnce || HFI->isImport ||
          HFI->LazyControllingMacro.isValid());
}
