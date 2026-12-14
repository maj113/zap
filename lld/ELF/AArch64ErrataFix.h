//===- AArch64ErrataFix.h ---------------------------------------*- C++ -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef LLD_ELF_AARCH64ERRATAFIX_H
#define LLD_ELF_AARCH64ERRATAFIX_H

#include "lld/Common/LLVM.h"
#include "llvm/ADT/DenseMap.h"
#include "llvm/ADT/SmallVector.h"

namespace lld::elf {
struct Ctx;
class Defined;
class InputSection;
class InputSectionDescription;
class Patch843419Section;

class AArch64Err843419Patcher {
public:
  AArch64Err843419Patcher(Ctx &ctx) : ctx(ctx) {}
  // return true if Patches have been added to the OutputSections.
  bool createFixes();

private:
  void patchInputSectionDescription(
      InputSectionDescription &isd,
      llvm::SmallVectorImpl<Patch843419Section *> &patches);

  void insertPatches(InputSectionDescription &isd,
                     ArrayRef<Patch843419Section *> patches);

  void init();

  Ctx &ctx;
  // The InputSections with a section symbol or mapping symbols, sorted by
  // address of the InputSection object: the section symbol and the range in
  // mapSyms of the mapping symbols, in order of ascending value with
  // redundant symbols removed. These describe the ranges of code and data in
  // an executable InputSection.
  struct SectionMapping {
    InputSection *sec;
    Defined *sectionSym;
    uint32_t begin, end;
  };
  SmallVector<SectionMapping, 0> sectionMap;
  SmallVector<Defined *, 0> mapSyms;
  // Section symbols created for executable sections that sectionMap lacks.
  llvm::DenseMap<InputSection *, Defined *> unmappedSectionSyms;

  bool initialized = false;
};

} // namespace lld::elf

#endif
