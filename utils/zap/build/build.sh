#!/bin/sh
# Builds Zap on Linux with its build tool (build.cpp here, a release's bin/zap-build) and the rules in rules/, as
# build.cmd on Windows: build.sh --out BUILD_DIR [--jobs N] [--option MODE]... [--verbose] [--times] [--dump FILE]
# [TARGET...]. The toolchain lands in BUILD_DIR/toolchain, the build tree in BUILD_DIR/tree. The bootstrap is
# ZAP_LLVM_BIN, else the Linux asset of the Zap release that toolchain.json pins, which this script fetches into
# ${ZAP_TOOLCHAIN_CACHE:-${XDG_CACHE_HOME:-~/.cache}/zap-toolchain}/TAG when it is missing (curl, sha256sum, tar, xz;
# one fetch at a time per cache), also for a build directory that has a tool already (one built before a change of the
# pin needs the new toolchain to rebuild itself). The tool of BUILD_DIR runs, else the bootstrap's zap-build (a stock
# LLVM has none: then its clang compiles build.cpp); it takes the build directory's lock and hands the run to the tool
# compiled from this checkout, which it first rebuilds when this checkout's build.cpp changed.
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
bin=${ZAP_LLVM_BIN:-}
if [ -z "$bin" ]; then
    pin=$(tr -d '\n' < "$here/toolchain.json")
    # the last value of a key: the "linux" object's "asset" and "sha256" follow the Windows ones
    value() { printf '%s' "$pin" | sed -n "s/.*\"$1\": *\"\([^\"]*\)\".*/\1/p"; }
    tag=$(value tag)
    cache=${ZAP_TOOLCHAIN_CACHE:-${XDG_CACHE_HOME:-$HOME/.cache}/zap-toolchain}
    bin=$cache/$tag/bin
    mkdir -p "$cache"
    exec 8> "$cache/.lock"
    flock 8
    if [ ! -x "$bin/zap-build" ]; then
        asset=$(value asset)
        staging=$(mktemp -d "$cache/.$tag.XXXXXX")
        trap 'rm -rf "$staging"' EXIT
        echo "build: fetching the bootstrap toolchain $tag" >&2
        curl --fail --silent --show-error --location --retry 5 \
            "https://github.com/$(value repository)/releases/download/$tag/$asset" -o "$staging/$asset"
        echo "$(value sha256)  $staging/$asset" | sha256sum --check --status ||
            { echo "build: $asset of $tag does not have the pinned SHA-256" >&2; exit 1; }
        mkdir "$staging/toolchain"
        tar -xJf "$staging/$asset" -C "$staging/toolchain"
        rm -rf "$cache/$tag"
        mv "$staging/toolchain" "$cache/$tag"
        rm -rf "$staging"
        trap - EXIT
    fi
    exec 8>&-
fi
[ -x "$bin/clang" ] || { echo "build: no bootstrap toolchain in $bin" >&2; exit 1; }
if [ ! -x "$tool" ]; then
    if [ -x "$bin/zap-build" ]; then
        tool=$bin/zap-build
    else # a stock LLVM: its clang compiles the tool
        mkdir -p "$out/tree"
        "$bin/clang" -Oz -std=c++23 -nostdinc -ffreestanding -fms-extensions -fno-exceptions -fno-rtti \
            -fno-stack-protector -fno-vectorize -fno-slp-vectorize -fno-unroll-loops -Wall -Wextra -fuse-ld=lld \
            -nostdlib -static -I "$here/include" -o "$tool" "$here/build.cpp"
    fi
fi
status=0
"$tool" --checkout "$checkout" --tool "$here/build.cpp" --pin "$here/toolchain.json" --rules "$here/rules" \
    -KeepIntermediates "$@" || status=$?
# 100: the tool found no toolchain where the pin or ZAP_LLVM_BIN says
[ "$status" != 100 ] || echo "build: the build tool found no toolchain (looked for $bin)" >&2
exit "$status"
