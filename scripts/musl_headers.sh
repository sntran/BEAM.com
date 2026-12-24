#!/bin/sh
# scripts/musl_headers.sh WORK ARCH DIR: puts the headers of musl
# (scripts/tcc_pins.sh) for the CPU ARCH into DIR, for the compilers of
# beam.com (scripts/tcc.sh, scripts/cxx.sh). DIR/arch has bits/, the part
# of the CPU, and DIR/generic has the other headers. WORK keeps the source.
set -eu
work=$1 arch=$2 dir=$3
root=$(cd "$(dirname "$0")/.." && pwd)
# shellcheck source=scripts/tcc_pins.sh
. "$root/scripts/tcc_pins.sh"
musl=$work/musl-$MUSL_VERSION
if [ ! -d "$musl" ]; then
    mkdir -p "$work"
    # Ubuntu keeps the same file for its package.
    for url in "https://launchpad.net/ubuntu/+archive/primary/+sourcefiles/musl/$MUSL_VERSION-1/musl_$MUSL_VERSION.orig.tar.gz" \
        "https://musl.libc.org/releases/musl-$MUSL_VERSION.tar.gz"; do
        curl -fsSL --retry 2 --retry-all-errors --max-time 60 -o "$work/musl.tar.gz" "$url" || continue
        got=$(sha256sum "$work/musl.tar.gz" | cut -d' ' -f1)
        [ "$got" != "$MUSL_SHA256" ] || break
        echo "Bad SHA-256 of $url: $got" >&2
        rm -f "$work/musl.tar.gz"
    done
    [ -f "$work/musl.tar.gz" ] || { echo "$0: no server has musl $MUSL_VERSION" >&2; exit 1; }
    rm -rf "${musl:?}.tmp"
    mkdir -p "$musl.tmp"
    tar -xzf "$work/musl.tar.gz" -C "$musl.tmp" --strip-components=1
    mv "$musl.tmp" "$musl"
    rm -f "$work/musl.tar.gz"
fi
# A copy for each CPU: make keeps bits/alltypes.h of the first CPU.
src=$work/musl-$arch
rm -rf "${src:?}"
cp -R "$musl" "$src"
rm -rf "${src:?}/obj"
make -s -C "$src" install-headers "ARCH=$arch" prefix= "DESTDIR=$src/out"
mkdir -p "$dir/arch"
mv "$src/out/include" "$dir/generic"
mv "$dir/generic/bits" "$dir/arch/"
rm -rf "${src:?}"
