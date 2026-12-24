#!/bin/sh
# Build priv/edge/nifs/lazy_html-VERSION/: lazy_html (the HTML parser of
# Phoenix.LiveViewTest, a C++ NIF with fine and lexbor) as a NIF library
# in WebAssembly (docs/NIFS.md, "C++"). beam.com puts it into the edge part
# of a program with this version of lazy_html (beam_com_wasm:with_nifs/2).
# The native program uses the precompiled NIF library of the package.
#
#   ZIG=zig scripts/lazy_html.sh [VERSION...]
#
# VERSION: 0.1.16 or 0.1.17 (default: both). A new version needs its line
# in lazy_html_pins, and its patches in patches/lazy_html/VERSION/.
#
# ZIG: Zig 0.17 (its C and C++ compilers for wasm32-wasi). NIF_INCLUDE:
# the headers of "beam.com --nif-include" (default: that command). WORK:
# the directory of the sources and objects (default: tmp/lazy_html).
set -eu
root=$(cd "$(dirname "$0")/.." && pwd)
: "${ZIG:?set ZIG to Zig 0.17}"
include=${NIF_INCLUDE:-$(beam.com --nif-include)}
top=${WORK:-$root/tmp/lazy_html}

# lazy_html_pins VERSION: the outer checksum of the package of hex.pm (as
# in mix.lock), and the commit of lexbor (@lexbor_git_sha of its mix.exs).
lazy_html_pins() {
    case $1 in
        0.1.16) echo "bb0ee0376a94a7261032d8b8c74eca0248c39b3f3d21361b1814702c0e1caaa9 244b84956a6dc7eec293781d051354f351274c46" ;;
        0.1.17) echo "56e6e8f37d27dd2e24db5bbd7b604f9500cdcbda4a1436e0bfcd60f72c478d9f 7e278c0188489bfce6b71ced0cc900cbb31e6244" ;;
        *) echo "$0: no pins of lazy_html $1" >&2; return 1 ;;
    esac
}
FINE_VERSION=0.2.0
FINE_SHA256=6f69a9e8dadbfd017b27f611b000362870683ae65f28aec904f36ec4c5058db5

sha256() {
    if command -v sha256sum > /dev/null; then sha256sum "$1" | cut -d' ' -f1
    else shasum -a 256 "$1" | cut -d' ' -f1
    fi
}

# hex_package NAME VERSION SHA256: the files of the package in
# $work/NAME (the contents.tar.gz of the tarball of hex.pm).
hex_package() {
    tar=$work/$1-$2.tar
    [ -f "$tar" ] || curl -fsSL --retry 3 --retry-all-errors -o "$tar" "https://repo.hex.pm/tarballs/$1-$2.tar"
    got=$(sha256 "$tar")
    if [ "$got" != "$3" ]; then
        echo "$0: $tar: SHA-256 $got, not $3" >&2
        exit 1
    fi
    rm -rf "${work:?}/$1"
    mkdir -p "$work/$1"
    tar -xOf "$tar" contents.tar.gz | tar -xzf - -C "$work/$1"
}

# build VERSION: priv/edge/nifs/lazy_html-VERSION/liblazy_html.wasm.
build() {
    version=$1
    pins=$(lazy_html_pins "$version")
    work=$top/$version
    out=$root/priv/edge/nifs/lazy_html-$version
    mkdir -p "$work"
    hex_package lazy_html "$version" "${pins% *}"
    hex_package fine "$FINE_VERSION" "$FINE_SHA256"
    (cd "$work/fine" && for p in "$root"/patches/fine/*.patch; do patch -s -p1 < "$p"; done)
    (cd "$work/lazy_html" && for p in "$root/patches/lazy_html/$version"/*.patch; do patch -s -p1 < "$p"; done)

    # lexbor at its commit (git checks the content of the commit).
    if [ ! -d "$work/lexbor/.git" ]; then
        git init -q "$work/lexbor"
        git -C "$work/lexbor" fetch -q --depth 1 https://github.com/lexbor/lexbor "${pins#* }"
    fi
    git -C "$work/lexbor" checkout -q "${pins#* }"

    # lexbor: each .c file of source/lexbor, but ports/windows_nt (the flags
    # of its CMake build), 8 at a time.
    objs=$work/lexbor-obj
    rm -rf "$objs"
    mkdir -p "$objs"
    (cd "$work/lexbor/source" && find lexbor -name '*.c' ! -path '*/ports/windows_nt/*' | sort) |
        SRC=$work/lexbor/source OBJS=$objs xargs -P 8 -n 1 sh -c '
            "$ZIG" cc -target wasm32-wasi -O2 -std=c99 -DLEXBOR_STATIC -D_POSIX_C_SOURCE=199309L \
                -I"$SRC" -c "$SRC/$1" -o "$OBJS/$(echo "$1" | tr / _ | sed "s/\.c\$/.o/")"' sh
    rm -f "$work/liblexbor.a"
    "$ZIG" ar rcs "$work/liblexbor.a" "$objs"/*.o

    # The NIF, as the Makefile of lazy_html builds it, with no C++
    # exceptions (patches/fine, patches/lazy_html).
    mkdir -p "$out"
    "$ZIG" c++ -target wasm32-wasi -mexec-model=reactor -O3 -std=c++17 \
        -fno-exceptions -DFINE_NO_EXCEPTIONS -DLEXBOR_STATIC -fvisibility=hidden \
        -I"$include" -I"$work/fine/c_include" -I"$work/lexbor/source" \
        "$work/lazy_html/c_src/lazy_html.cpp" "$work/liblexbor.a" \
        -s -o "$out/liblazy_html.wasm"
    chmod 644 "$out/liblazy_html.wasm"
    ls -l "$out"
}

export ZIG
[ $# -gt 0 ] || set -- 0.1.16 0.1.17
for v; do
    build "$v"
done
