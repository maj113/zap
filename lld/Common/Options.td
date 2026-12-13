include "llvm/Option/OptParser.td"

// The one command line of lld's three linkers: ld.lld (ELF), lld-link (COFF)
// and ld64.lld (Mach-O). Its syntax is GNU ld's. An option's Visibility names
// the linkers that accept it: DefaultVis is ld.lld, COFFOption is lld-link and
// MachOOption is ld64.lld (lld/Common/Args.h defines their masks). Options
// without a Visibility are ld.lld's only. A concept the formats share has one
// spelling (-o, -e, -shared, -L/-l, --gc-sections, --icf=, -Map, -mllvm,
// --threads, --lto-*); options of one format only follow at the end of the
// table.
def COFFOption : OptionVisibility;
def MachOOption : OptionVisibility;
defvar ELF_COFF = [DefaultVis, COFFOption];
defvar ELF_MACHO = [DefaultVis, MachOOption];
defvar ELF_COFF_MACHO = [DefaultVis, COFFOption, MachOOption];

// Convenience classes for long options which only accept two dashes. For lld
// specific or newer long options, we prefer two dashes to avoid collision with
// short options. For many others, we have to accept both forms to be compatible
// with GNU ld.
class FF<string name> : Flag<["--"], name>;
class JJ<string name>: Joined<["--"], name>;

multiclass EEq<string name, string help> {
  def NAME: SeparateOrEq<["--"], name>, HelpText<help>;
}

multiclass BB<string name, string help1, string help2> {
  def NAME: Flag<["--"], name>, HelpText<help1>;
  def no_ # NAME: Flag<["--"], "no-" # name>, HelpText<help2>;
}

// For options whose names are multiple letters, either one dash or
// two can precede the option name except those that start with 'o'.
class F<string name>: Flag<["--", "-"], name>;
class J<string name>: Joined<["--", "-"], name>;

multiclass Eq<string name, string help> {
  def NAME: SeparateOrEq<["--", "-"], name>, HelpText<help>;
}

multiclass B<string name, string help1, string help2> {
  def NAME: Flag<["--", "-"], name>, HelpText<help1>;
  def no_ # NAME: Flag<["--", "-"], "no-" # name>, HelpText<help2>;
}

defm auxiliary: Eq<"auxiliary", "Set DT_AUXILIARY field to the specified name">;

def Bno_symbolic: F<"Bno-symbolic">, HelpText<"Don't bind default visibility defined symbols locally for -shared (default)">;

def Bsymbolic: F<"Bsymbolic">, HelpText<"Bind default visibility defined symbols locally for -shared">;

def Bsymbolic_non_weak: F<"Bsymbolic-non-weak">,
  HelpText<"Bind default visibility defined STB_GLOBAL symbols locally for -shared">;

def Bsymbolic_functions: F<"Bsymbolic-functions">,
  HelpText<"Bind default visibility defined function symbols locally for -shared">;

def Bsymbolic_non_weak_functions: F<"Bsymbolic-non-weak-functions">,
  HelpText<"Bind default visibility defined STB_GLOBAL function symbols locally for -shared">;

def Bdynamic: F<"Bdynamic">, HelpText<"Link against shared libraries (default)">;

def Bstatic: F<"Bstatic">, HelpText<"Do not link against shared libraries">,
  Visibility<ELF_MACHO>;

def build_id: J<"build-id=">, HelpText<"Generate build ID note">,
  MetaVarName<"[fast,md5,sha1,uuid,0x<hexstring>]">, Visibility<ELF_COFF>;
def : F<"build-id">, Alias<build_id>, AliasArgs<["sha1"]>, Visibility<ELF_COFF>, HelpText<"Alias for --build-id=sha1">;

defm branch_to_branch: BB<"branch-to-branch",
    "Enable branch-to-branch optimization (default at -O2)",
    "Disable branch-to-branch optimization (default at -O0 and -O1)">;

defm check_sections: B<"check-sections",
    "Check section addresses for overlaps (default)",
    "Do not check section addresses for overlaps">;

defm compress_debug_sections:
  Eq<"compress-debug-sections", "Compress DWARF debug sections">,
  MetaVarName<"[none,zlib,zstd]">;

defm compress_sections: EEq<"compress-sections",
  "Compress output sections that match the glob and do not have the SHF_ALLOC flag. "
  "The sections remain uncompressed if compressed content would be larger. "
  "The compression level is <level> (if specified) or a default speed-focused level">,
  MetaVarName<"<section-glob>={none,zlib,zstd}[:level]">;

defm defsym: Eq<"defsym", "Define a symbol alias">, MetaVarName<"<symbol>=<value>">;

defm optimize_bb_jumps: BB<"optimize-bb-jumps",
    "Remove direct jumps at the end to the next basic block",
    "Do not remove any direct jumps at the end to the next basic block (default)">;

defm split_stack_adjust_size
    : Eq<"split-stack-adjust-size",
         "Specify adjustment to stack size when a split-stack function calls a "
         "non-split-stack function">,
      MetaVarName<"<value>">;

def O: JoinedOrSeparate<["-"], "O">, HelpText<"Optimize output file size">, Visibility<ELF_MACHO>;

defm Tbss: Eq<"Tbss", "Same as --section-start with .bss as the sectionname">;

defm Tdata: Eq<"Tdata", "Same as --section-start with .data as the sectionname">;

defm Ttext: Eq<"Ttext", "Same as --section-start with .text as the sectionname">;

def Ttext_segment: Separate<["-", "--"], "Ttext-segment">;

defm allow_multiple_definition: B<"allow-multiple-definition",
    "Allow multiple definitions",
    "Do not allow multiple definitions (default)">, Visibility<ELF_COFF>;

defm allow_shlib_undefined: B<"allow-shlib-undefined",
    "Allow unresolved references in shared libraries (default when linking a shared library)",
    "Do not allow unresolved references in shared libraries (default when linking an executable)">;

defm apply_dynamic_relocs: BB<"apply-dynamic-relocs",
    "Apply link-time values for dynamic relocations",
    "Do not apply link-time values for dynamic relocations (default)">;

defm dependent_libraries: BB<"dependent-libraries",
    "Process dependent library specifiers from input files (default)",
    "Ignore dependent library specifiers from input files">;

defm as_needed: B<"as-needed",
    "Only set DT_NEEDED for shared libraries if used",
    "Always set DT_NEEDED for shared libraries (default)">;

defm call_graph_ordering_file:
  Eq<"call-graph-ordering-file", "Layout sections to optimize the given callgraph">, Visibility<ELF_COFF>;

def call_graph_profile_sort: JJ<"call-graph-profile-sort=">,
  HelpText<"Reorder input sections with call graph profile using the specified algorithm (default: cdsort)">,
  MetaVarName<"[none,hfsort,cdsort]">,
  Values<"none,hfsort,cdsort">, Visibility<ELF_COFF_MACHO>;
def : FF<"no-call-graph-profile-sort">, Alias<call_graph_profile_sort>, AliasArgs<["none"]>, Visibility<ELF_COFF_MACHO>,
  Flags<[HelpHidden]>;

defm irpgo_profile: EEq<"irpgo-profile",
  "Read a temporary profile file for use with --bp-startup-sort=">, Visibility<ELF_MACHO>;
def bp_compression_sort: JJ<"bp-compression-sort=">, MetaVarName<"[none,function,data,both]">,
  HelpText<"Improve Lempel-Ziv compression by grouping similar sections together. Deprecated. Please use --bp-compression-sort-section">, Visibility<ELF_MACHO>;
def bp_compression_sort_section: JJ<"bp-compression-sort-section=">,
  MetaVarName<"<glob>[=<layout_priority>[=<match_priority>]]">,
  HelpText<"Reorder input sections whose name matches <glob> to improve Lempel-Ziv compression, while letting users split sections into groups, run BP independently per group, and exclude unsuitable sections. layout_priority controls group placement order (default 0). match_priority resolves conflicts when multiple globs match (default: last match wins). May be specified multiple times">, Visibility<ELF_MACHO>;
def bp_startup_sort: JJ<"bp-startup-sort=">, MetaVarName<"[none,function]">,
  HelpText<"Utilize a temporal profile file to reduce page faults during program startup">, Visibility<ELF_MACHO>;

// Auxiliary options related to balanced partition
defm bp_compression_sort_startup_functions: BB<"bp-compression-sort-startup-functions",
  "When --irpgo-profile is specified, prioritize function similarity for compression in addition to startup time", "">, Visibility<ELF_MACHO>;
def verbose_bp_section_orderer: FF<"verbose-bp-section-orderer">,
  HelpText<"Print information on balanced partitioning">, Visibility<ELF_MACHO>;

// --chroot doesn't have a help text because it is an internal option.
def chroot: Separate<["--"], "chroot">;

def color_diagnostics: JJ<"color-diagnostics=">,
  HelpText<"Use colors in diagnostics (default: auto)">,
  MetaVarName<"[auto,always,never]">, Visibility<ELF_COFF_MACHO>;
def : Flag<["--"], "color-diagnostics">, Alias<color_diagnostics>, AliasArgs<["always"]>, Visibility<ELF_COFF_MACHO>,
  HelpText<"Alias for --color-diagnostics=always">;
def : Flag<["--"], "no-color-diagnostics">, Alias<color_diagnostics>, AliasArgs<["never"]>, Visibility<ELF_COFF_MACHO>,
  HelpText<"Alias for --color-diagnostics=never">;

def cref: FF<"cref">,
  HelpText<"Output cross reference table. If -Map is specified, print to the map file">;

defm debug_names: BB<"debug-names",
    "Generate a merged .debug_names section",
    "Do not generate a merged .debug_names section (default)">;

defm default_script: EEq<"default-script", "In the absence of --script, read this default linker script">;

defm demangle: B<"demangle",
    "Demangle symbol names (default)",
    "Do not demangle symbol names">, Visibility<ELF_COFF_MACHO>;

defm dependency_file: EEq<"dependency-file", "Write a dependency file">,
  MetaVarName<"<file>">;

def disable_new_dtags: F<"disable-new-dtags">,
  HelpText<"Disable new dynamic tags">;

def discard_all: F<"discard-all">, HelpText<"Delete all local symbols">, Visibility<ELF_MACHO>;

def discard_locals: F<"discard-locals">,
  HelpText<"Delete temporary local symbols">;

def discard_none: F<"discard-none">,
  HelpText<"Keep all symbols in the symbol table">;

defm dynamic_linker: Eq<"dynamic-linker", "Which dynamic linker to use">;

defm dynamic_list : Eq<"dynamic-list",
   "Similar to --export-dynamic-symbol-list. When creating a shared object, "
   "this additionally implies -Bsymbolic but does not set DF_SYMBOLIC">,
   MetaVarName<"<file>">;

def eb: F<"EB">, HelpText<"Select the big-endian format in OUTPUT_FORMAT">;
def el: F<"EL">, HelpText<"Select the little-endian format in OUTPUT_FORMAT">;

defm eh_frame_hdr: B<"eh-frame-hdr",
    "Request creation of .eh_frame_hdr section and PT_GNU_EH_FRAME segment header",
    "Do not create .eh_frame_hdr section">;

def emit_relocs: F<"emit-relocs">, HelpText<"Generate relocations in output">;

def enable_new_dtags: F<"enable-new-dtags">,
  HelpText<"Enable new dynamic tags (default)">;

def enable_non_contiguous_regions : FF<"enable-non-contiguous-regions">,
  HelpText<"Spill input sections to later matching output sections to avoid memory region overflow">;

def end_group: F<"end-group">,
  HelpText<"Ignored for compatibility with GNU unless you pass --warn-backrefs">;

def end_lib: F<"end-lib">,
  HelpText<"End a grouping of objects that should be treated as if they were together in an archive">, Visibility<ELF_COFF_MACHO>;

defm entry: Eq<"entry", "Name of entry point symbol">,
  MetaVarName<"<entry>">, Visibility<ELF_COFF_MACHO>;

defm error_limit:
  EEq<"error-limit", "Maximum number of errors to emit before stopping (0 = no limit)">, Visibility<ELF_COFF_MACHO>;

def error_unresolved_symbols: F<"error-unresolved-symbols">,
  HelpText<"Report unresolved symbols as errors">;

defm error_handling_script: EEq<"error-handling-script",
    "Specify an error handling script">;

defm exclude_libs: Eq<"exclude-libs", "Exclude static libraries from automatic export">;

defm execute_only: BB<"execute-only",
    "Mark executable sections unreadable",
    "Mark executable sections readable (default)">;

defm export_dynamic: B<"export-dynamic",
    "Put symbols in the dynamic symbol table",
    "Do not put symbols in the dynamic symbol table (default)">, Visibility<ELF_MACHO>;

defm export_dynamic_symbol : EEq<"export-dynamic-symbol",
    "(executable) Put matched symbols in the dynamic symbol table. "
    "(shared object) References to matched non-local STV_DEFAULT symbols "
    "shouldn't be bound to definitions within the shared object. "
    "Does not imply -Bsymbolic.">,
    MetaVarName<"glob">;

defm export_dynamic_symbol_list : EEq<"export-dynamic-symbol-list",
   "Read a list of dynamic symbol patterns. Apply --export-dynamic-symbol on each pattern">,
    MetaVarName<"file">;

defm fatal_warnings: B<"fatal-warnings",
    "Treat warnings as errors",
    "Do not treat warnings as errors (default)">, Visibility<ELF_COFF_MACHO>;

defm filter: Eq<"filter", "Set DT_FILTER field to the specified name">;

defm fini: Eq<"fini", "Specify a finalizer function">, MetaVarName<"<symbol>">;

def fix_cortex_a53_843419: F<"fix-cortex-a53-843419">,
  HelpText<"Apply fixes for AArch64 Cortex-A53 erratum 843419">;

def force_group_allocation: FF<"force-group-allocation">,
  HelpText<"Only meaningful for -r. Section groups are discarded. If two section group members are placed to the same output section, combine their relocations as well">;

defm format: Eq<"format", "Change the input format of the inputs following this option">,
  MetaVarName<"[default,elf,binary]">;

defm gc_sections: B<"gc-sections",
    "Enable garbage collection of unused sections",
    "Disable garbage collection of unused sections (default)">, Visibility<ELF_COFF_MACHO>;

defm gdb_index: BB<"gdb-index",
    "Generate .gdb_index section",
    "Do not generate .gdb_index section (default)">;

defm gnu_unique: BB<"gnu-unique",
  "Enable STB_GNU_UNIQUE symbol binding (default)",
  "Disable STB_GNU_UNIQUE symbol binding">;

defm hash_style: Eq<"hash-style", "Specify hash style (sysv, gnu or both)">;

def help: F<"help">, HelpText<"Print option help">, Visibility<ELF_COFF_MACHO>;

def icf_all: F<"icf=all">, HelpText<"Enable identical code folding">, Visibility<ELF_COFF_MACHO>;

def icf_safe: F<"icf=safe">, HelpText<"Enable safe identical code folding">, Visibility<ELF_COFF_MACHO>;

def icf_none: F<"icf=none">, HelpText<"Disable identical code folding (default)">, Visibility<ELF_COFF_MACHO>;

def ignore_function_address_equality: FF<"ignore-function-address-equality">,
  HelpText<"lld can break the address equality of functions">;

def ignore_data_address_equality: FF<"ignore-data-address-equality">,
  HelpText<"lld can break the address equality of data">;

defm image_base: EEq<"image-base", "Set the base address">, Visibility<ELF_COFF>;

defm init: Eq<"init", "Specify an initializer function">,
  MetaVarName<"<symbol>">;

defm just_symbols: Eq<"just-symbols", "Just link symbols">;

defm keep_unique: Eq<"keep-unique", "Do not fold this symbol during ICF">;

def library: JoinedOrSeparate<["-"], "l">, MetaVarName<"<libname>">,
  HelpText<"Search for library <libname>">, Visibility<ELF_COFF_MACHO>;
def library_path: JoinedOrSeparate<["-"], "L">, MetaVarName<"<dir>">,
  HelpText<"Add <dir> to the library search path">, Visibility<ELF_COFF_MACHO>;

def m: JoinedOrSeparate<["-"], "m">, HelpText<"Set target emulation">, Visibility<ELF_COFF>;

defm Map: Eq<"Map", "Print a link map to the specified file">, Visibility<ELF_COFF_MACHO>;

defm mmap_output_file: BB<"mmap-output-file",
    "Mmap the output file for writing (default)",
    "Do not mmap the output file for writing">;

def nmagic: F<"nmagic">, MetaVarName<"<magic>">,
  HelpText<"Do not page align sections, link against static libraries.">;

def nostdlib: F<"nostdlib">,
  HelpText<"Only search directories specified on the command line">, Visibility<ELF_MACHO>;

def no_dynamic_linker: F<"no-dynamic-linker">,
  HelpText<"Inhibit output of .interp section">, Visibility<ELF_MACHO>;

def noinhibit_exec: F<"noinhibit-exec">,
  HelpText<"Retain the executable output file whenever it is still usable">;

def no_warn_mismatch: F<"no-warn-mismatch">,
  HelpText<"Suppress errors for certain unknown section types">;

def no_nmagic: F<"no-nmagic">, MetaVarName<"<magic>">,
  HelpText<"Page align sections (default)">;

def no_omagic: F<"no-omagic">, MetaVarName<"<magic>">,
  HelpText<"Do not set the text data sections to be writable, page align sections (default)">;

def no_undefined: F<"no-undefined">,
  HelpText<"Report unresolved symbols even if the linker is creating a shared library">;

def no_warnings: FF<"no-warnings">, HelpText<"Suppress warnings and cancel --fatal-warnings">, Visibility<ELF_MACHO>;
def : Flag<["-"], "w">, Alias<no_warnings>, Visibility<ELF_MACHO>, HelpText<"Alias for --no-warnings">;

def o: JoinedOrSeparate<["-"], "o">, MetaVarName<"<path>">,
  HelpText<"Path to file to write output">, Visibility<ELF_COFF_MACHO>;

defm oformat: EEq<"oformat", "Specify the binary format for the output object file">,
  MetaVarName<"[elf,binary]">;

def omagic: FF<"omagic">, MetaVarName<"<magic>">,
  HelpText<"Set the text and data sections to be readable and writable, do not page align sections, link against static libraries">;

defm orphan_handling:
  Eq<"orphan-handling", "Control how orphan sections are handled when linker script used">;

defm pack_dyn_relocs:
  EEq<"pack-dyn-relocs", "Pack dynamic relocations in the given format">,
  MetaVarName<"[none,android,relr,android+relr]">;

defm use_android_relr_tags: BB<"use-android-relr-tags",
    "Use SHT_ANDROID_RELR / DT_ANDROID_RELR* tags instead of SHT_RELR / DT_RELR*",
    "Use SHT_RELR / DT_RELR* tags (default)">;

def pic_veneer: F<"pic-veneer">,
  HelpText<"Always generate position independent thunks (veneers)">;

defm pie: B<"pie",
    "Create a position independent executable",
    "Do not create a position independent executable (default)">, Visibility<ELF_MACHO>;

defm print_gc_sections: B<"print-gc-sections",
    "List removed unused sections",
    "Do not list removed unused sections (default)">;
def print_gc_sections_eq: JJ<"print-gc-sections=">,
  HelpText<"List removed unused sections to <file>">,
  MetaVarName<"<file>">;

defm print_icf_sections: B<"print-icf-sections",
    "List identical folded sections",
    "Do not list identical folded sections (default)">;

def print_archive_stats: J<"print-archive-stats=">,
  HelpText<"Write archive usage statistics to the specified file. "
           "Print the numbers of members and extracted members for each archive">;

defm print_symbol_order: Eq<"print-symbol-order",
  "Print a symbol order specified by --call-graph-ordering-file into the specified file">, Visibility<ELF_COFF_MACHO>;

def pop_state: F<"pop-state">,
  HelpText<"Restore the states saved by --push-state">;

def push_state: F<"push-state">,
  HelpText<"Save the current state of --as-needed, -static and --whole-archive">;

def print_map: F<"print-map">,
  HelpText<"Print a link map to the standard output">;

def print_memory_usage: F<"print-memory-usage">,
  HelpText<"Report target memory usage">;

defm relax: BB<"relax",
  "Enable target-specific relaxations if supported (default)",
  "Disable target-specific relaxations">;

defm remap_inputs: EEq<"remap-inputs",
  "Remap input files matching <from-glob> to <to-file>">,
  MetaVarName<"<from-glob>=<to-file>">;

def remap_inputs_file: JJ<"remap-inputs-file=">,
  HelpText<"Each line contains 'from-glob=to-file'. An input file matching <from-glob> is remapped to <to-file>">,
  MetaVarName<"<file>">;

defm reproduce:
  EEq<"reproduce",
     "Write tar file containing inputs and command to reproduce link">, Visibility<ELF_COFF_MACHO>;

defm rosegment: BB<"rosegment",
  "Put read-only non-executable sections in their own segment (default)",
  "Do not put read-only non-executable sections in their own segment">;

defm xosegment: BB<"xosegment",
  "Put execute-only sections in their own segment",
  "Do not put execute-only sections in their own segment (default)">;

defm rpath: Eq<"rpath", "Add a DT_RUNPATH to the output">, Visibility<ELF_MACHO>;

def relocatable: F<"relocatable">, HelpText<"Create relocatable object file">;

defm retain_symbols_file:
  Eq<"retain-symbols-file", "Retain only the symbols listed in the file">,
  MetaVarName<"<file>">;

defm script: Eq<"script", "Read linker script">;

defm section_start: Eq<"section-start", "Set address of section">,
  MetaVarName<"<address>">;

def shared: F<"shared">, HelpText<"Build a shared object">, Visibility<ELF_COFF_MACHO>;

def randomize_section_padding: JJ<"randomize-section-padding=">,
  HelpText<"Randomly insert padding between input sections and at the start of each segment using given seed">;

defm soname: Eq<"soname", "Set DT_SONAME">, Visibility<ELF_MACHO>;

defm sort_section:
  Eq<"sort-section", "Specifies sections sorting rule when linkerscript is used">;

def start_group: F<"start-group">,
  HelpText<"Ignored for compatibility with GNU unless you pass --warn-backrefs">;

def start_lib: F<"start-lib">,
  HelpText<"Start a grouping of objects that should be treated as if they were together in an archive">, Visibility<ELF_COFF_MACHO>;

def strip_all: F<"strip-all">, HelpText<"Strip all symbols. Implies --strip-debug">;

def strip_debug: F<"strip-debug">, HelpText<"Strip debugging information">, Visibility<ELF_MACHO>;

defm symbol_ordering_file:
  EEq<"symbol-ordering-file", "Layout sections to place symbols in the order specified by symbol ordering file">, Visibility<ELF_COFF_MACHO>;

defm sysroot: Eq<"sysroot", "Set the system root">, Visibility<ELF_MACHO>;

defm threads
    : EEq<"threads",
         "Number of threads. '1' disables multi-threading. By default all "
         "available hardware threads are used">, Visibility<ELF_COFF_MACHO>;

def trace: F<"trace">, HelpText<"Print the names of the input files">, Visibility<ELF_MACHO>;

defm trace_symbol: Eq<"trace-symbol", "Trace references to symbols">;

defm undefined: Eq<"undefined", "Force undefined symbol during linking">,
  MetaVarName<"<symbol>">, Visibility<ELF_COFF_MACHO>;

defm undefined_glob: EEq<"undefined-glob", "Force undefined symbol during linking">,
  MetaVarName<"<pattern>">, Visibility<ELF_COFF>;

def unique: F<"unique">, HelpText<"Creates a separate output section for every orphan input section">;

defm unresolved_symbols:
  Eq<"unresolved-symbols", "Determine how to handle unresolved symbols">, Visibility<ELF_COFF>;

defm undefined_version: B<"undefined-version",
  "Allow unused version in version script (disabled by default)",
  "Report version scripts that refer undefined symbols">;

defm rsp_quoting: EEq<"rsp-quoting", "Quoting style for response files">,
  MetaVarName<"[posix,windows]">, Visibility<ELF_COFF>;

def v: Flag<["-"], "v">, HelpText<"Display the version number">, Visibility<ELF_MACHO>;

def verbose: F<"verbose">, HelpText<"Verbose mode">, Visibility<ELF_COFF_MACHO>;

def version: F<"version">, HelpText<"Display the version number and exit">, Visibility<ELF_COFF_MACHO>;

defm version_script: Eq<"version-script", "Read a version script">;

defm warn_backrefs: BB<"warn-backrefs",
    "Warn about backward symbol references to extract archive members",
    "Do not warn about backward symbol references to extract archive members (default)">;

defm warn_backrefs_exclude
    : EEq<"warn-backrefs-exclude",
         "Glob describing an archive (or an object file within --start-lib) "
         "which should be ignored for --warn-backrefs.">,
      MetaVarName<"<glob>">;

defm warn_common: B<"warn-common",
    "Warn about duplicate common symbols",
    "Do not warn about duplicate common symbols (default)">;

defm warn_ifunc_textrel: BB<"warn-ifunc-textrel",
    "Warn about using ifunc symbols with text relocations",
    "Do not warn about using ifunc symbols with text relocations (default)">;

defm warn_symbol_ordering: BB<"warn-symbol-ordering",
    "Warn about problems with the symbol ordering file (default)",
    "Do not warn about problems with the symbol ordering file">;

def warn_unresolved_symbols: F<"warn-unresolved-symbols">,
  HelpText<"Report unresolved symbols as warnings">;

defm whole_archive: B<"whole-archive",
    "Force load of all members in a static library",
    "Do not force load of all members in a static library (default)">, Visibility<ELF_COFF_MACHO>;

def why_extract: JJ<"why-extract=">, HelpText<"Print to a file about why archive members are extracted">;

defm why_live
    : EEq<"why-live",
          "Report a chain of references preventing garbage collection for "
          "each symbol matching <glob>">,
      MetaVarName<"<glob>">, Visibility<ELF_MACHO>;

defm wrap : Eq<"wrap", "Redirect symbol references to __wrap_symbol and "
                       "__real_symbol references to symbol">,
            MetaVarName<"<symbol>">;

def z: JoinedOrSeparate<["-"], "z">, MetaVarName<"<option>">,
  HelpText<"Linker option extensions">;

def visual_studio_diagnostics_format : FF<"vs-diagnostics">,
HelpText<"Format diagnostics for Visual Studio compatibility">;

def package_metadata: JJ<"package-metadata=">, HelpText<"Emit a percent-encoded string to the .note.package section">;

// Aliases
def: Separate<["-"], "dT">, Alias<default_script>, HelpText<"Alias for --default-script">;
def: Separate<["-"], "f">, Alias<auxiliary>, HelpText<"Alias for --auxiliary">;
def: F<"call_shared">, Alias<Bdynamic>, HelpText<"Alias for --Bdynamic">;
def: F<"dy">, Alias<Bdynamic>, HelpText<"Alias for --Bdynamic">;
def: F<"dn">, Alias<Bstatic>, HelpText<"Alias for --Bstatic">;
def: F<"non_shared">, Alias<Bstatic>, HelpText<"Alias for --Bstatic">;
def: F<"static">, Alias<Bstatic>, HelpText<"Alias for --Bstatic">,
  Visibility<ELF_MACHO>;
def: Flag<["-"], "x">, Alias<discard_all>, Visibility<ELF_MACHO>, HelpText<"Alias for --discard-all">;
def: Flag<["-"], "X">, Alias<discard_locals>, HelpText<"Alias for --discard-locals">;
def: Flag<["-"], "q">, Alias<emit_relocs>, HelpText<"Alias for --emit-relocs">;
def: Flag<["-"], ")">, Alias<end_group>, HelpText<"Alias for --end-group">;
def: JoinedOrSeparate<["-"], "e">, Alias<entry>, Visibility<ELF_COFF_MACHO>, HelpText<"Alias for --entry">;
def: Flag<["-"], "E">, Alias<export_dynamic>, HelpText<"Alias for --export-dynamic">;
def: Separate<["-"], "F">, Alias<filter>, HelpText<"Alias for --filter">;
def: Separate<["-"], "b">, Alias<format>, HelpText<"Alias for --format">;
def: Separate<["--", "-"], "library">, Alias<library>, Visibility<ELF_COFF_MACHO>;
def: Joined<["--", "-"], "library=">, Alias<library>, Visibility<ELF_COFF_MACHO>;
def: Separate<["--", "-"], "library-path">, Alias<library_path>, Visibility<ELF_COFF_MACHO>;
def: Joined<["--", "-"], "library-path=">, Alias<library_path>, Visibility<ELF_COFF_MACHO>;
def: Flag<["-"], "n">, Alias<nmagic>, HelpText<"Alias for --nmagic">;
def: Flag<["-"], "N">, Alias<omagic>, HelpText<"Alias for --omagic">;
def: Joined<["--"], "output=">, Alias<o>, Visibility<ELF_COFF_MACHO>, HelpText<"Alias for -o">;
def: Separate<["--"], "output">, Alias<o>, Visibility<ELF_COFF_MACHO>, HelpText<"Alias for -o">;
def: F<"pic-executable">, Alias<pie>, HelpText<"Alias for --pie">;
def: Flag<["-"], "M">, Alias<print_map>, HelpText<"Alias for --print-map">;
def: Flag<["-"], "r">, Alias<relocatable>, HelpText<"Alias for --relocatable">;
def: JoinedOrSeparate<["-"], "R">, Alias<rpath>, HelpText<"Alias for --rpath">;
def: JoinedOrSeparate<["-"], "T">, Alias<script>, HelpText<"Alias for --script">;
def: F<"Bshareable">, Alias<shared>, HelpText<"Alias for --shared">;
def: JoinedOrSeparate<["-"], "h">, Alias<soname>, HelpText<"Alias for --soname">;
def: Flag<["-"], "(">, Alias<start_group>, HelpText<"Alias for --start-group">;
def: Flag<["-"], "s">, Alias<strip_all>, HelpText<"Alias for --strip-all">;
def: Flag<["-"], "S">, Alias<strip_debug>, Visibility<ELF_MACHO>, HelpText<"Alias for --strip-debug">;
def: Flag<["-"], "t">, Alias<trace>, Visibility<ELF_MACHO>, HelpText<"Alias for --trace">;
def: Joined<["-", "--"], "Ttext-segment=">, Alias<Ttext_segment>;
def: JoinedOrSeparate<["-"], "y">, Alias<trace_symbol>, HelpText<"Alias for --trace-symbol">;
def: JoinedOrSeparate<["-"], "u">, Alias<undefined>, Visibility<ELF_COFF_MACHO>, HelpText<"Alias for --undefined">;
def: Flag<["-"], "V">, Alias<v>, HelpText<"Alias for -v">;

// LTO-related options.

def lto_emit_asm: FF<"lto-emit-asm">,
  HelpText<"Emit assembly code">, Visibility<ELF_COFF>;
def lto_emit_llvm: FF<"lto-emit-llvm">,
  HelpText<"Emit LLVM-IR bitcode">, Visibility<ELF_COFF_MACHO>;
def lto_O: JJ<"lto-O">, MetaVarName<"<opt-level>">,
  HelpText<"Optimization level for LTO">, Visibility<ELF_COFF_MACHO>;
def lto_CGO: JJ<"lto-CGO">, MetaVarName<"<cgopt-level>">,
  HelpText<"Codegen optimization level for LTO">, Visibility<ELF_COFF_MACHO>;
def lto_partitions: JJ<"lto-partitions=">,
  HelpText<"Number of LTO codegen partitions">, Visibility<ELF_COFF>;
def lto_cs_profile_generate: FF<"lto-cs-profile-generate">,
  HelpText<"Perform context sensitive PGO instrumentation">, Visibility<ELF_COFF_MACHO>;
def lto_cs_profile_file: JJ<"lto-cs-profile-file=">,
  HelpText<"Context sensitive profile file path">, Visibility<ELF_COFF_MACHO>;
defm lto_pgo_warn_mismatch: BB<"lto-pgo-warn-mismatch",
  "turn on warnings about profile cfg mismatch (default)",
  "turn off warnings about profile cfg mismatch">, Visibility<ELF_COFF_MACHO>;
defm lto_known_safe_vtables : EEq<"lto-known-safe-vtables",
  "When --lto-validate-all-vtables-have-type-infos is enabled, skip validation on these vtables (_ZTV symbols)">;
def lto_obj_path_eq: JJ<"lto-obj-path=">, Visibility<ELF_COFF_MACHO>;
defm lto_validate_all_vtables_have_type_infos: BB<"lto-validate-all-vtables-have-type-infos",
  "Validate that all vtables have type infos for LTO link",
  "Do not validate that all vtables have type infos for LTO link">;
defm lto_whole_program_visibility: BB<"lto-whole-program-visibility",
  "Asserts that the LTO link has whole program visibility",
  "Asserts that the LTO link does not have whole program visibility">;
def disable_verify: F<"disable-verify">, Visibility<ELF_MACHO>;
defm mllvm: Eq<"mllvm", "Additional arguments to forward to LLVM's option processing">, Visibility<ELF_COFF_MACHO>;
def save_temps: F<"save-temps">, HelpText<"Save intermediate LTO compilation results">, Visibility<ELF_COFF_MACHO>;
def save_temps_eq: JJ<"save-temps=">, HelpText<"Save select intermediate LTO compilation results">,
  Values<"resolution,preopt,internalize,opt,precodegen,prelink">, Visibility<ELF_COFF>;
def lto_basic_block_sections: JJ<"lto-basic-block-sections=">,
  HelpText<"Enable basic block sections for LTO">;
defm lto_basic_block_address_map: BB<"lto-basic-block-address-map",
  "Emit basic block address map for LTO",
  "Do not emit basic block address map for LTO (default)">;
defm lto_unique_basic_block_section_names: BB<"lto-unique-basic-block-section-names",
    "Give unique names to every basic block section for LTO",
    "Do not give unique names to every basic block section for LTO (default)">;
defm shuffle_sections: EEq<"shuffle-sections",
  "Shuffle matched sections using the given seed before mapping them to the output sections. "
  "If -1, reverse the section order. If 0, use a random seed">,
  MetaVarName<"<section-glob>=<seed>">;
defm fat_lto_objects: BB<"fat-lto-objects",
    "Use the .llvm.lto section, which contains LLVM bitcode, in fat LTO object files to perform LTO.",
    "Ignore the .llvm.lto section in relocatable object files (default).">, Visibility<ELF_COFF>;

def: J<"plugin-opt=O">, Alias<lto_O>, HelpText<"Alias for --lto-O">;
def: F<"plugin-opt=disable-verify">, Alias<disable_verify>, HelpText<"Alias for --disable-verify">;
def plugin_opt_dwo_dir_eq: J<"plugin-opt=dwo_dir=">,
  HelpText<"Directory to store .dwo files when LTO and debug fission are used">, Visibility<ELF_COFF>;
def plugin_opt_emit_asm: F<"plugin-opt=emit-asm">,
  Alias<lto_emit_asm>, HelpText<"Alias for --lto-emit-asm">;
def plugin_opt_emit_llvm: F<"plugin-opt=emit-llvm">,
  Alias<lto_emit_llvm>, HelpText<"Alias for --lto-emit-llvm">;
def: J<"plugin-opt=lto-partitions=">, Alias<lto_partitions>, HelpText<"Alias for --lto-partitions">;
def plugin_opt_mcpu_eq: J<"plugin-opt=mcpu=">, Visibility<ELF_MACHO>;
def: F<"plugin-opt=cs-profile-generate">,
  Alias<lto_cs_profile_generate>, HelpText<"Alias for --lto-cs-profile-generate">;
def: J<"plugin-opt=cs-profile-path=">,
  Alias<lto_cs_profile_file>, HelpText<"Alias for --lto-cs-profile-file">;
def: J<"plugin-opt=obj-path=">,
  Alias<lto_obj_path_eq>,
  HelpText<"Alias for --lto-obj-path=">;
def: F<"plugin-opt=save-temps">, Alias<save_temps>, HelpText<"Alias for --save-temps">;

// clang -flto passes its LTO options to ld.lld as -plugin-opt=.
def plugin_opt_eq_minus: J<"plugin-opt=-">,
  HelpText<"Specify an LLVM option for compatibility with LLVMgold.so">;

// Options listed below are silently ignored for now for compatibility.
def: Flag<["-"], "d">;
def: Flag<["-"], "g">;
def: F<"long-plt">;
def: FF<"no-add-needed">;
def: F<"no-copy-dt-needed-entries">;
def: F<"no-ctors-in-init-array">;
def: F<"no-keep-memory">;
def: Separate<["--", "-"], "rpath-link">;
def: J<"rpath-link=">;
def: F<"secure-plt">;
def: F<"sort-common">;
def: F<"stats">;
def: F<"warn-execstack">;
def: F<"warn-once">;
def: F<"warn-shared-textrel">;
def: JoinedOrSeparate<["-"], "G">;

// Hidden option used to opt-in to additional output checks.
defm check_dynamic_relocations: BB<"check-dynamic-relocations",
    "Perform additional validation of the written dynamic relocations",
    "Do not perform additional validation of the written dynamic relocations">,
  Flags<[HelpHidden]>;

// Hidden option, used by clang's -fsanitize=memtag-* option to emit an ELF note
// to designate what kinds of memory (stack/heap) should be protected using
// ARM's MTE on armv8.5+. This note is Android-specific and it is used only in
// older SDK versions.
defm android_memtag_note
    : BB<"android-memtag-note", "Emit the Android-specific legacy memtag note",
         "">;

//===----------------------------------------------------------------------===//
// lld-link (COFF) only
//===----------------------------------------------------------------------===//

class CF<string name> : Flag<["--"], name>, Visibility<[COFFOption]>;
class CJ<string name> : Joined<["--"], name>, Visibility<[COFFOption]>;

multiclass CEq<string name, string help> {
  def NAME : SeparateOrEq<["--"], name>, HelpText<help>,
             Visibility<[COFFOption]>;
}

multiclass CB<string name, string help1, string help2> {
  def NAME : Flag<["--"], name>, HelpText<help1>, Visibility<[COFFOption]>;
  def no_ # NAME : Flag<["--"], "no-" # name>, HelpText<help2>,
                   Visibility<[COFFOption]>;
}

// Inputs and symbols.
defm aligncomm : CEq<"aligncomm", "Set the alignment of a common symbol">,
  MetaVarName<"<symbol>,<log2-alignment>">;
defm alternatename : CEq<"alternatename",
  "Make <from> a weak alias of <to> if <from> stays undefined">,
  MetaVarName<"<from>=<to>">;
defm arm64xsameaddress : CEq<"arm64x-same-address",
  "Generate a thunk for the symbol with the same address in both native and "
  "EC views on ARM64X">;
defm defaultlib : CEq<"defaultlib", "Add a library after the other inputs">;
def nodefaultlib_all : CF<"nodefaultlib">,
  HelpText<"Ignore the default libraries named by the inputs">;
def nodefaultlib : CJ<"nodefaultlib=">,
  HelpText<"Ignore one default library named by the inputs">;
defm export : CEq<"export", "Export a symbol">,
  MetaVarName<"<name>[=<internal>][,@<ordinal>[,NONAME]][,DATA][,PRIVATE]">;
defm deffile : CEq<"def", "Read exports from a module-definition file">;
defm defarm64native : CEq<"def-arm64-native",
  "Read the native view's exports of a hybrid image from a module-definition "
  "file">;
defm failifmismatch : CEq<"failifmismatch",
  "Report an error if another input sets <key> to a different value">,
  MetaVarName<"<key>=<value>">;
defm include_optional : CEq<"include-optional",
  "Add an undefined symbol that may stay undefined">;
def force_multipleres : CF<"allow-multiple-resources">,
  HelpText<"Allow duplicate resources">;
defm ignore : CEq<"ignore-warning",
  "Silence the warnings LNK4037, LNK4099, LNK4217, longsections or "
  "importeddllmain">;
defm discard_section : CEq<"discard-section", "Discard input sections by name">;
defm vfsoverlay : CEq<"vfsoverlay",
  "Look up --defaultlib libraries through a VFS overlay YAML file">;
def lldignoreenv : CF<"ignore-lib-env">,
  HelpText<"Do not search %LIB% or the detected MSVC and Windows SDK paths">;
defm winsysroot : CEq<"winsysroot",
  "Search the MSVC and Windows SDK libraries under this root">;
defm vctoolsdir : CEq<"vctoolsdir", "Set the location of the MSVC tools">;
defm vctoolsversion : CEq<"vctoolsversion", "Select the MSVC tools version">;
defm winsdkdir : CEq<"winsdkdir", "Set the location of the Windows SDK">;
defm winsdkversion : CEq<"winsdkversion", "Select the Windows SDK version">;
defm diasdkdir : CEq<"diasdkdir", "Set the location of the DIA SDK">;

// The image.
def noentry : CF<"no-entry">,
  HelpText<"Link a DLL without an entry point">;
defm subsystem : CEq<"subsystem", "Set the subsystem and its version">,
  MetaVarName<"<name>[:<major>[.<minor>]]">;
defm stack : CEq<"stack", "Set the stack reserve and commit sizes">,
  MetaVarName<"<reserve>[,<commit>]">;
defm heap : CEq<"heap", "Set the heap reserve and commit sizes">,
  MetaVarName<"<reserve>[,<commit>]">;
defm align : CEq<"section-alignment", "Set the section alignment">;
defm filealign : CEq<"file-alignment",
  "Set the section alignment in the output file">;
defm image_version : CEq<"image-version", "Set the image version">,
  MetaVarName<"<major>[.<minor>]">;
defm timestamp : CEq<"timestamp", "Set the PE header timestamp">;
def repro : Flag<["--"], "brepro">, Visibility<[COFFOption, MachOOption]>,
  HelpText<"Reproducible output: no time stamps (COFF: a hash of the image "
           "as the PE header timestamp)">;
defm stub : CEq<"dos-stub", "Use this file as the DOS stub">;
defm merge : CEq<"merge", "Merge section <from> into <to>">,
  MetaVarName<"<from>=<to>">;
defm section : CEq<"section", "Set the attributes of a section">,
  MetaVarName<"<name>,[[!]{DEKPRSW}]">;
defm sectionlayout : CEq<"section-layout",
  "Read the order of output sections from a file">;
defm implib : CEq<"out-implib", "Write an import library">;
defm incremental : CB<"incremental",
  "Keep an unchanged import library's file",
  "Always rewrite the import library (default)">;
defm delayload : CEq<"delayload", "Load this DLL at its first call">;
defm guard : CEq<"guard", "Control Flow Guard">,
  MetaVarName<"[cf,nocf,longjmp,nolongjmp,ehcont,noehcont]">;
def functionpadmin : CF<"function-pad-min">,
  HelpText<"Pad functions for hotpatching by the machine's default">;
def functionpadmin_opt : CJ<"function-pad-min=">,
  HelpText<"Pad functions for hotpatching by this many bytes">;
def dependentloadflag : CF<"dependent-load-flag">;
def dependentloadflag_opt : CJ<"dependent-load-flag=">,
  HelpText<"Set the load flags of the image's static imports">;
def driver : CF<"driver">, HelpText<"Write a kernel mode driver">;
def driver_eq : CJ<"driver=">,
  HelpText<"Write a kernel mode driver with these PE header bits">,
  MetaVarName<"[wdm,uponly]">;
defm swaprun : CEq<"swaprun", "Run the image from swap">,
  MetaVarName<"[cd,net]">;
def release : CF<"release">, HelpText<"Set the PE header checksum">;
def profile : CF<"profile">,
  HelpText<"Keep the image usable by profilers (no ICF)">;
defm branch_relax : CB<"branch-relax",
  "Shorten x86-64 jumps whose targets are in range",
  "Do not shorten jumps (default)">;
defm allowbind : CB<"bind", "Allow binding the image's imports (default)",
  "Mark the image as not bindable">;
defm allowisolation : CB<"isolation", "Enable DLL isolation (default)",
  "Disable DLL isolation">;
defm appcontainer : CB<"appcontainer",
  "Run the image only in an app container",
  "Run the image outside app containers too (default)">;
defm cetcompat : CB<"cetcompat",
  "Mark the image as CET shadow stack compatible",
  "Do not mark the image as CET shadow stack compatible (default)">;
defm cetcompatstrict : CB<"cetcompat-strict",
  "Mark the image as CET shadow stack compatible in strict mode",
  "Do not use strict mode (default)">;
defm cetdynamicapisinproc : CB<"cet-dynamic-apis-in-proc",
  "Allow CET dynamic APIs only in process",
  "Do not restrict CET dynamic APIs (default)">;
defm cetipvalidationrelaxed : CB<"cet-ip-validation-relaxed",
  "Relax CET context IP validation",
  "Do not relax CET context IP validation (default)">;
defm dynamicbase : CB<"dynamicbase", "Enable ASLR (default unless --fixed)",
  "Disable ASLR">;
defm fixed : CB<"fixed", "Write no base relocations",
  "Write base relocations (default)">;
defm highentropyva : CB<"high-entropy-va", "Enable 64-bit ASLR (default)",
  "Disable 64-bit ASLR">;
defm hotpatchcompatible : CB<"hotpatch-compatible",
  "Mark the image as hotpatch compatible",
  "Do not mark the image as hotpatch compatible (default)">;
defm integritycheck : CB<"integrity-check",
  "Set the FORCE_INTEGRITY bit in the PE header",
  "Do not set the FORCE_INTEGRITY bit (default)">;
defm largeaddressaware : CB<"large-address-aware",
  "Enable large addresses (default)", "Disable large addresses">;
defm nxcompat : CB<"nxcompat", "Enable data execution prevention (default)",
  "Disable data execution prevention">;
defm tsaware : CB<"tsaware", "Mark the image Terminal Server aware (default)",
  "Do not mark the image Terminal Server aware">;

// Manifests.
defm manifest : CEq<"manifest",
  "Write the manifest beside the image (side), into it (embed) or not (no)">,
  MetaVarName<"[side,embed,no]">;
defm manifest_id : CEq<"manifest-id",
  "Resource ID of an embedded manifest (default: 1, a DLL's 2)">;
defm manifestuac : CEq<"manifest-uac", "User access control of the manifest">;
defm manifestfile : CEq<"manifest-file", "Path of a side-by-side manifest">;
defm manifestdependency : CEq<"manifest-dependency",
  "Add a <dependency> element to the manifest">;
defm manifestinput : CEq<"manifest-input",
  "Merge this manifest into the embedded one">;

// Debug information.
def debug : CF<"debug">, HelpText<"Write debug information and a PDB">;
def debug_opt : CJ<"debug=">, HelpText<"Write this debug information">,
  MetaVarName<"[full,ghash,noghash,dwarf,nodwarf,symtab,nosymtab,none]">;
defm debugtype : CEq<"debug-type", "Debug directory entries to write">,
  MetaVarName<"[cv,pdata,fixup]">;
defm pdb : CEq<"pdb", "PDB file path">;
defm pdbaltpath : CEq<"pdb-altpath", "PDB file path to embed in the image">;
defm pdbpagesize : CEq<"pdb-page-size", "PDB page size">;
defm pdbstripped : CEq<"pdb-stripped", "Stripped PDB file path">;
defm pdbstream : CEq<"pdb-stream",
  "Embed the contents of <file> in the PDB as named stream <name>">,
  MetaVarName<"<name>=<file>">;
defm pdb_source_path : CEq<"pdb-source-path",
  "Make relative source file paths in the PDB absolute under this path">;
defm natvis : CEq<"natvis", "Embed this natvis file in the PDB">;
def nodbgdirmerge : CF<"no-debug-dir-merge">,
  HelpText<"Write the debug directory in a separate section">;

// Diagnostics and maps.
defm lldmap_file : CEq<"lld-map", "Write lld's map of the link to a file">;
defm map_info : CEq<"map-info", "Add this information to the -Map file">,
  MetaVarName<"[exports]">;
def summary : CF<"summary">, HelpText<"Print link statistics">;
def print_search_paths : CF<"print-search-paths">,
  HelpText<"Print the library search paths">;
defm prefetch_inputs : CB<"prefetch-inputs",
  "Ask the OS to read the inputs early", "Do not prefetch inputs (default)">;

//===----------------------------------------------------------------------===//
// ld64.lld (Mach-O) only
//===----------------------------------------------------------------------===//

class MF<string name> : Flag<["--"], name>, Visibility<[MachOOption]>;
class MJ<string name> : Joined<["--"], name>, Visibility<[MachOOption]>;
class MM<string name, int n> : MultiArg<["--"], name, n>,
                               Visibility<[MachOOption]>;

multiclass MEq<string name, string help> {
  def NAME : SeparateOrEq<["--"], name>, HelpText<help>,
             Visibility<[MachOOption]>;
}

multiclass MB<string name, string help1, string help2> {
  def NAME : Flag<["--"], name>, HelpText<help1>, Visibility<[MachOOption]>;
  def no_ # NAME : Flag<["--"], "no-" # name>, HelpText<help2>,
                   Visibility<[MachOOption]>;
}

// The output.
def execute : MF<"execute">, HelpText<"Produce a main executable (default)">;
def bundle : MF<"bundle">, HelpText<"Produce a bundle">;
def preload : MF<"preload">,
  HelpText<"Produce an unsegmented binary for embedded systems">;
defm arch : MEq<"arch", "The architecture (x86_64, arm64, arm64e)">;
def platform_version : MM<"platform-version", 3>,
  MetaVarName<"<platform> <min_version> <sdk_version>">,
  HelpText<"Platform (macos, ios, tvos, watchos, xros, bridgeos, "
           "mac-catalyst, ios-sim, tvos-sim, watchos-sim, xros-sim, "
           "driverkit) and version numbers">;
defm final_output : MEq<"final-output",
  "Install name of a dylib without --soname">;
defm compatibility_version : MEq<"compatibility-version",
  "Compatibility version of this library">;
defm current_version : MEq<"current-version", "Current version of this library">;
def mark_dead_strippable_dylib : MF<"mark-dead-strippable-dylib">,
  HelpText<"Let clients that use none of the dylib's symbols drop it">;
defm pagezero_size : MEq<"pagezero-size",
  "Hex size of the unreadable segment at address zero">;
defm bundle_loader : MEq<"bundle-loader",
  "Resolve undefined symbols from this executable">;
defm headerpad : MEq<"headerpad",
  "Hex size of extra space for the load commands (default: 0x20)">;
def headerpad_max_install_names : MF<"headerpad-max-install-names">,
  HelpText<"Leave space for every load-command path to grow to MAXPATHLEN">;
defm dyld_env : MEq<"dyld-env", "Add an LC_DYLD_ENVIRONMENT variable">;
defm sub_library : MEq<"sub-library", "Re-export the dylib as <name>">;
defm sub_umbrella : MEq<"sub-umbrella", "Re-export the framework as <name>">;
defm allowable_client : MEq<"allowable-client",
  "Allow this dylib, framework or executable to link to the dylib">;
defm client_name : MEq<"client-name",
  "Match the --allowable-client names of the linked dylibs with <name>">;
defm umbrella : MEq<"umbrella",
  "Re-export this dylib through the umbrella framework <name>">;
def no_uuid : MF<"no-uuid">, HelpText<"Do not write an LC_UUID load command">;
defm adhoc_codesign : MB<"adhoc-codesign",
  "Write an ad-hoc code signature (default for arm64)",
  "Do not write an ad-hoc code signature (default for x86_64)">;
defm data_const : MB<"data-const",
  "Move read-only data into the __DATA_CONST segment",
  "Keep read-only data in the __DATA segment">;
defm application_extension : MB<"application-extension",
  "Mark the output as safe for application extensions",
  "Do not mark the output as safe for application extensions (default)">;
defm function_starts : MB<"function-starts",
  "Write the table of function start addresses (default)",
  "Do not write the table of function start addresses">;
defm data_in_code_info : MB<"data-in-code-info",
  "Write the data-in-code table (default)", "Do not write the data-in-code table">;
def encryptable : MF<"encryptable">,
  HelpText<"Write an LC_ENCRYPTION_INFO load command">;
def no_encryption : MF<"no-encryption">,
  HelpText<"Do not write an LC_ENCRYPTION_INFO load command">;
defm fixup_chains : MB<"fixup-chains", "Write chained fixups",
  "Write dyld opcodes instead of chained fixups">;
def init_offsets : MF<"init-offsets">,
  HelpText<"Write initializers as offsets in __init_offsets">;
defm objc_relative_method_lists : MB<"objc-relative-method-lists",
  "Write relative Objective-C method lists",
  "Write absolute Objective-C method lists">;
def objc_stubs_fast : MF<"objc-stubs-fast">,
  HelpText<"Write larger Objective-C stubs with fewer jumps (default)">;
def objc_stubs_small : MF<"objc-stubs-small">,
  HelpText<"Write smaller Objective-C stubs with more jumps">;
def interposable : MF<"interposable">,
  HelpText<"Access every exported symbol indirectly">;
def flat_namespace : MF<"flat-namespace">,
  HelpText<"Resolve symbols from all dylibs, direct and transitive">;
def twolevel_namespace : MF<"twolevel-namespace">,
  HelpText<"Make dyld look up symbols by (dylib, name) pairs (default)">;
def sectcreate : MM<"sectcreate", 3>,
  MetaVarName<"<segment> <section> <file>">,
  HelpText<"Create <section> in <segment> from the contents of <file>">;
def add_empty_section : MM<"add-empty-section", 2>,
  MetaVarName<"<segment> <section>">,
  HelpText<"Create an empty <section> in <segment>">;
def rename_section : MM<"rename-section", 4>,
  MetaVarName<"<from_segment> <from_section> <to_segment> <to_section>">,
  HelpText<"Rename <from_segment>/<from_section> as <to_segment>/<to_section>">;
def rename_segment : MM<"rename-segment", 2>,
  MetaVarName<"<from_segment> <to_segment>">,
  HelpText<"Rename <from_segment> as <to_segment>">;
def sectalign : MM<"sectalign", 3>,
  MetaVarName<"<segment> <section> <boundary>">,
  HelpText<"Align <section> of <segment> to the hex power of two <boundary>">;
def segprot : MM<"segprot", 3>,
  MetaVarName<"<segment> <max> <init>">,
  HelpText<"Set the maximum and initial protection (r/w/x/-) of <segment>">;
defm slop_scale_eq : MEq<"slop-scale",
  "Branch slop scale for thunk ranges (default: 256)">;

// Inputs.
defm F : MEq<"framework-path", "Add <dir> to the framework search path">,
  MetaVarName<"<dir>">;
defm framework : MEq<"framework", "Link <name>.framework/<name>">;
defm weak_framework : MEq<"weak-framework",
  "Like --framework, with weak imports">;
defm needed_framework : MEq<"needed-framework",
  "Like --framework, kept by --dead-strip-dylibs">;
defm reexport_framework : MEq<"reexport-framework",
  "Like --framework, and re-export its symbols">;
def weak_l : MJ<"weak-l=">, HelpText<"Like -l<name>, with weak imports">;
def needed_l : MJ<"needed-l=">,
  HelpText<"Like -l<name>, kept by --dead-strip-dylibs">;
def reexport_l : MJ<"reexport-l=">,
  HelpText<"Like -l<name>, and re-export its symbols">;
def hidden_l : MJ<"hidden-l=">,
  HelpText<"Like -l<name>, loading its symbols with hidden visibility">;
defm weak_library : MEq<"weak-library", "Like <path>, with weak imports">;
defm needed_library : MEq<"needed-library",
  "Like <path>, kept by --dead-strip-dylibs">;
defm reexport_library : MEq<"reexport-library",
  "Like <path>, and re-export its symbols">;
defm load_hidden : MEq<"load-hidden",
  "Load a static library's symbols with hidden visibility">;
defm filelist : MEq<"filelist", "Read input file names from <file>[,<dir>]">;
def search_paths_first : MF<"search-paths-first">,
  HelpText<"Look for lib<name>.dylib and lib<name>.a in each directory (default)">;
def search_dylibs_first : MF<"search-dylibs-first">,
  HelpText<"Look for lib<name>.dylib in all directories before lib<name>.a">;
def ObjC : MF<"objc">,
  HelpText<"Load the static archive members that define Objective-C classes "
           "or categories">;
def force_load_swift_libs : MF<"force-load-swift-libs">,
  HelpText<"Load whole the Swift libraries named by LC_LINKER_OPTIONs">;
def no_implicit_dylibs : MF<"no-implicit-dylibs">,
  HelpText<"Do not optimize transitive public dylib references">;
def dead_strip_dylibs : MF<"dead-strip-dylibs">,
  HelpText<"Drop dylibs that nothing reachable uses">;
def ignore_auto_link : MF<"ignore-auto-link">,
  HelpText<"Ignore LC_LINKER_OPTIONs">;
defm ignore_auto_link_option : MEq<"ignore-auto-link-option",
  "Ignore one auto-linked library or framework">;
def strict_auto_link : MF<"strict-auto-link">,
  HelpText<"Warn about missing libraries and frameworks of LC_LINKER_OPTIONs">;
def print_dylib_search : MF<"print-dylib-search">,
  HelpText<"Print the paths searched for dylibs">;
defm read_workers : MEq<"read-workers",
  "Number of workers that preload input files (default: 0, disabled)">;

// Symbols.
defm exported_symbol : MEq<"exported-symbol",
  "Keep <symbol> global and make the others private externs">;
defm exported_symbols_list : MEq<"exported-symbols-list",
  "Keep the symbols of <file> global and make the others private externs">;
def no_exported_symbols : MF<"no-exported-symbols">,
  HelpText<"Export no symbols">;
defm unexported_symbol : MEq<"unexported-symbol",
  "Make the global <symbol> a private extern">;
defm unexported_symbols_list : MEq<"unexported-symbols-list",
  "Make the global symbols of <file> private externs">;
def alias : MM<"alias", 2>, MetaVarName<"<symbol_name> <alternate_name>">,
  HelpText<"Create a symbol alias with default global visibility">;
defm U : MEq<"allow-undefined", "Allow <symbol> to stay undefined">;
defm undefined_treatment : MEq<"undefined-treatment",
  "Treat undefined symbols as error (default), warning, suppress or "
  "dynamic_lookup">;
defm non_global_symbols_strip_list : MEq<"non-global-symbols-strip-list",
  "Remove the non-global symbols of <file> from the symbol table">;
defm non_global_symbols_no_strip_list : MEq<"non-global-symbols-no-strip-list",
  "Keep only the non-global symbols of <file> in the symbol table">;
defm oso_prefix : MEq<"oso-prefix",
  "Remove <path> from OSO symbols in the debug map">;
defm add_ast_path : MEq<"add-ast-path", "Write <path> as an AST STABS entry">;
def ignore_optimization_hints : MF<"ignore-optimization-hints">,
  HelpText<"Ignore linker optimization hints">;
def why_load : MF<"why-load">,
  HelpText<"Print why each archive member is loaded">;
defm dependency_info : MEq<"dependency-info", "Write dependency info">;
def arch_errors_fatal : MF<"arch-errors-fatal">,
  HelpText<"Report inputs of other architectures as errors">;
def arch_multiple : MF<"arch-multiple">,
  HelpText<"Name the architecture in diagnostics">;
def check_category_conflicts : MF<"check-category-conflicts">,
  HelpText<"Check for conflicts between category and class methods">;

// Strings, ICF and dead stripping.
def icf_safe_thunks : MF<"icf=safe_thunks">,
  HelpText<"Like --icf=safe, but fold address-significant functions into "
           "thunks">;
def keep_icf_stabs : MF<"keep-icf-stabs">,
  HelpText<"Write STABS entries for the symbols that ICF folded">;
defm deduplicate_strings : MB<"deduplicate-strings",
  "Deduplicate strings (default)", "Do not deduplicate strings">;
def no_deduplicate_symbol_strings : MF<"no-deduplicate-symbol-strings">,
  HelpText<"Do not deduplicate the strings of the symbol table">;
def dead_strip_duplicates : MF<"dead-strip-duplicates">,
  HelpText<"Do not report duplicate symbols that dead stripping removes">;
defm separate_cstring_literal_sections : MB<"separate-cstring-literal-sections",
  "Keep cstring literals in the sections they name",
  "Put cstring literals into __cstring (default)">;
defm tail_merge_strings : MB<"tail-merge-strings", "Tail-merge strings",
  "Do not tail-merge strings (default)">;
defm strip_swift_force_load : MB<"strip-swift-force-load",
  "Strip the Swift FORCE_LOAD sections that hold fixups",
  "Keep the Swift FORCE_LOAD sections (default)">;

// Warnings.
defm warn_dylib_install_name : MB<"warn-dylib-install-name",
  "Warn about --soname without -shared",
  "Do not warn about --soname without -shared (default)">;
defm warn_duplicate_rpath : MB<"warn-duplicate-rpath",
  "Warn about a repeated -rpath (default)",
  "Do not warn about a repeated -rpath">;
defm warn_thin_archive_missing_members : MB<"warn-thin-archive-missing-members",
  "Warn about missing members of thin archives (default)",
  "Do not warn about missing members of thin archives">;
defm warn_missing_subsections_via_symbols
    : MB<"warn-missing-subsections-via-symbols",
         "Warn about objects without MH_SUBSECTIONS_VIA_SYMBOLS",
         "Do not warn about objects without MH_SUBSECTIONS_VIA_SYMBOLS "
         "(default)">;
