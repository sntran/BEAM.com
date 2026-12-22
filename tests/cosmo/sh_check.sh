#!/bin/sh
# tests/cosmo/sh_check.sh CC WORK: compares the small shell of beam.com for
# Windows (c_src/cosmo/beam_com_sh.c) with the sh of this computer. Each line
# of sh_cases.txt is one text for "sh -c" (a "\" at the end of a line joins
# the next line). The output and the exit status must be the same. The
# tools (mkdir, cp, find, ...) are the ones of the small shell too.
#
# CC: the compiler with its flags. WORK: a new folder for the programs and
# the files of the cases. Caution: not cosmocc, but x86_64-unknown-cosmo-cc,
# which makes an ELF file. The first start of an APE file with no loader
# runs mkdir of PATH, which is the same kind of file here, with no end.
set -u
cc=$1 work=$2
root=$(cd "$(dirname "$0")/../.." && pwd)
mkdir -p "$work/bin" "$work/a" "$work/b"
work=$(cd "$work" && pwd)
# shellcheck disable=SC2086 # a compiler with flags
$cc -D_GNU_SOURCE -DBEAM_COM_SH_TEST -o "$work/bin/sh" "$root/c_src/cosmo/beam_com_sh.c" || exit 1
for t in cat chmod cp dirname basename echo false find ln ls mkdir mv pwd rm rmdir test '[' touch true; do
    ln -f "$work/bin/sh" "$work/bin/$t"
done
ok=0 bad=0 text=
while IFS= read -r line; do
    case $line in
        *\\) text="$text$line
"; continue ;;
    esac
    text=$text$line
    (cd "$work/a" && env -i HOME=/ PATH=/usr/bin:/bin sh -c "$text" > ../a.out 2> /dev/null
     echo "status $?" >> ../a.out)
    (cd "$work/b" && env -i HOME=/ PATH="$work/bin:/usr/bin:/bin" "$work/bin/sh" -c "$text" > ../b.out 2> ../b.err
     echo "status $?" >> ../b.out)
    if cmp -s "$work/a.out" "$work/b.out"; then
        ok=$((ok + 1))
    else
        bad=$((bad + 1))
        printf 'sh_check: different: %s\n' "$text"
        diff "$work/a.out" "$work/b.out"
        cat "$work/b.err"
    fi
    text=
done < "$root/tests/cosmo/sh_cases.txt"
echo "sh_check: $ok the same, $bad different"
[ "$bad" = 0 ] && [ "$ok" -gt 70 ]
