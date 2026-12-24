#!/usr/bin/env python3
"""ape_half.py FILE CPU OUT: the part of a program of cosmocc for one CPU.

A program of cosmocc (an APE file) holds two programs, one for x86_64 and
one for aarch64. OUT gets FILE with only the one for CPU (x86_64 or
aarch64). It still runs on each system of that CPU: its first 64 KB, which
a system or the APE loader reads, stay.

One number changes there for x86_64: the ELF header of aarch64 gets the CPU
0. The libc of beam.com looks for this header on Windows on ARM64. It would
start the half for aarch64, which is not there. Without the header, Windows
runs the half for x86_64 under its emulation.

x86_64 comes first in the file, so its half is the start of the file. For
aarch64, the bytes of x86_64 are zeros: no offset changes, and zeros need
almost no space in a compressed file. The zip at the end (the symbols and
the time zones) goes away.
"""
import re
import struct
import sys

HEAD = 0x10000  # The loaders read the headers from the first 64 KB.
# e_machine and e_version of aarch64, as the shell script writes them.
ARM_HEADER = rb"\267\0\1\0\0\0"
MACHINES = {"x86_64": 62, "aarch64": 183}


def segments(data):
    """{machine: [(offset, size)]}: the PT_LOAD segments of each program.

    The shell script at the start of the file has the ELF header of each
    program as the text of a printf command.
    """
    found = {}
    for text in re.findall(rb"printf '((?:\\[0-7]{1,3}|[^'\\]|\\.)*)'", data[:8192]):
        elf = re.sub(rb"\\([0-7]{1,3})", lambda m: bytes([int(m.group(1), 8) & 255]), text)
        if elf[:4] != b"\x7fELF" or len(elf) < 64:
            continue
        machine, = struct.unpack_from("<H", elf, 18)
        phoff, = struct.unpack_from("<Q", elf, 32)
        phentsize, phnum = struct.unpack_from("<HH", elf, 54)
        for i in range(phnum):
            kind, _, offset, _, _, size = struct.unpack_from("<IIQQQQ", data, phoff + i * phentsize)
            if kind == 1 and size:
                found.setdefault(machine, []).append((offset, size))
    return found


def half(data, cpu):
    found = segments(data)
    if set(found) != set(MACHINES.values()):
        sys.exit("ape_half.py: the file does not have a program for each CPU")
    x86, arm = (found[MACHINES[c]] for c in ("x86_64", "aarch64"))
    x86_end = max(o + s for o, s in x86)
    arm_start = min(o for o, _ in arm)
    arm_end = max(o + s for o, s in arm)
    if min(o for o, _ in x86) < HEAD or x86_end > arm_start:
        sys.exit("ape_half.py: the programs are not one after the other")
    if cpu == "x86_64":
        if data[:8192].count(ARM_HEADER) != 1:
            sys.exit("ape_half.py: no ELF header of aarch64 in the shell script")
        return data[:arm_start].replace(ARM_HEADER, ARM_HEADER.replace(b"267", b"000"), 1)
    # The loader of Apple silicon maps whole pages of 16 KB.
    end = min(len(data), (arm_end + 0x3FFF) & ~0x3FFF)
    return data[:HEAD] + bytes(arm_start - HEAD) + data[arm_start:end]


def main():
    if len(sys.argv) != 4 or sys.argv[2] not in MACHINES:
        sys.exit("usage: ape_half.py FILE x86_64|aarch64 OUT")
    with open(sys.argv[1], "rb") as f:
        data = f.read()
    with open(sys.argv[3], "wb") as f:
        f.write(half(data, sys.argv[2]))


if __name__ == "__main__":
    main()
