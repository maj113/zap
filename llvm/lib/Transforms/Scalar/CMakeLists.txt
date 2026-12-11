set(LLVM_TABLEGEN_PROJECT LLVM_HEADERS)
set(LLVM_TARGET_DEFINITIONS ScalarOptions.td)
llvm_tablegen(ScalarOptions.inc -gen-opt-parser-defs)
add_public_tablegen_target(ScalarOptionsTableGen)

add_llvm_component_library(LLVMScalarOpts
  ADCE.cpp
  AlignmentFromAssumptions.cpp
  BDCE.cpp
  CallSiteSplitting.cpp
  ConstantHoisting.cpp
  ConstraintElimination.cpp
  CorrelatedValuePropagation.cpp
  DeadStoreElimination.cpp
  DFAJumpThreading.cpp
  DivRemPairs.cpp
  DropUnnecessaryAssumes.cpp
  EarlyCSE.cpp
  ExpandMemCmp.cpp
  Float2Int.cpp
  GVN.cpp
  IndVarSimplify.cpp
  InferAlignment.cpp
  InstSimplifyPass.cpp
  JumpThreading.cpp
  JumpTableToSwitch.cpp
  LICM.cpp
  LoopSink.cpp
  LoopDeletion.cpp
  LoopDataPrefetch.cpp
  LoopDistribute.cpp
  LoopIdiomRecognize.cpp
  LoopInstSimplify.cpp
  LoopInterchange.cpp
  LoopLoadElimination.cpp
  LoopPassManager.cpp
  LoopRotation.cpp
  LoopSimplifyCFG.cpp
  LoopStrengthReduce.cpp
  LoopTermFold.cpp
  LoopUnrollPass.cpp
  LowerConstantIntrinsics.cpp
  LowerExpectIntrinsic.cpp
  MemCpyOptimizer.cpp
  MergeICmps.cpp
  MergedLoadStoreMotion.cpp
  PartiallyInlineLibCalls.cpp
  Reassociate.cpp
  SCCP.cpp
  SROA.cpp
  Scalar.cpp
  ScalarOptions.cpp
  ScalarizeMaskedMemIntrin.cpp
  SeparateConstOffsetFromGEP.cpp
  SimpleLoopUnswitch.cpp
  SimplifyCFGPass.cpp
  TailRecursionElimination.cpp
  WarnMissedTransforms.cpp

  ADDITIONAL_HEADER_DIRS
  ${LLVM_MAIN_INCLUDE_DIR}/llvm/Transforms
  ${LLVM_MAIN_INCLUDE_DIR}/llvm/Transforms/Scalar

  DEPENDS
  ScalarOptionsTableGen
  intrinsics_gen

  COMPONENT_NAME
  Scalar

  LINK_COMPONENTS
  AggressiveInstCombine
  Analysis
  Core
  InstCombine
  Option
  ProfileData
  Support
  TransformUtils
  )
