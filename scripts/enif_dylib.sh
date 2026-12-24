#!/bin/sh
# scripts/enif_dylib.sh INCLUDE OUT: builds the helper dylib of macOS for
# the NIF dylibs that dyld loads (c_src/cosmo/beam_com_enif_dylib.c), for
# arm64. INCLUDE is the folder of erl_nif_api_funcs.h of the OTP tree
# (erts/emulator/beam). clang compiles it for arm64-apple-macos11, and
# ld64.lld links it and signs it (ad hoc, the default for arm64). The
# exit status is 2 when clang or ld64.lld is not there.
set -eu
include=$1
out=$2
root=$(cd "$(dirname "$0")/.." && pwd)
# ld64.lld, else an ld64.lld-N of the Ubuntu packages (lld-N).
ld64=$(command -v ld64.lld || true)
if [ -z "$ld64" ]; then
    for f in /usr/bin/ld64.lld-*; do
        [ -x "$f" ] && ld64=$f
    done
fi
if ! command -v clang > /dev/null || [ -z "$ld64" ]; then
    echo "enif_dylib.sh: no clang or ld64.lld" >&2
    exit 2
fi
tmp=$out.tmp
rm -rf "$tmp"
mkdir -p "$tmp"
clang -target arm64-apple-macos11 -O2 -fno-common -I"$include" \
    -c "$root/c_src/cosmo/beam_com_enif_dylib.c" -o "$tmp/enif.o"
"$ld64" -arch arm64 -dylib -platform_version macos 11.0 11.0 \
    -install_name @rpath/libbeam_com_enif.dylib -o "$tmp/libbeam_com_enif.dylib" "$tmp/enif.o"
mv "$tmp/libbeam_com_enif.dylib" "$out"
rm -rf "$tmp"
