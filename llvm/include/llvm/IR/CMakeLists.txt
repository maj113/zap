set(LLVM_TARGET_DEFINITIONS Attributes.td)
llvm_tablegen(Attributes.inc -gen-attrs)

set(LLVM_TARGET_DEFINITIONS RuntimeLibcalls.td)
llvm_tablegen(RuntimeLibcalls.inc -gen-runtime-libcalls)

set(LLVM_TARGET_DEFINITIONS Intrinsics.td)
llvm_tablegen(IntrinsicImpl.inc -gen-intrinsic-impl)
llvm_tablegen(IntrinsicEnums.inc -gen-intrinsic-enums)
llvm_tablegen(IntrinsicsAArch64.h -gen-intrinsic-enums -intrinsic-prefix=aarch64)
llvm_tablegen(IntrinsicsX86.h -gen-intrinsic-enums -intrinsic-prefix=x86)
add_public_tablegen_target(intrinsics_gen)
