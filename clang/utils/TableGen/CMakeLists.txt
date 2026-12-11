set(LLVM_LINK_COMPONENTS Support)

add_tablegen(clang-tblgen CLANG
  DESTINATION "${CLANG_TOOLS_INSTALL_DIR}"
  EXPORT Clang
  ASTTableGen.cpp
  ClangASTNodesEmitter.cpp
  ClangASTPropertiesEmitter.cpp
  ClangAttrEmitter.cpp
  ClangBuiltinsEmitter.cpp
  ClangBuiltinTemplatesEmitter.cpp
  ClangBuiltinTraitsEmitter.cpp
  ClangCommentCommandInfoEmitter.cpp
  ClangCommentHTMLNamedCharacterReferenceEmitter.cpp
  ClangCommentHTMLTagsEmitter.cpp
  ClangDiagnosticsEmitter.cpp
  ClangOpcodesEmitter.cpp
  ClangOpenCLBuiltinEmitter.cpp
  ClangTypeNodesEmitter.cpp
  HLSLEmitter.cpp
  MveEmitter.cpp
  NeonEmitter.cpp
  SveEmitter.cpp
  TableGen.cpp
  )
