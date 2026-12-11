# Zap builds two compiler-rt runtimes: the builtins and the profile runtime.

include(AddCompilerRT)

if(COMPILER_RT_BUILD_BUILTINS)
  add_subdirectory(builtins)
endif()

if(COMPILER_RT_BUILD_PROFILE AND COMPILER_RT_HAS_PROFILE)
  add_subdirectory(profile)
endif()
