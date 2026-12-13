#!/bin/sh
# Builds Zap on Linux with its build tool (build.cpp here, the reference app's tools/build.cpp) and the rules in rules/, as
# build.cmd on Windows: build.sh --out BUILD_DIR [--jobs N] [--verbose] [--times] [--dump FILE] [TARGET...]. The
# toolchain lands in BUILD_DIR/toolchain, the build tree in BUILD_DIR/tree. The tool of BUILD_DIR, else one compiled
# here with the bootstrap toolchain of toolchain.json (${ZAP_TOOLCHAIN_CACHE:-${XDG_CACHE_HOME:-~/.cache}/
# zap-toolchain}/TAG), takes the build directory's lock and hands the run to the tool compiled from this checkout.
set -e
here=$(cd "$(dirname "$0")" && pwd -P)
checkout=$(cd "$here/../../.." && pwd -P)
out=
previous=
for argument in "$@"; do
    [ "$previous" != --out ] || out=$argument
    previous=$argument
done
[ -n "$out" ] || { echo "build: needs --out BUILD_DIR" >&2; exit 2; }
tool=$out/tree/launcher
if [ ! -x "$tool" ]; then
    tag=$(sed -n 's/.*"tag": *"\([^"]*\)".*/\1/p' "$here/toolchain.json")
    cache=${ZAP_TOOLCHAIN_CACHE:-${XDG_CACHE_HOME:-$HOME/.cache}/zap-toolchain}
    [ -x "$cache/$tag/bin/clang" ] || { echo "build: no bootstrap toolchain in $cache/$tag/bin" >&2; exit 1; }
    mkdir -p "$out/tree"
    "$cache/$tag/bin/clang" -Oz -std=c++23 -nostdinc -ffreestanding -fms-extensions -fno-exceptions -fno-rtti \
        -fno-stack-protector -fno-vectorize -fno-slp-vectorize -fno-unroll-loops -Wall -Wextra -fuse-ld=lld -nostdlib \
        -static -I "$here/include" -o "$tool" "$here/build.cpp"
fi
exec "$tool" --checkout "$checkout" --tool "$here/build.cpp" --pin "$here/toolchain.json" --rules "$here/rules" \
    -KeepIntermediates "$@"
