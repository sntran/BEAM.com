#!/bin/sh
# Builds the NIF of this project for Linux on x86_64 and for the edge
# (WebAssembly), as a package of rustler_precompiled publishes them.
#
#   sh tests/programs/lol_html_check/build.sh DIR
#
# DIR/files gets the archives, for a web server on 127.0.0.1:18098, and
# DIR/project a copy of this project with its checksum file. It needs cargo,
# rustup, curl and patch.
set -eu
[ $# = 1 ] || { echo "usage: build.sh DIR" >&2; exit 2; }
here=$(cd "$(dirname "$0")" && pwd)
patches=$here/../../../patches/rustler/0.39.0
mkdir -p "$1"
out=$(cd "$1" && pwd)
mkdir "$out/files" "$out/project"
cp -R "$here/mix.exs" "$here/mix.lock" "$here/lib" "$here/native" "$out/project/"
cd "$out/project/native"

# The crate of crates.io, with its checksum from the index.
crate() {
    curl -fsSL --retry 3 -o "$1.crate" "https://static.crates.io/crates/$1/$1-0.39.0.crate"
    echo "$2  $1.crate" | sha256sum -c - > /dev/null
    tar xzf "$1.crate"
    mv "$1-0.39.0" "$1"
    rm "$1.crate"
}
crate rustler 5256cd1465ad8c5450ee3392263375108cb70382be09dac76ae7da521446bdde
cp rustler/Cargo.toml.orig rustler/Cargo.toml
crate rustler_codegen 976aaa45a28908eb2433b1afc70bf8c39eabd0ee45e8de24b2ae53dfb8876b84
patch -s -p1 < "$patches/0001-wasm32.patch"

rustup target add wasm32-wasip1 x86_64-unknown-linux-gnu
cargo build --release --locked --target x86_64-unknown-linux-gnu
cargo build --release --locked --target wasm32-wasip1

pack() {
    name=liblol_html_check-v0.1.0-nif-2.15-$1.so
    cp "target/$1/release/$2" "$out/files/$name"
    (cd "$out/files" && tar czf "$name.tar.gz" "$name" && rm "$name")
}
pack x86_64-unknown-linux-gnu liblol_html_check.so
pack wasm32-wasip1 lol_html_check.wasm
cd "$out/project"
rm -r native
{
    echo '%{'
    (cd "$out/files" && sha256sum -- *.tar.gz) | sed 's/^\([0-9a-f]*\)  \(.*\)$/  "\2" => "sha256:\1",/'
    echo '}'
} > checksum-Elixir.LolHtmlCheck.Native.exs
