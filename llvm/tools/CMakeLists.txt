# Zap's LLVM tools: llvm-ar (ar, ranlib and lib modes) and llvm-profdata (PGO
# profile merging), then the clang and lld projects. With
# LLVM_TOOL_LLVM_DRIVER_BUILD, llvm-driver links clang, lld and llvm-ar into one
# multicall executable.
create_llvm_tool_options()

if (LLVM_TOOL_LLVM_DRIVER_BUILD)
  add_llvm_tool(llvm-driver)
endif()

# llvm-ar and llvm-profdata come before clang: ExternalProject requires targets
# specified in DEPENDS to exist before the call to ExternalProject_Add.
add_llvm_tool_subdirectory(llvm-ar)
add_llvm_tool_subdirectory(llvm-profdata)

# Projects supported via LLVM_EXTERNAL_*_SOURCE_DIR need to be explicitly
# specified.
add_llvm_external_project(lld)
add_llvm_external_project(clang)

set(LLVM_COMMON_DEPENDS ${LLVM_COMMON_DEPENDS} PARENT_SCOPE)

if (LLVM_TOOL_LLVM_DRIVER_BUILD)
  # Added after all tool projects so that it can collect their tools.
  add_subdirectory(llvm-driver)
  generate_driver_tool_targets()
endif()
