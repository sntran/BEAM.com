#!/bin/sh
# The NIFs of the store as native NIF objects (docs/NIFS.md), for the test
# jobs and the job edge-parts of build.yml:
#
#   sh scripts/store_nifs.sh OUT
#
# OUT is the archive to write (for example build/store_nifs.tar.gz). Run
# the script after a build: the keys of the parts and nif_needs.c read the
# OTP tree of build/otp, and the objects need build/cosmocc. The workflow
# custom-build-parts.yml runs it after its build.
#
# - The parts of vix, rusty_csv and ex_pdfium for the OTP of the build
#   (their keys from scripts/steps.sh part_keys). Each part comes from
#   PARTS_DIR when that directory has its file NAME-KEY.tar.xz (the new
#   parts of the build, PARTS_PUT), else from the store (PARTS_URL). A part
#   that is in neither place is an error: the build makes each part that
#   the store does not have.
# - Their objects from scripts/nif_object.sh, in the tree nifs/APP-VSN of a
#   program (lib/beam_com/priv/nifs), with the license texts of a part
#   (licenses-NAME, PDFium) in licenses/NAME, as the static build has them.
# - The NIF files of scripts/file_nifs.sh (the objects of a release of
#   another project, such as tailwind.com), with their file SOURCE.
# - parts.txt gives the files of each package, one line "PKG PREFIX/=DIR"
#   for each directory, in the sequence of the packages, for
#   scripts/assemble.erl.
# - nif_needs.com (tests/cosmo/nif_needs.c) checks that the program has
#   each name that the x86_64 objects need. The script stops when a name
#   is missing. The test jobs check the aarch64 objects, and run all of
#   them (tests/run.sh and tests/run.ps1).
set -eu
[ $# -eq 1 ] || { echo "usage: store_nifs.sh OUT" >&2; exit 2; }
root=$(cd "$(dirname "$0")/.." && pwd)
case $1 in /*) dest=$1 ;; *) dest=$PWD/$1 ;; esac
cd "$root"
cosmocc=${COSMOCC:-build/cosmocc}
parts_dir=${PARTS_DIR:-}
out=build/store_nifs
rm -rf "$out" "$dest"
mkdir -p "$out/tree/nifs"
export EXTRA_NIFS="vix rusty_csv ex_pdfium" VIX_PARTS="avif gif icc svg"
sh scripts/steps.sh part_keys > "$out/keys"
sh scripts/steps.sh nif_recipes > "$out/recipes"
for p in $EXTRA_NIFS; do
    # shellcheck disable=SC2046 # the words of the recipe
    set -- $(awk -v p="$p" '$1 == p' "$out/recipes")
    vsn=$2 lib=$3 file=${4:-}
    key=$(awk -v n="nif-$p" '$1 == n { print $2 }' "$out/keys")
    [ -n "$key" ] || { echo "store_nifs.sh: no key of the part nif-$p" >&2; exit 1; }
    name=nif-$p-$key.tar.xz
    mkdir -p "$out/$p"
    if [ -n "$parts_dir" ] && [ -f "$parts_dir/$name" ]; then
        echo "store_nifs.sh: $name from $parts_dir"
        cp "$parts_dir/$name" "$out/$p.tar.xz"
    elif [ -n "${PARTS_URL:-}" ] && curl -fsSL --retry 3 -o "$out/$p.tar.xz" "$PARTS_URL/$name"; then
        echo "store_nifs.sh: $name from the store"
    else
        echo "store_nifs.sh: no part $name in PARTS_DIR or in the store" >&2
        exit 1
    fi
    tar -xJf "$out/$p.tar.xz" -C "$out/$p"
    sh scripts/nif_object.sh "$cosmocc" "$lib" "$out/$p" "$out/tree/nifs/$p-$vsn" "$file"
    echo "$p lib/beam_com/priv/nifs/$p-$vsn/=nifs/$p-$vsn" >> "$out/parts"
    for l in "$out/$p"/licenses-*; do
        [ -d "$l" ] || continue
        lic=${l##*/licenses-}
        mkdir -p "$out/tree/licenses/$lic"
        cp "$l"/* "$out/tree/licenses/$lic/"
        echo "$p licenses/$lic/=licenses/$lic" >> "$out/parts"
    done
done
for p in $(sh scripts/file_nifs.sh names); do
    line=$(sh scripts/file_nifs.sh fetch "$p" "$out/tree") ||
        { echo "store_nifs.sh: no NIF files of $p (scripts/file_nifs.sh)" >&2; exit 1; }
    echo "$line" >> "$out/parts"
done
# cosmocc also writes nif_needs.aarch64.elf: the .com file has both CPUs,
# so only it goes into the tree.
"$cosmocc/bin/cosmocc" -O2 -Wno-unused-function -I build/otp/erts/emulator/beam \
    -o "$out/nif_needs.com" tests/cosmo/nif_needs.c
cp "$out/nif_needs.com" "$out/tree/nif_needs.com"
LC_ALL=C sort -s -k1,1 "$out/parts" > "$out/tree/parts.txt"
cat "$out/tree/parts.txt"
# Debug: the objects of tailwind.com v0.6.2 are for cosmocc 4.
find "$out/tree/nifs" -name '*.x86_64.o' ! -name 'libtailwind*' -exec "$out/tree/nif_needs.com" {} +
tar -czf "$dest" -C "$out/tree" .
find "$out/tree" -type f -exec ls -l {} +
