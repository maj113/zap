set(LLVM_LINK_COMPONENTS
  Option
  Support
  )

add_clang_library(clangFrontendTool
  ExecuteCompilerInvocation.cpp

  DEPENDS
  ClangDriverOptions

  LINK_LIBS
  clangBasic
  clangCodeGen
  clangDriver
  clangOptions
  clangFrontend
  )
