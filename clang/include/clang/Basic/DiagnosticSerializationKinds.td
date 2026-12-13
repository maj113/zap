//==--- DiagnosticSerializationKinds.td - serialization diagnostics -------===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

let Component = "Serialization" in {
let CategoryName = "AST Deserialization Issue" in {

def err_fe_unable_to_read_pch_file : Error<
    "unable to read PCH file %0: '%1'">;
def err_fe_not_a_pch_file : Error<
    "input is not a PCH file: '%0'">;
def err_fe_ast_file_malformed : Error<
    "malformed or corrupted precompiled file: '%0'">, DefaultFatal;
def err_fe_pch_malformed_block : Error<
    "malformed block record in PCH file: '%0'">, DefaultFatal;
def err_fe_ast_file_modified : Error<
    "file '%0' has been modified since the "
    "%select{precompiled header|module file|precompiled file}1 '%2' was built">,
    DefaultFatal;
def note_fe_ast_file_modified : Note<
    "%select{size|mtime|content}0 changed%select{| from expected %2 to %3}1">;
def note_fe_ast_file_modified_finalized : Note<
    "module '%0' was already finalized in this compilation and so cannot be "
    "rebuilt; this is usually caused by an input changing due to "
    "misconfigurations, or a compiler bug">;
def err_fe_pch_file_overridden : Error<
    "file '%0' from the precompiled header has been overridden">;
def note_ast_file_required_by : Note<"'%0' required by '%1'">;
def note_ast_file_rebuild_required
    : Note<"precompiled file '%0' needs to be rebuilt">;
def note_ast_file_input_files_validation_status : Note<"earlier input file validation "
    "%select{was not performed|was disabled for this kind of precompiled file|"
    "was skipped for the current build session|"
    "has covered only user files|has covered all files}0">;

def err_ast_file_targetopt_mismatch : Error<
    "precompiled file '%0' was compiled for the %1 '%2' but the current translation "
    "unit is being compiled for target '%3'">;
def err_ast_file_targetopt_feature_mismatch : Error<
    "%select{precompiled file '%1' was|current translation unit is}0 compiled with the target "
    "feature '%2' but the %select{current translation unit is|precompiled file '%1' was}0 "
    "not">;
def err_ast_file_langopt_mismatch : Error<"%0 was %select{disabled|enabled}1 in "
    "precompiled file '%3' but is currently %select{disabled|enabled}2">;
def err_ast_file_langopt_value_mismatch : Error<
  "%0 differs in precompiled file '%1' vs. current file">;
def err_ast_file_codegenopt_mismatch : Error<"%0 was %select{disabled|enabled}1 in "
  "precompiled file '%3' but is currently %select{disabled|enabled}2">;
def err_ast_file_codegenopt_value_mismatch
    : Error<"%0 differs in precompiled file '%1' vs. current file">;

def err_ast_file_version_too_old : Error<
    "%select{PCH|module|precompiled}0 file '%1' uses an older format that is no longer supported">;
def err_ast_file_version_too_new : Error<
    "%select{PCH|module|precompiled }0 file '%1' uses a newer format that cannot be read">;
def err_ast_file_different_branch : Error<
    "%select{PCH|module|precompiled}0 file '%1' built from a different branch (%2) than the compiler (%3)">;
def err_ast_file_with_compiler_errors : Error<
    "%select{PCH|module|precompiled}0 file '%1' contains compiler errors">;

def err_ast_file_not_found : Error<
  "%select{PCH|module|precompiled}0 file '%1' not found">, DefaultFatal;
def note_ast_file_buffer_failed : Note<
  "unable to load buffer for precompiled file: %0">;
def err_ast_file_out_of_date : Error<
  "%select{PCH|module|precompiled}0 file '%1' is out of date and "
  "needs to be rebuilt">, DefaultFatal;
def err_ast_file_invalid : Error<
  "file '%1' is not a valid %select{PCH|module|precompiled}0 file: %2">, DefaultFatal;
def note_module_file_imported_by : Note<
  "imported by %select{|module '%2' in }1'%0'">;

def remark_module_import : Remark<
  "importing module '%0'%select{| into '%3'}2 from '%1'">,
  ShowInSystemHeader,
  InGroup<ModuleImport>;

def err_ast_file_macro_def_undef : Error<
    "macro '%0' was %select{defined|undef'd}1 in the precompiled file '%2' but "
    "%select{undef'd|defined}1 on the command line">;
def err_ast_file_macro_def_conflict : Error<
    "definition of macro '%0' differs between the precompiled file '%3' ('%1') "
    "and the command line ('%2')">;
def err_ast_file_undef : Error<
    "%select{command line contains|precompiled file '%1' was built with}0 "
    "'-undef' but %select{precompiled file '%1' was not built with it|"
    "it is not present on the command line}0">;

} // let CategoryName

let CategoryName = "AST Serialization Issue" in {
def warn_module_uses_date_time : Warning<
  "%select{precompiled header|module}0 uses __DATE__ or __TIME__">,
  InGroup<DiagGroup<"pch-date-time">>;
def err_module_unable_to_hash_content : Error<
  "failed to hash content for '%0' because memory buffer cannot be retrieved">;
} // let CategoryName
} // let Component

