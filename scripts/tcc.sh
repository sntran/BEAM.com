#!/bin/sh
# scripts/tcc.sh COSMOCC ERTS_INCLUDE WORK OUT: builds the C compiler of
# beam.com, TinyCC, for the C code of NIFs (src/beam_com/beam_com_cc.erl).
#
# OUT gets two programs, tcc-x86_64 and tcc-aarch64: each one makes code for
# its CPU, and runs on each system (cosmocc). The zip of each program has
# all that the compiler needs, so it takes no file of the computer:
#
#   tcc/        the headers of TinyCC (stddef.h, stdarg.h, ...)
#   compat/     small headers that some packages use (c_src/tcc/compat, and
#               c_src/tcc/arm64 for that CPU)
#   arch/, generic/  the headers of musl for the CPU
#   erl/        erl_nif.h and the headers that it reads
#   libtcc1.a   the runtime functions of TinyCC, and c_src/tcc/small.c
#   crti.o, crtn.o, lib{c,m,pthread,dl,rt}.a   with no code: the names of the
#               C library come from beam.com when a NIF loads
#
# COSMOCC: the folder of cosmocc. ERTS_INCLUDE: "DIR DIR", the folders of
# erl_nif.h and of erl_int_sizes_config.h. WORK: the folder of the sources
# and the objects. The sources have a fixed version, and git and the
# SHA-256 check their content. scripts/tcc_source.sh gives the source of
# TinyCC for a release (the LGPL 2.1, see NOTICE).
set -eu
cosmocc=$1 erts=$2 work=$3 out=$4
root=$(cd "$(dirname "$0")/.." && pwd)
# shellcheck source=scripts/tcc_pins.sh
. "$root/scripts/tcc_pins.sh"
src=$work/tinycc-$TINYCC_COMMIT
musl=$work/musl-$MUSL_VERSION
mkdir -p "$work" "$out"
sh "$root/scripts/tcc_source.sh" "$src"

if [ ! -d "$musl" ]; then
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
    rm -rf "$musl.tmp"
    mkdir -p "$musl.tmp"
    tar -xzf "$work/musl.tar.gz" -C "$musl.tmp" --strip-components=1
    mv "$musl.tmp" "$musl"
    rm -f "$work/musl.tar.gz"
fi

# The compiler with the patches, in a folder of its own.
tree=$work/tree
rm -rf "$tree"
cp -R "$src" "$tree"
for p in "$root"/patches/tinycc/*.patch; do
    patch -s -p1 -d "$tree" < "$p"
done
cat > "$tree/config.h" <<X
#define TCC_VERSION "$TINYCC_VERSION"
#define CONFIG_TCC_PREDEFS 1
#define CONFIG_TCC_STATIC 1
#define CONFIG_TCC_SEMLOCK 0
#define CONFIG_TCC_BACKTRACE 0
#define CONFIG_TCC_BCHECK 0
#define CONFIG_TCCDIR "/zip"
#define CONFIG_TCC_SYSINCLUDEPATHS "{B}/compat:{B}/tcc:{B}/arch:{B}/generic:{B}/erl"
#define CONFIG_TCC_LIBPATHS "{B}"
#define CONFIG_TCC_CRTPREFIX "{B}"
X
# include/tccdefs.h as C strings, with a program for this computer.
(cd "$tree" && PATH="$cosmocc/bin:$PATH" cosmocc -DC2STR -o c2str.com conftest.c && sh ./c2str.com include/tccdefs.h tccdefs_.h)

build() {
    arch=$1
    case $arch in
        x86_64) def=TCC_TARGET_X86_64 lib="libtcc1.c va_list.c" ;;
        aarch64) def=TCC_TARGET_ARM64 lib="lib-arm64.c armflush.c" ;;
    esac
    d=$work/$arch
    rm -rf "$d"
    mkdir -p "$d/zip/tcc" "$d/zip/erl" "$d/obj"
    PATH="$cosmocc/bin:$PATH" cosmocc -Os -mtiny -w -I"$tree" "-D$def" -DONE_SOURCE=1 \
        -o "$d/tcc.com" "$tree/tcc.c"
    # A copy for each CPU: make keeps bits/alltypes.h of the first CPU.
    cp -R "$musl" "$d/src"
    rm -rf "$d/src/obj"
    make -s -C "$d/src" install-headers "ARCH=$arch" prefix= "DESTDIR=$d/musl"
    mv "$d/musl/include" "$d/zip/generic"
    # musl has one folder for a CPU: bits/ is the part of the CPU.
    mkdir -p "$d/zip/arch"
    mv "$d/zip/generic/bits" "$d/zip/arch/"
    cp "$tree"/include/*.h "$d/zip/tcc/"
    rm "$d/zip/tcc/tccdefs.h"
    cp -R "$root/c_src/tcc/compat" "$d/zip/"
    [ "$arch" != aarch64 ] || cp "$root"/c_src/tcc/arm64/*.h "$d/zip/compat/"
    for h in erl_nif.h erl_nif_api_funcs.h erl_drv_nif.h erl_int_sizes_config.h; do
        for i in $erts; do
            [ ! -f "$i/$h" ] || cp "$i/$h" "$d/zip/erl/"
        done
        [ -f "$d/zip/erl/$h" ] || { echo "$0: no $h in $erts" >&2; exit 1; }
    done
    # The runtime library, with the compiler itself.
    # shellcheck disable=SC2086 # a list of file names
    for f in $lib stdatomic.c atomic.S builtin.c alloca.S dsohandle.c; do
        sh "$d/tcc.com" "-B$d/zip" -I"$tree/include" -c -o "$d/obj/${f%.*}.o" "$tree/lib/$f"
    done
    sh "$d/tcc.com" "-B$d/zip" -c -o "$d/obj/small.o" "$root/c_src/tcc/small.c"
    sh "$d/tcc.com" "-B$d/zip" -ar rcs "$d/zip/libtcc1.a" "$d"/obj/*.o
    sh "$d/tcc.com" "-B$d/zip" -c -o "$d/zip/crti.o" "$root/c_src/tcc/crti.c"
    : > "$d/empty.c"
    sh "$d/tcc.com" "-B$d/zip" -c -o "$d/zip/crtn.o" "$d/empty.c"
    cp "$d/zip/crtn.o" "$d/zip/crt1.o"
    for l in c m pthread dl rt; do
        sh "$d/tcc.com" "-B$d/zip" -ar rcs "$d/zip/lib$l.a" "$d/zip/crtn.o"
    done
    cp "$d/tcc.com" "$d/tcc-$arch.com"
    (cd "$d/zip" && find . -type f | LC_ALL=C sort | zip -q -9 -X "../tcc-$arch.com" -@)
    cp "$d/tcc-$arch.com" "$out/tcc-$arch"
    chmod 755 "$out/tcc-$arch"
}
(build x86_64) &
one=$!
(build aarch64)
wait "$one"
