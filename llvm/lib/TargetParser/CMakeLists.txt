add_llvm_component_library(LLVMTargetParser
  AArch64TargetParser.cpp
  ARMTargetParserCommon.cpp
  Host.cpp
  SubtargetFeature.cpp
  Triple.cpp
  TargetDataLayout.cpp
  X86TargetParser.cpp

  ADDITIONAL_HEADER_DIRS
  Unix
  Windows
  LINK_COMPONENTS
  Support

  DEPENDS
  target_parser_gen
  )
