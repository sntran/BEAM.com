#!/bin/sh
# scripts/libstdcxx_source.sh DIR: gets the source of the libstdc++.so.6
# of GCC that the step bundle of scripts/steps.sh puts in nif/ of beam.com
# (LIBSTDCXX). The source is the Ubuntu source packages gcc-16
# 16.2.0-8ubuntu1 and gcc-16-cross 16ubuntu2 (gcc-16-cross builds the
# libraries of the cross compilers from the source of gcc-16). The script
# puts the files of the packages in DIR, and writes the name of each file.
#
# The release job of .github/workflows/build.yml puts these files on each
# GitHub release of BEAM.com. Thus the source of the libstdc++ in beam.com
# stays available as long as the release (the GPL 3.0; see NOTICE). The
# SHA-256 of each file is in the list below: the .dsc files of Ubuntu
# hold the same sums for the other files.
#
# Caution: a new LIBSTDCXX_VERSION in scripts/steps.sh needs a new list.
set -eu
dir=$1
root=$(cd "$(dirname "$0")/.." && pwd)
# The version of the binary packages that this list is for.
want=16.2.0-8ubuntu1cross1
have=$(sed -n 's/^LIBSTDCXX_VERSION=\${LIBSTDCXX_VERSION:-\(.*\)}$/\1/p' "$root/scripts/steps.sh")
if [ "$have" != "$want" ]; then
    echo "scripts/steps.sh has LIBSTDCXX_VERSION $have, and this list is for $want" >&2
    exit 1
fi
base=https://launchpad.net/ubuntu/+archive/primary/+sourcefiles
mkdir -p "$dir"
while read -r sum path; do
    file=${path##*/}
    # A file of an earlier run stays when its SHA-256 is correct.
    if [ ! -f "$dir/$file" ] || [ "$(sha256sum "$dir/$file" | cut -d' ' -f1)" != "$sum" ]; then
        curl -fsSL --retry 5 --retry-all-errors -o "$dir/$file.new" "$base/$path"
        got=$(sha256sum "$dir/$file.new" | cut -d' ' -f1)
        if [ "$got" != "$sum" ]; then
            echo "Bad SHA-256 of $file: $got (expected $sum)" >&2
            rm -f "${dir:?}/$file.new"
            exit 1
        fi
        mv "$dir/$file.new" "$dir/$file"
    fi
    echo "$file"
done <<EOF
64f3327717747e204d9510073b0a51cc38fba829d1ac173cf1292f14a6e54279 gcc-16/16.2.0-8ubuntu1/gcc-16_16.2.0-8ubuntu1.dsc
9296231e5ff5d044f417023a8c2027d766d74a42bc12bcffb4b1d890016e2011 gcc-16/16.2.0-8ubuntu1/gcc-16_16.2.0.orig.tar.gz
d075f5cafa870651939530449468f399ce799719b677014c84db87f45550b8ca gcc-16/16.2.0-8ubuntu1/gcc-16_16.2.0-8ubuntu1.debian.tar.xz
446266456322f7fb0ffa9c0d85292db60b114cee1d2332d3fe84b93dbb9bb256 gcc-16-cross/16ubuntu2/gcc-16-cross_16ubuntu2.dsc
d9f9c809a1d919e3006a0d9bc547abc8e6f3c6cc752191d355d1a08c806e500e gcc-16-cross/16ubuntu2/gcc-16-cross_16ubuntu2.tar.xz
EOF
