set(LLVM_TABLEGEN_PROJECT LLVM_HEADERS)
set(LLVM_TARGET_DEFINITIONS VectorizeOptions.td)
llvm_tablegen(VectorizeOptions.inc -gen-opt-parser-defs)
add_public_tablegen_target(VectorizeOptionsTableGen)

add_llvm_component_library(LLVMVectorize
  LoopIdiomVectorize.cpp
  LoopVectorizationLegality.cpp
  LoopVectorizationPlanner.cpp
  LoopVectorize.cpp
  SLPVectorizer/SLPCompatibilityAnalysis.cpp
  SLPVectorizer/SLPCostAnalysis.cpp
  SLPVectorizer/SLPMemoryUtils.cpp
  SLPVectorizer/SLPReductionUtils.cpp
  SLPVectorizer/SLPTypeUtils.cpp
  SLPVectorizer/SLPUtils.cpp
  SLPVectorizer.cpp
  VectorCombine.cpp
  VectorizeOptions.cpp
  VPlan.cpp
  VPlanAnalysis.cpp
  VPlanConstruction.cpp
  VPlanDominatorTree.cpp
  VPlanEVLTailFolding.cpp
  VPlanLowering.cpp
  VPlanPredicator.cpp
  VPlanRecipes.cpp
  VPlanTransforms.cpp
  VPlanUnroll.cpp
  VPlanVerifier.cpp
  VPlanUtils.cpp

  ADDITIONAL_HEADER_DIRS
  ${LLVM_MAIN_INCLUDE_DIR}/llvm/Transforms
  ${LLVM_MAIN_INCLUDE_DIR}/llvm/Transforms/Vectorize

  DEPENDS
  intrinsics_gen
  VectorizeOptionsTableGen

  LINK_COMPONENTS
  Analysis
  Core
  Option
  Support
  TransformUtils
  )
