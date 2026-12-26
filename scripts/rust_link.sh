#!/bin/sh
# Usage: sh scripts/rust_link.sh COSMOCC CPU NAME OUT INPUT...
#
# One relocatable object OUT, from the objects and the archive of a Rust
# crate (a staticlib, built with LTO): the archive members that NAME needs,
# and one global name, NAME. Each other name becomes local, so two crates
# do not conflict, and the outline atomics of compiler_builtins (aarch64)
# do not conflict with those of libcosmo.a. OUT has no debug data, and no
# LLVM bitcode (.llvmbc).
#
# Caution: ld -r --gc-sections makes a wrong .eh_frame (the relocations of
# the removed FDEs stay), and a panic of Rust then cannot unwind. LTO
# removes the code that the crate does not use, in place of the GC.
#
# Caution: OUT must have no COMDAT group. C++ code (libpdfium.a of
# ex_pdfium) has a group for each template and inline function. A group
# has the name of its symbol, and objcopy makes that symbol local, but
# not the name of the group. The link of the program keeps the first
# group of each name. When OUT comes first (ex_pdfium.a before vix.a),
# the link discards the groups of the same name in the other NIFs. Their
# weak symbols then have no definition, and the address 0: an AVIF save
# with alpha crashed in libheif (issue 234). --force-group-allocation
# puts the members of each group into the usual sections of OUT, after
# ld -r keeps one copy of each group of the crate.
#
# The unwinder of Cosmopolitan reads .eh_frame from __eh_frame_start to
# __eh_frame_end, and stops at an entry of length 0. When the .eh_frame of
# OUT has a size of 4 modulo 8, the link of the program puts 4 bytes of
# zero after it, before the next .eh_frame. So OUT then gets one more CIE
# (c_src/rust/eh_frame_pad.ld). See C43 in docs/UPSTREAM.md.
#
# On x86_64, the thread-local code of Rust calls __tls_get_addr(), and ld
# makes "mov %fs:0,%rax" from it, which is right on Linux only.
# c_src/rust/tls_x86_64.c puts a call of __get_tls_rax() of Cosmopolitan
# in its place. On aarch64, fixupobj of cosmocc changes this code.
set -eu
C=$1 cpu=$2 name=$3 out=$4
shift 4
root=$(cd "$(dirname "$0")/.." && pwd)
ld=$C/bin/$cpu-linux-cosmo-ld
objcopy=$C/bin/$cpu-linux-cosmo-objcopy
readelf=$C/bin/$cpu-linux-cosmo-readelf
eh_frame_mod8() {
    sh "$objcopy" -O binary --only-section=.eh_frame "$out.r" "$out.eh"
    echo $(($(wc -c < "$out.eh") % 8))
}
sh "$ld" -r --force-group-allocation -u "$name" -o "$out.r" "$@"
if [ "$(eh_frame_mod8)" = 4 ]; then
    sh "$ld" -r --force-group-allocation -u "$name" -T "$root/c_src/rust/eh_frame_pad.ld" \
        -o "$out.r" "$@"
    if [ "$(eh_frame_mod8)" != 0 ]; then
        echo "rust_link.sh: the .eh_frame of $out has a bad size" >&2
        exit 1
    fi
fi
if [ "$cpu" = x86_64 ]; then
    "$C/bin/cosmocc" -O1 -o "$out.tls" "$root/c_src/rust/tls_x86_64.c"
    "$out.tls" "$out.r"
fi
sh "$objcopy" --keep-global-symbol="$name" --strip-debug \
    --redefine-sym __tls_get_addr=__get_tls_rax \
    --remove-section=.llvmbc --remove-section=.llvmcmd "$out.r" "$out"
rm -f "$out.r" "$out.eh" "$out.tls" "$out.tls.dbg" "$out.tls.aarch64.elf" "$out.tls.com.dbg"
if sh "$readelf" -SW "$out" | grep -q ' GROUP '; then
    echo "rust_link.sh: $out has a COMDAT group (see the caution above)" >&2
    exit 1
fi
