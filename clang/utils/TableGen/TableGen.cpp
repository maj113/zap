//===-- TableGen.cpp - Top-Level TableGen implementation for Clang --------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// This file contains the main function for Clang's TableGen.
//
//===----------------------------------------------------------------------===//

#include "ASTTableGen.h"
#include "TableGenBackends.h" // Declares all backends.
#include "llvm/ADT/STLExtras.h"
#include "llvm/Support/ManagedStatic.h"
#include "llvm/Support/PrettyStackTrace.h"
#include "llvm/Support/Signals.h"
#include "llvm/TableGen/Main.h"
#include "llvm/TableGen/Record.h"

using namespace llvm;
using namespace clang;

enum ActionType {
  PrintRecords,
  DumpJSON,
  GenClangAttrClasses,
  GenClangAttrParserStringSwitches,
  GenClangAttrSubjectMatchRulesParserStringSwitches,
  GenClangAttrImpl,
  GenClangAttrList,
  GenClangAttrSubjectMatchRuleList,
  GenClangAttrPCHRead,
  GenClangAttrPCHWrite,
  GenClangRegularKeywordAttributeInfo,
  GenClangAttrHasAttributeImpl,
  GenClangAttrSpellingListIndex,
  GenClangAttrASTVisitor,
  GenClangAttrTemplateInstantiate,
  GenClangAttrParsedAttrList,
  GenClangAttrParsedAttrImpl,
  GenClangAttrParsedAttrKinds,
  GenClangAttrIsTypeDependent,
  GenClangAttrTextNodeDump,
  GenClangAttrNodeTraverse,
  GenClangBasicReader,
  GenClangBasicWriter,
  GenClangBuiltins,
  GenClangBuiltinTemplates,
  GenClangDiagsCompatIDs,
  GenClangDiagsDefs,
  GenClangDiagsEnums,
  GenClangDiagGroups,
  GenClangDiagsIndexName,
  GenClangDiagsDescriptions,
  GenClangDiagsInterface,
  GenClangCommentNodes,
  GenClangDeclNodes,
  GenClangStmtNodes,
  GenClangTypeNodes,
  GenClangTypeReader,
  GenClangTypeWriter,
  GenClangOpcodes,
  GenClangCommentHTMLTags,
  GenClangCommentHTMLTagsProperties,
  GenClangCommentHTMLNamedCharacterReferences,
  GenClangCommentCommandInfo,
  GenClangCommentCommandList,
  GenCXX11AttributeInfo,
  GenAttributeSpellingList,
  GenArmNeon,
  GenArmFP16,
  GenArmBF16,
  GenArmVectorType,
  GenArmNeonSema,
  GenArmImmCheckTypes,
  GenArmSveHeader,
  GenArmSveBuiltins,
  GenArmSveBuiltinCG,
  GenArmSveTypeFlags,
  GenArmSveRangeChecks,
  GenArmSveStreamingAttrs,
  GenArmSmeHeader,
  GenArmSmeBuiltins,
  GenArmSmeBuiltinCG,
  GenArmSmeRangeChecks,
  GenArmSmeStreamingAttrs,
  GenArmSmeBuiltinZAState,
  GenClangBuiltinTraits
};

namespace {
// The action options (-print-records is the default) and what they run.
const struct {
  StringRef Name;
  ActionType Action;
} Actions[] = {
        {"print-records", PrintRecords},
        {"dump-json", DumpJSON},
        {"gen-clang-attr-classes", GenClangAttrClasses},
        {"gen-clang-attr-parser-string-switches", GenClangAttrParserStringSwitches},
        {"gen-clang-attr-subject-match-rules-parser-string-switches", GenClangAttrSubjectMatchRulesParserStringSwitches},
        {"gen-clang-attr-impl", GenClangAttrImpl},
        {"gen-clang-attr-list", GenClangAttrList},
        {"gen-clang-attr-subject-match-rule-list", GenClangAttrSubjectMatchRuleList},
        {"gen-clang-attr-pch-read", GenClangAttrPCHRead},
        {"gen-clang-attr-pch-write", GenClangAttrPCHWrite},
        {"gen-clang-regular-keyword-attr-info", GenClangRegularKeywordAttributeInfo},
        {"gen-clang-attr-has-attribute-impl", GenClangAttrHasAttributeImpl},
        {"gen-clang-attr-spelling-index", GenClangAttrSpellingListIndex},
        {"gen-clang-attr-ast-visitor", GenClangAttrASTVisitor},
        {"gen-clang-attr-template-instantiate", GenClangAttrTemplateInstantiate},
        {"gen-clang-attr-parsed-attr-list", GenClangAttrParsedAttrList},
        {"gen-clang-attr-parsed-attr-impl", GenClangAttrParsedAttrImpl},
        {"gen-clang-attr-parsed-attr-kinds", GenClangAttrParsedAttrKinds},
        {"gen-clang-attr-is-type-dependent", GenClangAttrIsTypeDependent},
        {"gen-clang-attr-text-node-dump", GenClangAttrTextNodeDump},
        {"gen-clang-attr-node-traverse", GenClangAttrNodeTraverse},
        {"gen-clang-builtins", GenClangBuiltins},
        {"gen-clang-builtin-templates", GenClangBuiltinTemplates},
        {"gen-clang-diags-compat-ids", GenClangDiagsCompatIDs},
        {"gen-clang-diags-defs", GenClangDiagsDefs},
        {"gen-clang-diags-enums", GenClangDiagsEnums},
        {"gen-clang-diag-groups", GenClangDiagGroups},
        {"gen-clang-diags-index-name", GenClangDiagsIndexName},
        {"gen-clang-diags-descriptions", GenClangDiagsDescriptions},
        {"gen-clang-diags-iface", GenClangDiagsInterface},
        {"gen-clang-basic-reader", GenClangBasicReader},
        {"gen-clang-basic-writer", GenClangBasicWriter},
        {"gen-clang-comment-nodes", GenClangCommentNodes},
        {"gen-clang-decl-nodes", GenClangDeclNodes},
        {"gen-clang-stmt-nodes", GenClangStmtNodes},
        {"gen-clang-type-nodes", GenClangTypeNodes},
        {"gen-clang-type-reader", GenClangTypeReader},
        {"gen-clang-type-writer", GenClangTypeWriter},
        {"gen-clang-opcodes", GenClangOpcodes},
        {"gen-clang-comment-html-tags", GenClangCommentHTMLTags},
        {"gen-clang-comment-html-tags-properties", GenClangCommentHTMLTagsProperties},
        {"gen-clang-comment-html-named-character-references", GenClangCommentHTMLNamedCharacterReferences},
        {"gen-clang-comment-command-info", GenClangCommentCommandInfo},
        {"gen-clang-comment-command-list", GenClangCommentCommandList},
        {"gen-cxx11-attribute-info", GenCXX11AttributeInfo},
        {"gen-attribute-spelling-list", GenAttributeSpellingList},
        {"gen-arm-neon", GenArmNeon},
        {"gen-arm-fp16", GenArmFP16},
        {"gen-arm-bf16", GenArmBF16},
        {"gen-arm-vector-type", GenArmVectorType},
        {"gen-arm-neon-sema", GenArmNeonSema},
        {"gen-arm-immcheck-types", GenArmImmCheckTypes},
        {"gen-arm-sve-header", GenArmSveHeader},
        {"gen-arm-sve-builtins", GenArmSveBuiltins},
        {"gen-arm-sve-builtin-codegen", GenArmSveBuiltinCG},
        {"gen-arm-sve-typeflags", GenArmSveTypeFlags},
        {"gen-arm-sve-sema-rangechecks", GenArmSveRangeChecks},
        {"gen-arm-sve-streaming-attrs", GenArmSveStreamingAttrs},
        {"gen-arm-sme-header", GenArmSmeHeader},
        {"gen-arm-sme-builtins", GenArmSmeBuiltins},
        {"gen-arm-sme-builtin-codegen", GenArmSmeBuiltinCG},
        {"gen-arm-sme-sema-rangechecks", GenArmSmeRangeChecks},
        {"gen-arm-sme-streaming-attrs", GenArmSmeStreamingAttrs},
        {"gen-arm-sme-builtin-za-state", GenArmSmeBuiltinZAState},
        {"gen-clang-builtin-traits", GenClangBuiltinTraits}};

bool ClangTableGenMain(raw_ostream &OS, const RecordKeeper &Records) {
  ActionType Action = PrintRecords;
  if (StringRef Name = TableGen::getAction(); !Name.empty()) {
    const auto *It =
        llvm::find_if(Actions, [&](const auto &A) { return A.Name == Name; });
    if (It == std::end(Actions)) {
      errs() << "clang-tblgen: unknown action -" << Name << "\n";
      return true;
    }
    Action = It->Action;
  }
  switch (Action) {
  case PrintRecords:
    OS << Records;           // No argument, dump all contents
    break;
  case DumpJSON:
    EmitJSON(Records, OS);
    break;
  case GenClangAttrClasses:
    EmitClangAttrClass(Records, OS);
    break;
  case GenClangAttrParserStringSwitches:
    EmitClangAttrParserStringSwitches(Records, OS);
    break;
  case GenClangAttrSubjectMatchRulesParserStringSwitches:
    EmitClangAttrSubjectMatchRulesParserStringSwitches(Records, OS);
    break;
  case GenCXX11AttributeInfo:
    EmitCXX11AttributeInfo(Records, OS);
    break;
  case GenAttributeSpellingList:
    EmitAttributeSpellingList(Records, OS);
    break;
  case GenClangAttrImpl:
    EmitClangAttrImpl(Records, OS);
    break;
  case GenClangAttrList:
    EmitClangAttrList(Records, OS);
    break;
  case GenClangAttrSubjectMatchRuleList:
    EmitClangAttrSubjectMatchRuleList(Records, OS);
    break;
  case GenClangAttrPCHRead:
    EmitClangAttrPCHRead(Records, OS);
    break;
  case GenClangAttrPCHWrite:
    EmitClangAttrPCHWrite(Records, OS);
    break;
  case GenClangRegularKeywordAttributeInfo:
    EmitClangRegularKeywordAttributeInfo(Records, OS);
    break;
  case GenClangAttrHasAttributeImpl:
    EmitClangAttrHasAttrImpl(Records, OS);
    break;
  case GenClangAttrSpellingListIndex:
    EmitClangAttrSpellingListIndex(Records, OS);
    break;
  case GenClangAttrASTVisitor:
    EmitClangAttrASTVisitor(Records, OS);
    break;
  case GenClangAttrTemplateInstantiate:
    EmitClangAttrTemplateInstantiate(Records, OS);
    break;
  case GenClangAttrParsedAttrList:
    EmitClangAttrParsedAttrList(Records, OS);
    break;
  case GenClangAttrParsedAttrImpl:
    EmitClangAttrParsedAttrImpl(Records, OS);
    break;
  case GenClangAttrParsedAttrKinds:
    EmitClangAttrParsedAttrKinds(Records, OS);
    break;
  case GenClangAttrIsTypeDependent:
    EmitClangAttrIsTypeDependent(Records, OS);
    break;
  case GenClangAttrTextNodeDump:
    EmitClangAttrTextNodeDump(Records, OS);
    break;
  case GenClangAttrNodeTraverse:
    EmitClangAttrNodeTraverse(Records, OS);
    break;
  case GenClangBuiltins:
    EmitClangBuiltins(Records, OS);
    break;
  case GenClangBuiltinTemplates:
    EmitClangBuiltinTemplates(Records, OS);
    break;
  case GenClangDiagsCompatIDs:
    EmitClangDiagsCompatIDs(Records, OS, ClangComponent);
    break;
  case GenClangDiagsDefs:
    EmitClangDiagsDefs(Records, OS, ClangComponent);
    break;
  case GenClangDiagsEnums:
    EmitClangDiagsEnums(Records, OS, ClangComponent);
    break;
  case GenClangDiagGroups:
    EmitClangDiagGroups(Records, OS);
    break;
  case GenClangDiagsIndexName:
    EmitClangDiagsIndexName(Records, OS);
    break;
  case GenClangDiagsDescriptions:
    EmitClangDiagsDescriptions(Records, OS);
    break;
  case GenClangDiagsInterface:
    EmitClangDiagsInterface(OS, ClangComponent);
    break;
  case GenClangCommentNodes:
    EmitClangASTNodes(Records, OS, CommentNodeClassName, "");
    break;
  case GenClangDeclNodes:
    EmitClangASTNodes(Records, OS, DeclNodeClassName, "Decl",
                      DeclContextNodeClassName);
    EmitClangDeclContext(Records, OS);
    break;
  case GenClangStmtNodes:
    EmitClangASTNodes(Records, OS, StmtNodeClassName, "");
    break;
  case GenClangTypeNodes:
    EmitClangTypeNodes(Records, OS);
    break;
  case GenClangTypeReader:
    EmitClangTypeReader(Records, OS);
    break;
  case GenClangTypeWriter:
    EmitClangTypeWriter(Records, OS);
    break;
  case GenClangBasicReader:
    EmitClangBasicReader(Records, OS);
    break;
  case GenClangBasicWriter:
    EmitClangBasicWriter(Records, OS);
    break;
  case GenClangOpcodes:
    EmitClangOpcodes(Records, OS);
    break;
  case GenClangCommentHTMLTags:
    EmitClangCommentHTMLTags(Records, OS);
    break;
  case GenClangCommentHTMLTagsProperties:
    EmitClangCommentHTMLTagsProperties(Records, OS);
    break;
  case GenClangCommentHTMLNamedCharacterReferences:
    EmitClangCommentHTMLNamedCharacterReferences(Records, OS);
    break;
  case GenClangCommentCommandInfo:
    EmitClangCommentCommandInfo(Records, OS);
    break;
  case GenClangCommentCommandList:
    EmitClangCommentCommandList(Records, OS);
    break;
  case GenArmNeon:
    EmitNeon(Records, OS);
    break;
  case GenArmFP16:
    EmitFP16(Records, OS);
    break;
  case GenArmVectorType:
    EmitVectorTypes(Records, OS);
    break;
  case GenArmBF16:
    EmitBF16(Records, OS);
    break;
  case GenArmNeonSema:
    EmitNeonSema(Records, OS);
    break;
  case GenArmImmCheckTypes:
    EmitImmCheckTypes(Records, OS);
    break;
  case GenArmSveHeader:
    EmitSveHeader(Records, OS);
    break;
  case GenArmSveBuiltins:
    EmitSveBuiltins(Records, OS);
    break;
  case GenArmSveBuiltinCG:
    EmitSveBuiltinCG(Records, OS);
    break;
  case GenArmSveTypeFlags:
    EmitSveTypeFlags(Records, OS);
    break;
  case GenArmSveRangeChecks:
    EmitSveRangeChecks(Records, OS);
    break;
  case GenArmSveStreamingAttrs:
    EmitSveStreamingAttrs(Records, OS);
    break;
  case GenArmSmeHeader:
    EmitSmeHeader(Records, OS);
    break;
  case GenArmSmeBuiltins:
    EmitSmeBuiltins(Records, OS);
    break;
  case GenArmSmeBuiltinCG:
    EmitSmeBuiltinCG(Records, OS);
    break;
  case GenArmSmeRangeChecks:
    EmitSmeRangeChecks(Records, OS);
    break;
  case GenArmSmeStreamingAttrs:
    EmitSmeStreamingAttrs(Records, OS);
    break;
  case GenArmSmeBuiltinZAState:
    EmitSmeBuiltinZAState(Records, OS);
    break;
  case GenClangBuiltinTraits:
    EmitClangBuiltinTraits(Records, OS);
    break;
  }

  return false;
}
}

int main(int argc, char **argv) {
  sys::PrintStackTraceOnErrorSignal(argv[0]);
  PrettyStackTraceProgram X(argc, argv);

  llvm_shutdown_obj Y;

  return TableGenMain(argc, argv, &ClangTableGenMain);
}

#ifdef __has_feature
#if __has_feature(address_sanitizer)
#include <sanitizer/lsan_interface.h>
// Disable LeakSanitizer for this binary as it has too many leaks that are not
// very interesting to fix. See compiler-rt/include/sanitizer/lsan_interface.h .
int __lsan_is_turned_off() { return 1; }
#endif  // __has_feature(address_sanitizer)
#endif  // defined(__has_feature)
