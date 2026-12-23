#!/bin/sh
# scripts/tcc_source.sh DIR: gets the source of TinyCC of scripts/tcc.sh
# (scripts/tcc_pins.sh) into the new folder DIR, with no folder .git. git
# checks the content of the commit. The second server is a copy of the
# first one.
set -eu
dir=$1
root=$(cd "$(dirname "$0")/.." && pwd)
# shellcheck source=scripts/tcc_pins.sh
. "$root/scripts/tcc_pins.sh"
[ ! -d "$dir" ] || exit 0
rm -rf "$dir.tmp"
git init -q "$dir.tmp"
for url in https://repo.or.cz/tinycc.git https://github.com/TinyCC/tinycc.git; do
    if git -C "$dir.tmp" fetch -q --depth 1 "$url" "$TINYCC_COMMIT"; then
        git -C "$dir.tmp" checkout -q "$TINYCC_COMMIT"
        [ "$(git -C "$dir.tmp" rev-parse HEAD)" = "$TINYCC_COMMIT" ]
        rm -rf "$dir.tmp/.git"
        mv "$dir.tmp" "$dir"
        exit 0
    fi
done
echo "$0: no server has the commit $TINYCC_COMMIT of TinyCC" >&2
exit 1
