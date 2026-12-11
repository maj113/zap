set(LLVM_TABLEGEN_PROJECT LLVM_HEADERS)
set(LLVM_TARGET_DEFINITIONS IPOOptions.td)
llvm_tablegen(IPOOptions.inc -gen-opt-parser-defs)
add_public_tablegen_target(IPOOptionsTableGen)

add_llvm_component_library(LLVMipo
  AlwaysInliner.cpp
  ArgumentPromotion.cpp
  CalledValuePropagation.cpp
  ConstantMerge.cpp
  DeadArgumentElimination.cpp
  ElimAvailExtern.cpp
  ExpandVariadics.cpp
  FunctionAttrs.cpp
  FunctionSpecialization.cpp
  GlobalDCE.cpp
  GlobalOpt.cpp
  GlobalSplit.cpp
  IPO.cpp
  IPOOptions.cpp
  InferFunctionAttrs.cpp
  Inliner.cpp
  Internalize.cpp
  LowerTypeTests.cpp
  SCCP.cpp
  WholeProgramDevirt.cpp

  ADDITIONAL_HEADER_DIRS
  ${LLVM_MAIN_INCLUDE_DIR}/llvm/Transforms
  ${LLVM_MAIN_INCLUDE_DIR}/llvm/Transforms/IPO

  DEPENDS
  IPOOptionsTableGen
  intrinsics_gen
  omp_gen

  COMPONENT_NAME
  IPO

  LINK_COMPONENTS
  AggressiveInstCombine
  Analysis
  BitReader
  BitWriter
  Core
  Demangle
  FrontendOpenMP
  InstCombine
  IRReader
  Demangle
  Linker
  Object
  Option
  ProfileData
  Scalar
  Support
  TargetParser
  TransformUtils
  Vectorize
  Instrumentation
  )
