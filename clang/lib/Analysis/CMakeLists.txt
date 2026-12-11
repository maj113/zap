set(LLVM_LINK_COMPONENTS
  FrontendOpenMP
  Support
  )

add_clang_library(clangAnalysis
  AnalysisDeclContext.cpp
  CalledOnceCheck.cpp
  CFG.cpp
  CFGReachabilityAnalysis.cpp
  CFGStmtMap.cpp
  CallGraph.cpp
  CocoaConventions.cpp
  ConstructionContext.cpp
  Consumed.cpp
  ObjCNoReturn.cpp
  PostOrderCFGView.cpp
  ReachableCode.cpp
  ThreadSafety.cpp
  ThreadSafetyCommon.cpp
  ThreadSafetyLogical.cpp
  ThreadSafetyTIL.cpp
  UninitializedValues.cpp

  LINK_LIBS
  clangAST
  clangBasic
  clangLex

  DEPENDS
  omp_gen
  ClangDriverOptions
  )

add_subdirectory(LifetimeSafety)
