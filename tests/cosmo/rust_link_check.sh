#!/bin/sh
# The check of scripts/rust_link.sh with C++ code: its object keeps no
# COMDAT group, so the link of the static NIFs keeps the vtables of the
# other NIFs (issue 234). It writes OUT/rust_link_check.com, an x86_64
# program that writes "rust_link_check: ok".
#
#   tests/cosmo/rust_link_check.sh COSMOCC OUT
#
# rust_link_a.cc and rust_link_b.cc both use the vtable of Box<int>, and
# each object has it in a COMDAT group. rust_link.sh makes one object of
# rust_link_a.o, with the global name rust_link_a. The program links that
# object first, and then rust_link_b.o from an archive, as steps.sh links
# ex_pdfium.a before vix.a. With a group in the object of rust_link.sh,
# the link discards the group of rust_link_b.o. Box<int> in rust_link_b.o
# then has a vtable at the address 0, and the program crashes.
#
# rust_link_tls.c has thread-local variables, and the plain GCC of cosmocc
# compiles it as Rust does: its code calls __tls_get_addr(). The object of
# rust_link.sh must call __get_tls_rax() in its place, because the code
# that ld makes from __tls_get_addr() is right on Linux only.
#
# On aarch64, the check only makes the object: rust_link.sh refuses an
# object with a group. CI runs the program of x86_64 on x86_64 Linux.
set -eu
C=$(cd "$1" && pwd)
mkdir -p "$2"
out=$(cd "$2" && pwd)
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../.." && pwd)
for cpu in x86_64 aarch64; do
    cxx=$C/bin/$cpu-unknown-cosmo-c++
    o=$out/rust_link_$cpu
    rm -rf "$o"
    mkdir -p "$o"
    "$cxx" -O0 -c "$here/rust_link_a.cc" -o "$o/a.o"
    # Without a group in the input, the check tests nothing.
    if ! sh "$C/bin/$cpu-linux-cosmo-readelf" -SW "$o/a.o" | grep -q ' GROUP '; then
        echo "rust_link_check: rust_link_a.o has no COMDAT group" >&2
        exit 1
    fi
    sh "$root/scripts/rust_link.sh" "$C" "$cpu" rust_link_a "$o/a1.o" "$o/a.o"
done
o=$out/rust_link_x86_64
cxx=$C/bin/x86_64-unknown-cosmo-c++
"$cxx" -O0 -c "$here/rust_link_b.cc" -o "$o/b.o"
rm -f "$o/b.a"
sh "$C/bin/x86_64-linux-cosmo-ar" rcs "$o/b.a" "$o/b.o"
sh "$C/bin/x86_64-linux-cosmo-gcc" -ffreestanding -O2 -fPIC -c "$here/rust_link_tls.c" -o "$o/tls.o"
if ! sh "$C/bin/x86_64-linux-cosmo-nm" -u "$o/tls.o" | grep -q __tls_get_addr; then
    echo "rust_link_check: rust_link_tls.o does not call __tls_get_addr" >&2
    exit 1
fi
# 65,600 more sections, as in the object of PDFium: ELF then has the count
# of the sections at another place.
awk 'BEGIN { for (i = 0; i < 65600; i++) printf ".section .text.f%d,\"ax\"\nret\n", i
      print ".section .note.GNU-stack,\"\",@progbits" }' > "$o/many.s"
sh "$C/bin/x86_64-linux-cosmo-as" -o "$o/many.o" "$o/many.s"
sh "$root/scripts/rust_link.sh" "$C" x86_64 rust_link_tls "$o/tls1.o" "$o/tls.o" "$o/many.o"
if [ "$(sh "$C/bin/x86_64-linux-cosmo-nm" -u "$o/tls1.o" | grep -o '__.*tls.*')" != __get_tls_rax ]; then
    echo "rust_link_check: the object of rust_link.sh does not call __get_tls_rax" >&2
    exit 1
fi
"$cxx" -O0 -c "$here/rust_link_main.cc" -o "$o/main.o"
"$cxx" -o "$out/rust_link_check.com" "$o/main.o" "$o/a1.o" "$o/tls1.o" "$o/b.a"
