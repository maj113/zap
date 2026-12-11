set(LLVM_TABLEGEN_PROJECT LLVM_HEADERS)
set(LLVM_TARGET_DEFINITIONS InstrumentationOptions.td)
llvm_tablegen(InstrumentationOptions.inc -gen-opt-parser-defs)
add_public_tablegen_target(InstrumentationOptionsTableGen)

add_llvm_component_library(LLVMInstrumentation
  CGProfile.cpp
  ControlHeightReduction.cpp
  BlockCoverageInference.cpp
  IndirectCallPromotion.cpp
  InstrProfiling.cpp
  InstrumentationOptions.cpp
  PGOForceFunctionAttrs.cpp
  PGOInstrumentation.cpp
  PGOMemOPSizeOpt.cpp
  ValueProfileCollector.cpp

  ADDITIONAL_HEADER_DIRS
  ${LLVM_MAIN_INCLUDE_DIR}/llvm/Transforms

  DEPENDS
  InstrumentationOptionsTableGen
  intrinsics_gen

  LINK_COMPONENTS
  Analysis
  Core
  Demangle
  MC
  Option
  Support
  TargetParser
  TransformUtils
  ProfileData
  )
