#!/bin/sh
# scripts/xcc.sh COSMOCC ERTS_INCLUDE WORK OUT: builds the C compiler of
# beam.com for the edge, wcc of xcc, for the C code of NIFs
# (src/beam_com/beam_com_cc.erl).
#
# OUT gets one program, wcc. It makes WebAssembly, and it runs on each
# system (cosmocc). The zip of the program has all that the compiler needs,
# so it takes no file of the computer:
#
#   include/    the headers of wasi-libc, and those of c_src/wcc/include in
#               front of them: wcc reads wcc_predef.h before each C file
#   erl/        erl_nif.h and the headers that it reads
#   lib/        libc.a: wasi-libc, which wcc compiles here, and the start
#               files crt1-reactor.o (a NIF) and crt1-command.o (a program)
#
# COSMOCC: the folder of cosmocc. ERTS_INCLUDE: "DIR DIR", the folders of
# erl_nif.h and of erl_int_sizes_config.h. WORK: the folder of the sources
# and the objects. The sources have a fixed version (scripts/xcc_pins.sh),
# and git and the SHA-256 check their content.
set -eu
cosmocc=$1 erts=$2 work=$3 out=$4
root=$(cd "$(dirname "$0")/.." && pwd)
# shellcheck source=scripts/xcc_pins.sh
. "$root/scripts/xcc_pins.sh"
src=$work/xcc-$XCC_COMMIT
libc=$work/$WASI_LIBC_VERSION
jobs=$(getconf _NPROCESSORS_ONLN 2>/dev/null || echo 4)
mkdir -p "$work" "$out"

if [ ! -d "$src" ]; then
    rm -rf "$src.tmp"
    git init -q "$src.tmp"
    git -C "$src.tmp" fetch -q --depth 1 https://github.com/tyfkda/xcc.git "$XCC_COMMIT"
    git -C "$src.tmp" checkout -q "$XCC_COMMIT"
    [ "$(git -C "$src.tmp" rev-parse HEAD)" = "$XCC_COMMIT" ]
    rm -rf "$src.tmp/.git"
    mv "$src.tmp" "$src"
fi
if [ ! -d "$libc" ]; then
    curl -fsSL --retry 5 --retry-all-errors --max-time 300 -o "$work/wasi-libc.tar.gz" \
        "https://github.com/WebAssembly/wasi-libc/archive/refs/tags/$WASI_LIBC_VERSION.tar.gz"
    gzip -dc "$work/wasi-libc.tar.gz" > "$work/wasi-libc.tar"
    got=$(sha256sum "$work/wasi-libc.tar" | cut -d' ' -f1)
    [ "$got" = "$WASI_LIBC_SHA256" ] || { echo "$0: bad SHA-256 of wasi-libc: $got" >&2; exit 1; }
    rm -rf "$libc.tmp"
    mkdir -p "$libc.tmp"
    tar -xf "$work/wasi-libc.tar" -C "$libc.tmp" --strip-components=1
    mv "$libc.tmp" "$libc"
    rm -f "$work/wasi-libc.tar.gz" "$work/wasi-libc.tar"
fi
top=$libc/libc-top-half/musl
bottom=$libc/libc-bottom-half

# The compiler with the patches, in a folder of its own.
tree=$work/tree
rm -rf "$tree"
cp -R "$src" "$tree"
for p in "$root"/patches/xcc/*.patch; do
    patch -s -p1 -d "$tree" < "$p"
done
cp "$root"/c_src/wcc/*.c "$tree/src/wcc/"
mkdir -p "$tree/obj"
(cd "$tree" && ls src/wcc/*.c src/cc/frontend/*.c src/cpp/preprocessor.c src/cpp/pp_parser.c \
    src/cpp/macro.c src/util/archive.c src/util/util.c src/util/table.c) > "$work/files"
export PATH="$cosmocc/bin:$PATH"
(cd "$tree" && xargs -P "$jobs" -n 1 sh -c 'cosmocc -Os -w -std=gnu11 -D_DEFAULT_SOURCE \
    -DXCC_TARGET_ARCH=XCC_ARCH_WASM -DTARGETWASM -DWCC_ROOT="\"/zip\"" -Isrc/util -Isrc/cc/frontend \
    -Isrc/cc/backend -Isrc/cc -Isrc/cpp -c -o "obj/$(basename "$0" .c).o" "$0"' < "$work/files" &&
    cosmocc -Os -o wcc.com obj/*.o)
cp "$tree/wcc.com" "$work/wcc.com"

# The headers.
zip=$work/zip
rm -rf "$zip"
mkdir -p "$zip/include/bits" "$zip/include/wasi" "$zip/erl" "$zip/lib"
cp -R "$top/include/." "$zip/include/"
cp "$top"/arch/generic/bits/*.h "$zip/include/bits/"
cp "$top"/arch/wasm32/bits/*.h "$zip/include/bits/"
cp -R "$bottom/headers/public/." "$zip/include/"
sed -f "$top/tools/mkalltypes.sed" "$top/arch/wasm32/bits/alltypes.h.in" \
    "$top/include/alltypes.h.in" > "$zip/include/bits/alltypes.h"
rm "$zip/include/alltypes.h.in"
# A long double of wcc is a double, as on arm.
mkdir -p "$work/ldbl/bits"
cp "$top/arch/arm/bits/float.h" "$work/ldbl/bits/"
cp "$work/ldbl/bits/float.h" "$zip/include/bits/"
cat > "$zip/include/wasi/version.h" <<'X'
#ifndef __WASI_VERSION_H
#define __WASI_VERSION_H
#define __wasip1__
#endif
X
# wasi-libc does not have the functions of these (its MUSL_OMIT_HEADERS).
while read -r h; do
    rm -f "$zip/include/$h"
done < "$root/c_src/wcc/no_headers.txt"
cp -R "$root/c_src/wcc/include/." "$zip/include/"
# With -mlong64, a long has 64 bits in the files of the user, and 32 bits in
# the C library: LONG_MAX is the one of the user, and __LONG_MAX the one of
# the headers. u_long and ulong are the names of a long of the user.
sed -i.bak -e 's/^#define __LONG_MAX .*/#define __LONG_MAX 0x7fffffffL/' "$zip/include/bits/alltypes.h"
sed -i.bak -e 's/^#define LONG_MAX .*/#define LONG_MAX __LONG_MAX__/' \
    -e 's/^#define SSIZE_MAX .*/#define SSIZE_MAX __LONG_MAX/' "$zip/include/limits.h"
sed -i.bak -e 's/^typedef unsigned long u_long, ulong;$/typedef __wcc_ulong_t u_long, ulong;/' \
    "$zip/include/sys/types.h"
rm "$zip/include/bits/alltypes.h.bak" "$zip/include/limits.h.bak" "$zip/include/sys/types.h.bak"
for h in bits/alltypes.h:0x7fffffffL limits.h:__LONG_MAX__ limits.h:'SSIZE_MAX __LONG_MAX$' \
    sys/types.h:__wcc_ulong_t; do
    grep -q "${h#*:}" "$zip/include/${h%%:*}" || { echo "$0: no ${h#*:} in ${h%%:*}" >&2; exit 1; }
done
for h in erl_nif.h erl_nif_api_funcs.h erl_drv_nif.h erl_int_sizes_config.h; do
    for i in $erts; do
        [ ! -f "$i/$h" ] || cp "$i/$h" "$zip/erl/"
    done
    [ -f "$zip/erl/$h" ] || { echo "$0: no $h in $erts" >&2; exit 1; }
done

# The C library, with the compiler itself.
rm -rf "$work/obj"
mkdir -p "$work/obj"
grep -v '^#' "$root/c_src/wcc/libc.txt" | while read -r dir first rest; do
    case $first in
        '*') (cd "$libc" && ls "$dir"/*.c) ;;
        '!') for f in "$libc/$dir"/*.c; do
                n=$(basename "$f" .c)
                case " $rest " in *" $n "*) ;; *) echo "$dir/$n.c" ;; esac
            done ;;
        *) for n in $first $rest; do echo "$dir/$n.c"; done ;;
    esac
done > "$work/files"
cat > "$work/one.sh" <<'X'
set -eu
libc=$1 work=$2 f=$3
top=$libc/libc-top-half/musl
o=$(echo "$f" | tr '/' '_')
def=
# The linker gives the addresses of the stack: no asm.
case $f in */__init_tls.c) def=-D__pic__ ;; esac
sh "$work/wcc.com" "-B$work/zip" -c -w -Wno-long-bits $def -DNDEBUG -DBULK_MEMORY_THRESHOLD=32 \
    "-I$(dirname "$libc/$f")" "-I$top/src/include" "-I$top/src/internal" "-I$work/ldbl" \
    "-I$top/arch/wasm32" "-I$top/arch/generic" "-I$libc/libc-top-half/headers/private" \
    "-I$libc/libc-bottom-half/cloudlibc/src/include" "-I$libc/libc-bottom-half/cloudlibc/src" \
    "-I$libc/libc-bottom-half/headers/private" "-I$libc/dlmalloc/include" \
    -o "$work/obj/${o%.c}.o" "$libc/$f"
X
xargs -P "$jobs" -n 1 sh "$work/one.sh" "$libc" "$work" < "$work/files"
sh "$work/wcc.com" -ar rcs "$zip/lib/libc.a" "$work"/obj/*.o
for c in crt1-reactor crt1-command; do
    sh "$work/wcc.com" "-B$zip" -c -w -Wno-long-bits -o "$zip/lib/$c.o" "$bottom/crt/$c.c"
done

# zip adds ".zip" to a name with no dot.
cp "$work/wcc.com" "$work/wcc-zip.com"
(cd "$zip" && find . -type f | LC_ALL=C sort | zip -q -9 -X ../wcc-zip.com -@)
cp "$work/wcc-zip.com" "$out/wcc"
chmod 755 "$out/wcc"
