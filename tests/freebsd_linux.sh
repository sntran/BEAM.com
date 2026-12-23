#!/bin/sh
# FreeBSD on arm64 with the arm64 half of beam.com, a program of Linux:
# Cosmopolitan has no FreeBSD on arm64, and the Linux layer of FreeBSD
# (linux64, since FreeBSD 12.0) can run a static program of Linux. The job
# test-freebsd-arm64 of build.yml runs this script as root in a VM of
# FreeBSD for aarch64. It turns on the Linux layer and runs some checks of
# beam.com. Each check gives PASS or FAIL, and the exit status is 1 when
# a check failed.
#
#   sh tests/freebsd_linux.sh DIR      (DIR: the folder of beam.com)
set -u
dir=$1
fail=0
uname -a
# The Linux layer, and the brand Linux (3) for an ELF file with no brand:
# the APE loader of beam.com (~/.ape-1.10) is a static program of Linux.
kldload linux64 2>/dev/null || true
kldstat | grep linux || echo "no module linux64"
sysctl kern.elf64.fallback_brand=3
chmod +x "$dir/beam.com"

# check NAME PATTERN COMMAND...: the command ends with the status 0, and
# its output has a line that matches PATTERN.
check() {
    name=$1 pattern=$2
    shift 2
    echo "==> $name"
    out=$(timeout 900 "$@" 2>&1)
    rc=$?
    printf '%s\n' "$out" | tail -n 20
    if [ "$rc" = 0 ] && printf '%s\n' "$out" | grep -q -- "$pattern"; then
        echo "PASS: $name"
    else
        echo "FAIL: $name (status $rc)"
        fail=1
    fi
}

sum='^ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad  abc$'
check "the version" 'Erlang/OTP' sh "$dir/beam.com" --version
check "an Erlang script" "$sum" "$dir/beam.com" examples/hashsum.erl -- abc
check "the timers" '^timer_check: ok$' "$dir/beam.com" tests/programs/timer_check.erl
check "Elixir" '^2$' "$dir/beam.com" elixir -e 'IO.puts(1 + 1)'
check "a port program" '^hello$' "$dir/beam.com" elixir -e \
    '{out, 0} = System.cmd("echo", ["hello"]); IO.write(out)'
check "a program of -o" 'wrote' "$dir/beam.com" examples/hashsum.erl -o "$dir/hashsum.com"
[ -f "$dir/hashsum.com" ] && check "the program" "$sum" "$dir/hashsum.com" abc
exit "$fail"
