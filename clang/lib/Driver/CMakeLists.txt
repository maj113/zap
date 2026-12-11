set(LLVM_LINK_COMPONENTS
  BinaryFormat
  MC
  Object
  Option
  ProfileData
  Support
  TargetParser
  WindowsDriver
  )

if(WIN32)
  # MSVCToolChain.cpp uses version.dll.
  set(system_libs version)
endif()

if(CLANG_USE_XCSELECT)
  set(system_libs xcselect)
endif()

if(LLVM_PTHREAD_LIB)
  list(APPEND system_libs ${LLVM_PTHREAD_LIB})
endif()

add_clang_library(clangDriver
  Action.cpp
  ClangCLArgs.cpp
  Compilation.cpp
  CreateASTUnitFromArgs.cpp
  CreateInvocationFromArgs.cpp
  Distro.cpp
  Driver.cpp
  Job.cpp
  Multilib.cpp
  MultilibBuilder.cpp
  Phases.cpp
  SanitizerArgs.cpp
  Tool.cpp
  ToolChain.cpp
  ToolChains/Arch/AArch64.cpp
  ToolChains/Arch/X86.cpp
  ToolChains/Clang.cpp
  ToolChains/CommonArgs.cpp
  ToolChains/Darwin.cpp
  ToolChains/Gnu.cpp
  ToolChains/Linux.cpp
  ToolChains/MSVC.cpp
  ToolChains/InterfaceStubs.cpp
  Types.cpp
  XRayArgs.cpp

  DEPENDS
  ClangDriverOptions
  # These generated headers are included transitively.
  target_parser_gen

  LINK_LIBS
  clangBasic
  clangFrontend
  clangSerialization
  clangLex
  clangOptions
  ${system_libs}
  )
