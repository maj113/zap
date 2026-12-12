add_subdirectory(LowLevel)

add_llvm_component_library(LLVMDebugInfoDWARF
  DWARFAbbreviationDeclaration.cpp
  DWARFAcceleratorTable.cpp
  DWARFCompileUnit.cpp
  DWARFContext.cpp
  DWARFDebugAbbrev.cpp
  DWARFDebugAddr.cpp
  DWARFDebugArangeSet.cpp
  DWARFDebugAranges.cpp
  DWARFDebugInfoEntry.cpp
  DWARFDebugLine.cpp
  DWARFDebugLoc.cpp
  DWARFDebugPubTable.cpp
  DWARFDebugRangeList.cpp
  DWARFDebugRnglists.cpp
  DWARFDie.cpp
  DWARFFormValue.cpp
  DWARFListTable.cpp
  DWARFUnitIndex.cpp
  DWARFUnit.cpp

  ADDITIONAL_HEADER_DIRS
  ${LLVM_MAIN_INCLUDE_DIR}/llvm/DebugInfo/DWARF
  ${LLVM_MAIN_INCLUDE_DIR}/llvm/DebugInfo

  LINK_COMPONENTS
  BinaryFormat
  DebugInfoDWARFLowLevel
  Object
  Support
  TargetParser
  )
