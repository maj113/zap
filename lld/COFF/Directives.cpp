//===- Directives.cpp -----------------------------------------------------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// The option table of .drectve sections. It has a file of its own because the
// generated table code of Directives.inc and Options.inc define the same names.
//
//===----------------------------------------------------------------------===//

#include "Driver.h"

using namespace llvm;
using namespace llvm::opt;

namespace lld::coff {

#define OPTTABLE_CODE
#include "Directives.inc"

// link.exe accepts directives in any case.
DirectivesOptTable::DirectivesOptTable()
    : OptTable(optionTables(), /*IgnoreCase=*/true) {}

} // namespace lld::coff
