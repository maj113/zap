//===- AnalysisDeclContext.h - Context for path sensitivity -----*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
/// \file
/// This file defines AnalysisDeclContext, which holds the per-function data
/// (the CFG and the analyses over it) for the analysis-based warnings.
//
//===----------------------------------------------------------------------===//

#ifndef LLVM_CLANG_ANALYSIS_ANALYSISDECLCONTEXT_H
#define LLVM_CLANG_ANALYSIS_ANALYSISDECLCONTEXT_H

#include "clang/AST/DeclBase.h"
#include "clang/Analysis/CFG.h"
#include "clang/Basic/LLVM.h"
#include <memory>

namespace clang {

class ASTContext;
class CFGReverseBlockReachabilityAnalysis;
class PostOrderCFGView;
class Stmt;

/// AnalysisDeclContext contains the context data for the function or block
/// under analysis.
class AnalysisDeclContext {
  const Decl *const D;

  std::unique_ptr<CFG> cfg;

  CFG::BuildOptions cfgBuildOptions;
  CFG::BuildOptions::ForcedBlkExprs *forcedBlkExprs = nullptr;

  bool builtCFG = false;
  std::unique_ptr<CFGReverseBlockReachabilityAnalysis> CFA;
  std::unique_ptr<PostOrderCFGView> PostOrder;

public:
  explicit AnalysisDeclContext(const Decl *D);
  ~AnalysisDeclContext();

  ASTContext &getASTContext() const { return D->getASTContext(); }

  const Decl *getDecl() const { return D; }

  CFG::BuildOptions &getCFGBuildOptions() { return cfgBuildOptions; }

  const CFG::BuildOptions &getCFGBuildOptions() const {
    return cfgBuildOptions;
  }

  /// \returns Whether we are adding exception handling edges from CallExprs.
  /// If this is false, then try/catch statements and blocks reachable from them
  /// can appear to be dead in the CFG, analysis passes must cope with that.
  bool getAddEHEdges() const { return cfgBuildOptions.AddEHEdges; }

  void registerForcedBlockExpression(const Stmt *stmt);
  const CFGBlock *getBlockForRegisteredExpression(const Stmt *stmt);

  /// \returns The body of the stored Decl \c D.
  Stmt *getBody() const;
  CFG *getCFG();

  CFGReverseBlockReachabilityAnalysis *getCFGReachablityAnalysis();

  /// \returns The post-order view of the CFG, built on first use, or nullptr
  /// if there is no CFG.
  PostOrderCFGView *getPostOrderCFGView();

  /// \returns Whether we have built a CFG for this analysis context.
  ///
  /// \note This doesn't correspond to whether or not a valid CFG exists, it
  /// corresponds to whether we *attempted* to build one.
  bool isCFGBuilt() const { return builtCFG; }
};

} // namespace clang

#endif // LLVM_CLANG_ANALYSIS_ANALYSISDECLCONTEXT_H
