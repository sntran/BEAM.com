#!/bin/sh
# scripts/cxx_files.sh COSMOCC WORK OUT: puts the two files of the C++
# compiler (scripts/cxx.sh) into OUT, the ones with the SHA-256 of
# scripts/cxx_pins.sh: the files of the prerelease cxx, or new ones when the
# prerelease does not have them (a branch that changes the compiler).
set -eu
root=$(cd "$(dirname "$0")/.." && pwd)
# shellcheck source=scripts/cxx_pins.sh
. "$root/scripts/cxx_pins.sh"
out=$3
mkdir -p "$out"
sums="$CXX_SHA256_X86_64  cxx-$CXX_VERSION-x86_64.tar.zst
$CXX_SHA256_AARCH64  cxx-$CXX_VERSION-aarch64.tar.zst"
check() {
    (cd "$out" && echo "$sums" | sha256sum -c -)
}
for arch in x86_64 aarch64; do
    f=cxx-$CXX_VERSION-$arch.tar.zst
    [ -f "$out/$f" ] || curl -fsSL --retry 3 --max-time 300 -o "$out/$f" "$CXX_URL/$f" || rm -f "${out:?}/$f"
done
check 2> /dev/null && exit 0
echo "The prerelease cxx does not have the files of CXX_VERSION=$CXX_VERSION: making them"
sh "$root/scripts/cxx.sh" "$1" "$2" "$out"
check || {
    echo "$0: put the values above into scripts/cxx_pins.sh" >&2
    exit 1
}
