add_llvm_component_library(LLVMBitWriter
  BitcodeWriter.cpp
  BitcodeWriterPass.cpp
  ValueEnumerator.cpp

  DEPENDS
  intrinsics_gen

  LINK_COMPONENTS
  Analysis
  Core
  MC
  Object
  Option
  ProfileData
  Support
  TargetParser
  )
