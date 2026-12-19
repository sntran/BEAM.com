#!/bin/sh
# tests/cosmo/cxx_probe.sh OUT: builds the NIF library of Linux in C++
# (tests/cosmo/cxx_probe.cc) with g++, for each CPU that has a compiler
# here: g++ for the CPU of this computer, and aarch64-linux-gnu-g++ or
# x86_64-linux-gnu-g++ for the other one. Each build goes into a folder of
# OUT, with the libstdc++.so.6 of its compiler:
#
#   OUT/cxx_probe-x86_64/cxx_probe.so, OUT/cxx_probe-x86_64/libstdc++.so.6
#   OUT/cxx_probe-aarch64/cxx_probe.so, OUT/cxx_probe-aarch64/libstdc++.so.6
#
# It writes the folder of each build. scripts/steps.sh and build.yml run
# it; tests/run.sh and tests/run.ps1 load the build of the CPU. The
# variable LIBSTDCXX_x86_64 or LIBSTDCXX_aarch64 names another
# libstdc++.so.6 for that CPU: build.yml gives the one of the Ubuntu
# package libstdc++6-amd64-cross, with no AVX2 (its runner has the build
# for x86-64-v3).
set -eu
out=$1
src=$(dirname "$0")/cxx_probe.cc
host=$(uname -m)
case $host in arm64) host=aarch64 ;; amd64) host=x86_64 ;; esac
for cpu in x86_64 aarch64; do
    if [ "$cpu" = "$host" ] && command -v g++ >/dev/null 2>&1; then
        cxx=g++
    elif command -v "$cpu-linux-gnu-g++" >/dev/null 2>&1; then
        cxx=$cpu-linux-gnu-g++
    else
        echo "cxx_probe.sh: no g++ for $cpu: skip"
        continue
    fi
    case $cpu in x86_64) march=-march=x86-64 ;; *) march=-march=armv8-a ;; esac
    dir=$out/cxx_probe-$cpu
    mkdir -p "$dir"
    "$cxx" -std=c++23 -O2 $march -fPIC -shared -Wl,-rpath,'$ORIGIN' -o "$dir/cxx_probe.so" "$src"
    eval "lib=\${LIBSTDCXX_$cpu:-}"
    [ -n "$lib" ] || lib=$("$cxx" -print-file-name=libstdc++.so.6)
    cp -L "$lib" "$dir/libstdc++.so.6"
    echo "cxx_probe.sh: $dir"
done
