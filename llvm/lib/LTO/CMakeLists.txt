add_llvm_component_library(LLVMLTO
  LTO.cpp
  LTOBackend.cpp

  ADDITIONAL_HEADER_DIRS
  ${LLVM_MAIN_INCLUDE_DIR}/llvm/LTO
  DEPENDS
  intrinsics_gen

  LINK_LIBS
  ${LLVM_PTHREAD_LIB}

  LINK_COMPONENTS
  Analysis
  BitReader
  BitWriter
  CodeGen
  Core
  IPO
  Linker
  MC
  Object
  Passes
  ProfileData
  Support
  Target
  TargetParser
  TransformUtils
  )
