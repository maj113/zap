set(LLVM_LINK_COMPONENTS
  Support
  )

add_clang_library(clangEdit
  Commit.cpp
  EditedSource.cpp

  LINK_LIBS
  clangBasic
  clangLex
  )
