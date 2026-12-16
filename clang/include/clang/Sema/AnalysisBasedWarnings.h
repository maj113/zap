//=- AnalysisBasedWarnings.h - Sema warnings based on libAnalysis -*- C++ -*-=//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// This file defines AnalysisBasedWarnings, a worker object used by Sema
// that issues warnings based on dataflow-analysis.
//===----------------------------------------------------------------------===//

#ifndef LLVM_CLANG_SEMA_ANALYSISBASEDWARNINGS_H
#define LLVM_CLANG_SEMA_ANALYSISBASEDWARNINGS_H

#include "clang/AST/Decl.h"
#include "clang/Sema/ScopeInfo.h"
#include <memory>

namespace clang {

class AnalysisDeclContext;
class Decl;
class FunctionDecl;
class QualType;
class Sema;
class VarDecl;
namespace sema {
  class FunctionScopeInfo;
  class SemaPPCallbacks;
}

namespace sema {

class AnalysisBasedWarnings {
public:
  class Policy {
    friend class AnalysisBasedWarnings;
    friend class SemaPPCallbacks;
    // The warnings to run.
    LLVM_PREFERRED_TYPE(bool)
    unsigned enableCheckFallThrough : 1;
    LLVM_PREFERRED_TYPE(bool)
    unsigned enableCheckUnreachable : 1;
    LLVM_PREFERRED_TYPE(bool)
    unsigned enableThreadSafetyAnalysis : 1;
  public:
    Policy();
    void disableCheckFallThrough() { enableCheckFallThrough = 0; }
  };

private:
  Sema &S;

  enum VisitFlag { NotVisited = 0, Visited = 1, Pending = 2 };
  llvm::DenseMap<const FunctionDecl*, VisitFlag> VisitedFD;
  /// The diagnostics registered for each variable, in registration order.
  llvm::DenseMap<VarDecl *, SmallVector<PossiblyUnreachableDiag, 1>>
      VarDeclPossiblyUnreachableDiags;

  Policy PolicyOverrides;
  void clearOverrides();

  /// Caches results for getPolicyInEffectAt().
  /// Flushed whenever a diagnostic pragma changes severities.
  llvm::DenseMap<const void *, Policy>
      PolicyCache[static_cast<unsigned>(DiagStateSystemClass::NUM_CLASSES)];

public:
  AnalysisBasedWarnings(Sema &s);
  ~AnalysisBasedWarnings();

  void IssueWarnings(Policy P, FunctionScopeInfo *fscope,
                     const Decl *D, QualType BlockType);

  void registerVarDeclWarning(VarDecl *VD, PossiblyUnreachableDiag PUD);

  void issueWarningsForRegisteredVarDecl(VarDecl *VD);

  // Gets the default policy which is in effect at the given source location.
  Policy getPolicyInEffectAt(SourceLocation Loc);

  // Get the policies we may want to override due to things like #pragma clang
  // diagnostic handling. If a caller sets any of these policies to true, that
  // will override the policy used to issue warnings.
  Policy &getPolicyOverrides() { return PolicyOverrides; }

  /// Drop cached getPolicyInEffectAt() results (diagnostic state changed).
  void clearPolicyCache();
};

} // namespace sema
} // namespace clang

#endif
