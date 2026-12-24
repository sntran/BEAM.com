#!/bin/sh
# Puts FILE..., the files of the C++ compiler (scripts/cxx_files.sh), into
# the prerelease cxx of GITHUB_REPOSITORY, with gh and GH_TOKEN:
#
#   sh scripts/publish_cxx.sh cxx-19.1.0-1-x86_64.tar.zst ...
#
# beam.com downloads them from there for C++ code. Each beam.com knows the
# SHA-256 of its file, and old ones must work too, so the script never
# deletes or replaces a file. It stops when the release has another file
# with the same name: then CXX_VERSION of scripts/cxx_pins.sh must change.
set -eu
[ $# -gt 0 ] || { echo "usage: publish_cxx.sh FILE..." >&2; exit 2; }
repo=$GITHUB_REPOSITORY
gh release view cxx --repo "$repo" > /dev/null 2>&1 ||
    gh release create cxx --repo "$repo" --prerelease --title "C++ compiler" \
        --notes "The C++ compiler that beam.com downloads for C++ code of NIFs (docs/NIFS.md, \"C++ code\"): clang and libc++, made by scripts/cxx.sh. This is not a release of BEAM.com."
tmp=$(mktemp -d "${TMPDIR:-/tmp}/publish_cxx.XXXXXX")
trap 'rm -rf "${tmp:?}"' EXIT
for f in "$@"; do
    name=$(basename "$f")
    if [ -z "$(gh release view cxx --repo "$repo" --json assets --jq ".assets[] | select(.name == \"$name\") | .name")" ]; then
        gh release upload cxx "$f" --repo "$repo"
    fi
    curl -fsSL --retry 5 --retry-all-errors -o "$tmp/$name" \
        "https://github.com/$repo/releases/download/cxx/$name"
    cmp "$f" "$tmp/$name" || {
        echo "publish_cxx: the release has another $name: change CXX_VERSION" >&2
        exit 1
    }
done
