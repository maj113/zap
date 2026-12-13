//===--- EHPersonality.cpp - Shared EH personality descriptions -----------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "clang/CodeGenUtils/EHPersonality.h"
#include "clang/AST/Decl.h"
#include "clang/Basic/CodeGenOptions.h"
#include "clang/Basic/LangOptions.h"
#include "clang/Basic/TargetInfo.h"

namespace clang::CodeGenUtils {

const EHPersonality EHPersonality::GNU_C = {"__gcc_personality_v0"};
const EHPersonality EHPersonality::GNU_C_SJLJ = {"__gcc_personality_sj0"};
const EHPersonality EHPersonality::GNU_C_SEH = {"__gcc_personality_seh0"};
const EHPersonality EHPersonality::GNU_CPlusPlus = {"__gxx_personality_v0"};
const EHPersonality EHPersonality::GNU_CPlusPlus_SJLJ = {
    "__gxx_personality_sj0"};
const EHPersonality EHPersonality::GNU_CPlusPlus_SEH = {
    "__gxx_personality_seh0"};
const EHPersonality EHPersonality::MSVC_except_handler = {"_except_handler3"};
const EHPersonality EHPersonality::MSVC_C_specific_handler = {
    "__C_specific_handler"};
const EHPersonality EHPersonality::MSVC_CxxFrameHandler3 = {
    "__CxxFrameHandler3"};
const EHPersonality EHPersonality::MSVC_CxxFrameHandler4 = {
    "__CxxFrameHandler4"};

static const EHPersonality &
getMSVCCXXPersonality(const TargetInfo &Target, const CodeGenOptions &CGOpts) {
  if (CGOpts.MicrosoftCXXEH4 &&
      Target.getTriple().getArch() == llvm::Triple::x86_64)
    return EHPersonality::MSVC_CxxFrameHandler4;
  return EHPersonality::MSVC_CxxFrameHandler3;
}

static const EHPersonality &getCPersonality(const TargetInfo &Target,
                                            const CodeGenOptions &CGOpts) {
  const llvm::Triple &T = Target.getTriple();
  if (T.isWindowsMSVCEnvironment())
    return getMSVCCXXPersonality(Target, CGOpts);
  if (CGOpts.hasSjLjExceptions())
    return EHPersonality::GNU_C_SJLJ;
  if (CGOpts.hasDWARFExceptions())
    return EHPersonality::GNU_C;
  if (CGOpts.hasSEHExceptions())
    return EHPersonality::GNU_C_SEH;
  return EHPersonality::GNU_C;
}

static const EHPersonality &getCXXEHPersonality(const TargetInfo &Target,
                                                const CodeGenOptions &CGOpts) {
  const llvm::Triple &T = Target.getTriple();
  if (T.isWindowsMSVCEnvironment())
    return getMSVCCXXPersonality(Target, CGOpts);
  if (CGOpts.hasSjLjExceptions())
    return EHPersonality::GNU_CPlusPlus_SJLJ;
  if (CGOpts.hasDWARFExceptions())
    return EHPersonality::GNU_CPlusPlus;
  if (CGOpts.hasSEHExceptions())
    return EHPersonality::GNU_CPlusPlus_SEH;
  return EHPersonality::GNU_CPlusPlus;
}

static const EHPersonality &getSEHPersonalityMSVC(const llvm::Triple &T) {
  if (T.getArch() == llvm::Triple::x86)
    return EHPersonality::MSVC_except_handler;
  return EHPersonality::MSVC_C_specific_handler;
}

const EHPersonality &getEHPersonality(const TargetInfo &Target,
                                      const LangOptions &LangOpts,
                                      const CodeGenOptions &CGOpts,
                                      const FunctionDecl *FD) {
  // Functions using SEH get an SEH personality.
  if (FD && FD->usesSEHTry())
    return getSEHPersonalityMSVC(Target.getTriple());

  return LangOpts.CPlusPlus ? getCXXEHPersonality(Target, CGOpts)
                            : getCPersonality(Target, CGOpts);
}

} // namespace clang::CodeGenUtils
