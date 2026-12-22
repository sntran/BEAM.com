#!/bin/sh
# tests/cosmo/so_probe.sh BIN OUT: builds the probe library of the loader
# of the libraries of Linux (tests/cosmo/so_probe.c) and the two libraries
# that it needs (tests/cosmo/so_probe_dep.c), for aarch64 and x86_64, with
# the compilers of cosmocc in the folder BIN, into the folder OUT:
#
#   so_probe.so -> libso_probe_dep.so -> libso_probe_dep2.so
#   so_probe_x86_64.so -> libso_probe_dep_x86_64.so -> libso_probe_dep2_x86_64.so
#
# It also builds so_probe_ie.so and so_probe_ie_x86_64.so, with the
# thread-local data of the initial exec model (tests/cosmo/so_probe_ie.c).
#
# Each library finds the next one in its folder ($ORIGIN). scripts/steps.sh
# and build.yml run it; tests/run.sh and tests/run.ps1 load the files.
set -eu
bin=$1
out=$2
src=$(dirname "$0")
for cpu in aarch64 x86_64; do
    case $cpu in aarch64) sfx= ;; *) sfx=_x86_64 ;; esac
    cc="$bin/$cpu-linux-cosmo-gcc -O2 -fPIC -shared -nostdlib -nostdinc -Wall -Wno-unused-function -Wno-builtin-declaration-mismatch"
    $cc -DSO_PROBE_DEP2 -Wl,-soname,libso_probe_dep2$sfx.so \
        -o "$out/libso_probe_dep2$sfx.so" "$src/so_probe_dep.c"
    $cc -Wl,-soname,libso_probe_dep$sfx.so -o "$out/libso_probe_dep$sfx.so" \
        "$src/so_probe_dep.c" -L"$out" -lso_probe_dep2$sfx '-Wl,-rpath,$ORIGIN'
    $cc -o "$out/so_probe$sfx.so" "$src/so_probe.c" -L"$out" -lso_probe_dep$sfx '-Wl,-rpath,$ORIGIN'
    $cc -o "$out/so_probe_ie$sfx.so" "$src/so_probe_ie.c"
done
