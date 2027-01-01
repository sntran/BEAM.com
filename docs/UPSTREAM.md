# Notes for upstream contributions

This file records what did not work when Erlang/OTP was built with
Cosmopolitan and with Emscripten, and when it ran in other projects: how
BEAM.com works around each problem, and what a fix upstream could be.
Keep it up to date when a new problem or workaround comes.

The groups, and the prefix of their ids: Cosmopolitan (C), WAMR (W),
Erlang/OTP (O), Emscripten (EM), workerd and Cloudflare Workers (CF),
V8 (V), websock_adapter (WS), Livebook (L), Elixir (EX), Elixir packages with
NIFs (E), Blink (B), rustler (R), fine (F), wasi-libc (WL), TinyCC (T),
LLVM (LL), xcc (XC) and OpenSSL (SSL).

[`patches/README.md`](../patches/README.md) lists each patch file of
BEAM.com, and the ids of the items that it is for.

Status words of the Cosmopolitan items:

- **3.3.2**: seen with cosmocc 3.3.2 (an older local toolchain).
- **4.0.2**: seen in CI with the official cosmocc 4.0.2.
- **HEAD**: checked in the Cosmopolitan source, commit `3293fad0`
  (2026-07-19), which is still version 4.0.2.

An item that is not a problem now says so in a line
**Status: obsolete** (the part that needed it is not in BEAM.com now) or
**Status: fixed upstream**.

BEAM.com uses cosmocc 5.1.0-patched.5 of
[sntran/cosmopolitan](https://github.com/sntran/cosmopolitan): the
official cosmocc 5.1.0 with one commit for each fix of its
[`PATCHES.md`](https://github.com/sntran/cosmopolitan/blob/main/PATCHES.md).
That file has the commit of each item that the fork fixes, and names the
items that upstream fixed in 5.1.0. The status of an item that the
fork fixes starts with "fixed in sntran/cosmopolitan 4.0.2-patched.N" (the
first release with the fix), and its part "Fix in sntran/cosmopolitan"
names the commit of that branch. An item whose status names only 4.0.2 is
from the time before 5.1.0: check it again before you use it.

The reproducers are small C files. Compile them with `cosmocc` (the fat
x86_64 + aarch64 compiler) unless the text says something else.

---

## Cosmopolitan

### C1. Writable data in a named section breaks `apelink`

**Status:** 3.3.2, 4.0.2. The linker script in HEAD has the same layout.

**Symptom.** The link stops with:

```
/tmp/fatcosmocc.XXXX.com.dbg: PE SizeOfRawData overlaps end of image
```

**Reproducer.**

```c
#include <stdio.h>
__attribute__((section("MY_DATA"))) int counter = 1;
char big[4000] = {1};
int main(void) { printf("%d %d\n", counter, big[0]); return 0; }
```

Without the `section` attribute, the link is correct.

**Cause.** `ape/ape.lds` puts `.data` in an output section that ends on a
page boundary, and the PE header gives `.data` a `SizeOfRawData` of
that size. `ld` puts the orphan section `MY_DATA` after `.data`, so the
last file byte of the data segment is no longer page-aligned. In
`apelink.c`, `ValidatePeImage()` uses the end of the last `PT_LOAD`
segment in the file as the image size, and the rounded-up raw data of
`.data` goes past it. In ERTS, the orphan section is `ERTS_LOW_WRITE`
(0x538 bytes, from `ERTS_WRITE_UNLIKELY()` in `erts/emulator/beam/sys.h`).

To find the cause, compare `readelf -SW x.com.dbg` (look for a section
between `.data` and `.bss`) with the PE section table at the `MZqFpD`
header of the `.com.dbg` file.

**Workaround in BEAM.com.** Do not use the section for Cosmopolitan (in
[`patches/otp/0001-cosmopolitan.patch`](../patches/otp/0001-cosmopolitan.patch)).

**Possible upstream fix.**

1. In `ape/ape.lds`, collect writable orphan sections into `.data`, or
   add `. = ALIGN(...)` after the orphans so that the file data ends on
   the boundary that the PE header uses. The script already lists
   `.PyRuntime` (Python) and `.subrs` (Emacs) by name for the same
   reason.
2. At minimum, make the error message name the section and the ELF
   section that makes the problem, for example: "orphan section
   MY_DATA after .data; put it in .data".

This is the most useful contribution: any program with a
`section("...")` variable fails with a message that does not help.

### C2. `cosmocc -MM` with more than one input file

**Status:** 3.3.2. The same check is in `tool/cosmocc/bin/cosmocc` in HEAD.

**Reproducer.**

```sh
printf 'int a;\n' > a.c; printf 'int b;\n' > b.c
cosmocc -MM a.c b.c
# cosmocc: fatal error: cannot specify '-o' with '-c', or '-E' with multiple files
```

GCC accepts this, and many build systems (OTP's `depend` targets) use
it. There is no `-o` on the command line: the fat wrapper adds its own
output file.

**Workaround in BEAM.com.** [`c_src/cosmo/depcc`](../c_src/cosmo/depcc) runs the
compiler once for each source file (`DEP_CC`).

**Possible upstream fix.** For `-M`/`-MM` without `-MD`/`-MMD` and
without `-o`, run only the x86_64 pass and write to stdout. Dependency
output is the same for the two architectures in almost all cases.

### C3. `POLL*` values are not compile-time constants

**Status:** 3.3.2. HEAD still declares them as `extern const int16_t`
(`libc/sysv/consts/poll.h`).

**Reproducer.**

```c
#include <poll.h>
#include <limits.h>
unsigned ev = (unsigned)(unsigned short)(UINT_MAX & ~(POLLIN|POLLOUT|POLLNVAL|POLLERR|POLLHUP));
int main(void) { return ev; }
/* error: unable to substitute constant */
```

A plain `static short ev = POLLIN;` compiles, but an expression with
more than one of these values does not. ERTS uses the values in
static initializers and in `switch` statements (`erl_poll.h`,
`erl_check_io.c`).

**Workaround in BEAM.com.** Use the `select()` back-end of ERTS
(`ac_cv_header_poll_h=no`), which has its own event bits.

**Possible upstream fix.** The `POLL*` values are the same on Linux,
the BSDs and XNU (1, 4, 8, 0x10, 0x20, 0x40...). If the Windows
emulation can use the same numbers, they can become normal `#define`
constants. Or the compiler's constant substitution can support
expressions with more than one magic constant.

### C4. `CLOCK_UPTIME` is defined but fails on Linux

**Status:** 3.3.2.

**Reproducer.**

```c
#include <stdio.h>
#include <time.h>
int main(void) {
    struct timespec ts;
    printf("rc=%d\n", clock_gettime(CLOCK_UPTIME, &ts));  /* rc=-1 on Linux */
    return 0;
}
```

**Effect.** A configure script that tests "is this clock id defined"
selects `CLOCK_UPTIME` (FreeBSD's name), and then ERTS aborts at boot
on Linux with `clock_gettime(CLOCK_UPTIME, _) failed: Invalid argument`.

**Workaround in BEAM.com.** Set the OTP configure cache variables to
`CLOCK_MONOTONIC`.

**Possible upstream fix.** Map `CLOCK_UPTIME` to `CLOCK_MONOTONIC` on
Linux (FreeBSD documents them as the same), or `#undef` the names that
only one OS supports. The comments in `libc/sysv/consts.sh` already
show this mapping.

### C5. `AF_LINK` without `struct sockaddr_dl`

**Status:** 3.3.2. HEAD defines `AF_LINK` in `libc/sysv/consts/af.h`,
and there is no `net/if_dl.h`.

**Effect.** Code that uses `#ifdef AF_LINK` to select BSD link-layer
addresses (ERTS `inet_drv.c`, the `socket` NIF) does not compile.

**Workaround in BEAM.com.** `#undef AF_LINK` in
[`c_src/cosmo/erts_cosmo.h`](../c_src/cosmo/erts_cosmo.h). Thus
`net:getifaddrs/0` gives no entry of the family `packet` or `link`.

**Possible upstream fix.** Add `<net/if_dl.h>` with `struct sockaddr_dl`
(BSD/XNU layout), or do not define `AF_LINK`.

### C6. Declared but not defined: `gethostid()`

**Status:** 3.3.2 (declared in `libc/runtime/runtime.h`). Not found in
HEAD, so it can be already removed; check again.

**Reproducer.** `#include <unistd.h>` and call `gethostid()`: the link
fails with `undefined reference to 'gethostid'`.

**Workaround in BEAM.com.** A stub that returns 0 (used only by
`erl_interface`).

**Possible upstream fix.** Implement it (for example from
`/etc/hostid`, or a hash of the host name, as glibc does), or remove
the declaration.

### C7. No `mkfifo()`

**Status:** 3.3.2, HEAD (only `sys_mkfifo` in an internal header).

**Reproducer.** `#include <sys/stat.h>` and call `mkfifo("x", 0600)`:
`undefined reference to 'mkfifo'`. On 3.3.2 the prototype is also
missing, so `-Werror=implicit-function-declaration` stops the compile.

**Workaround in BEAM.com.** A stub that returns -1 (only `run_erl` uses
it, and BEAM.com does not include `run_erl`).

**Possible upstream fix.** Add `mkfifo()`/`mkfifoat()` for the Unix
systems (the system call numbers are already in `nr.h`), and `ENOTSUP`
on Windows.

### C8. `-fstack-protector` fails to link on aarch64

**Status:** 3.3.2. HEAD has no `__stack_chk_guard` in `libc/`.

**Reproducer.**

```c
#include <string.h>
int f(const char *s) { char b[64]; strcpy(b, s); return b[1]; }
int main(int c, char **v) { return f(v[0]); }
```

```
cosmocc -fstack-protector-strong -o sp.com sp.c
cosmocc: x86_64 succeeded but aarch64 failed to link executable
... undefined reference to `__stack_chk_guard'
```

**Effect.** OTP 28/29 adds hardening flags by default, so configure
tests fail in a way that looks like a compiler bug ("This gcc
miscompiles the Erlang runtime system").

**Workaround in BEAM.com.** `--disable-security-hardening-flags`.
PDFium (for the NIF of ex_pdfium) compiles with `-fstack-protector` on
Linux, and its link failed in the same way. `patches/pdfium/toolchain.gn`
adds `-fno-stack-protector` after the flags of Chromium (see also C44).

**Possible upstream fix.** Define `__stack_chk_guard` for aarch64 (and
set it at startup, as x86_64 does with the TLS canary), or make
cosmocc drop `-fstack-protector*` on aarch64 with a warning.

### C9. `__truncxfhf2` missing

**Status:** 3.3.2 only. HEAD has it in `libc/intrin/float16.c`, so it
is fixed in newer releases.

**Effect.** A conversion from `long` to `_Float16` on x86_64 calls
`__truncxfhf2`, and the link fails.

**Workaround in BEAM.com.** Convert through `double` in `erl_bits.c`
(this change is also correct for OTP, see O1).

### C10. `-shared` is not supported

**Status:** known limit of Cosmopolitan.

**Effect.** OTP builds NIFs as shared objects (`asn1`, `crypto`,
`runtime_tools`...).

**Workaround in BEAM.com.** [`c_src/cosmo/noshared`](../c_src/cosmo/noshared)
writes placeholder files, so the OTP build continues. Such NIFs cannot
load.

**Possible direction.** Not a Cosmopolitan bug. For BEAM.com, static
NIFs (`--enable-static-nifs`) are the better way.

### C11. `argv[0]` is lost when Linux runs an APE file through `binfmt_misc`

**Status:** 4.0.2 in CI (GitHub `ubuntu-latest`, APE loader registered
with the command from the Cosmopolitan README: `:APE:M::MZqFpD::/usr/bin/ape:`).

**Effect.** The kernel starts `/usr/bin/ape /path/to/prog.com args...`
and the program gets the file path as `argv[0]`, not the `argv[0]` of
the `execve()` call. A multi-call program that selects its mode by
`argv[0]` (as BusyBox does) then runs the wrong mode. For BEAM.com this
was a loop: each "erl_child_setup" was a new emulator that started one
more "erl_child_setup". Through `sh ./prog.com`, `argv[0]` is kept, so
the problem shows only with `binfmt_misc`.

**Workaround in BEAM.com.** Select the helper program with an
environment variable (`BEAM_COM_PROGRAM`), and use `argv[0]` only as a
fallback.

**Possible upstream fix.** Register with the `P` (preserve-argv0) flag
and teach the APE loader the extra argument that the kernel then gives
(`/usr/bin/ape /path/to/prog.com ORIGINAL_ARGV0 args...`). At minimum,
document that `argv[0]` is not kept with `binfmt_misc`.

### C12. Windows: `mmap(MAP_FIXED)` in a `PROT_NONE` reservation fails

**Status:** 4.0.2 in CI (`windows-latest`). The cause is the best
explanation from the ERTS code; a small reproducer is still to do.

**Effect.** ERTS (64-bit) reserves a large address range with
`mmap(NULL, size, PROT_NONE, MAP_PRIVATE|MAP_ANONYMOUS|MAP_NORESERVE)`
and later commits parts of it with
`mmap(addr, n, PROT_READ|PROT_WRITE, ...|MAP_FIXED)`. On Windows the
second call fails, and ERTS stops at boot with
`erts_mmap: Failed to reserve physical memory for descriptors`. The same
file works on Linux, macOS and FreeBSD.

**Workaround in BEAM.com.** Do not define
`ERTS_HAVE_OS_PHYSICAL_MEMORY_RESERVATION` for Cosmopolitan (in
`erts/emulator/sys/common/erl_mmap.h`), so ERTS does not use this
reserve-then-commit method.

**Possible upstream fix.** On Windows, implement `MAP_FIXED` inside a
range that was reserved with `PROT_NONE` as `VirtualAlloc(MEM_COMMIT)`
(reserve with `MEM_RESERVE` first). This is a common pattern in
language runtimes (garbage collectors, JITs).

### C13. NetBSD and OpenBSD: `sh ./prog.com` stops at NUL bytes

**Status:** 4.0.2 in CI (vmactions NetBSD and OpenBSD 7.9 VMs).

**Effect.** `sh ./beam.com` prints `nul ('\0') in shell input`
(NetBSD) or `syntax error: NUL byte unexpected` (OpenBSD 7.9 ksh).
FreeBSD's `sh` and the ksh of OpenBSD 7.3 run the same file correctly (all
the tests of `tests/run.sh` passed through `sh` on OpenBSD 7.3 in CI). So
the "run it with sh" instruction does not work on NetBSD and on newer
OpenBSD versions.

**Workaround in BEAM.com.** Run the file through the APE loader
(`ape-x86_64.elf ./beam.com`). CI tests this. CI also runs the tests
through `sh` on OpenBSD 7.3, in a second job.

**Possible upstream fix.** Document this in the APE instructions. If
possible, move the first NUL byte after the part of the shell script
that these shells read before they stop.

### C14. OpenBSD 7.9: the APE loader aborts

**Status:** 4.0.2 in CI (vmactions OpenBSD 7.9 VM): `ape-x86_64.elf
./beam.com` gives `Abort trap (core dumped)` before the program starts.

**Note.** This is expected: the Cosmopolitan README supports "OpenBSD 7.3
or earlier". Newer OpenBSD versions only allow system calls from the
system libc (pinsyscalls, 7.5 and later), and statically linked programs
that make their own system calls stop. CI tests OpenBSD 7.3.

**Possible upstream work.** OpenBSD support after 7.4 would need the
system calls to go through `libc.so` on OpenBSD (as Go does since 1.22).
That is a large change.

### C15. Windows: `sysconf(_SC_OPEN_MAX)` fails with `EINVAL`

**Status: fixed upstream** in 5.1.0, which gives 1024. Open in 4.0.2.

**Effect.** ERTS stops at boot with
`erts_poll_init(): Failed to get max number of files: einval`.

**Workaround in BEAM.com.** In `erl_poll.c`, use `FD_SETSIZE` when
`sysconf()` fails. On Windows, `select()` of Cosmopolitan has this limit
(C78).

**Possible upstream fix.** Return a fixed limit on Windows (for example
the size of the Cosmopolitan fd table), as POSIX requires a value or -1
without an error for "no limit".

### C16. Windows: no `SCM_RIGHTS` (fd passing) over `AF_UNIX` socket pairs

**Status:** HEAD source (found by reading the code; the CI symptom fits).

**Effect.** ERTS starts `erl_child_setup` (the "forker") with
`socketpair(AF_UNIX)` + `fork()` + `execve()`, and passes the pipe fds of
each port program to it with `sendmsg(SCM_RIGHTS)`. On Windows,
`libc/sock/sendmsg.c` and `recvmsg.c` return `EINVAL` for any
`msg_control`, and `socketpair(AF_UNIX)` is a named pipe
(`libc/sock/socketpair-nt.c`). So the forker cannot work. In CI, the
forker child also kept the stdout/stderr pipes of `beam.exe` open, so the
test hung after the program ended.

**Workaround in BEAM.com.** On Windows (run-time test of `__hostos`), the
forker port starts no `erl_child_setup`
(`patches/otp/0006-windows-spawn.patch`):

- The spawn driver starts the program itself with `posix_spawn()`
  (`beam_com_spawn_nt()` of `c_src/cosmo/beam_com.c`). The pipes of the
  port have `O_CLOEXEC`, and the file actions give the ends of the child
  as its fds 0, 1 and 2. A program of `/zip/bin` is a helper of the
  file. `{spawn, Command}` runs `sh -c` with the `sh.exe` (else `sh`) in
  `PATH`, because `posix_spawnp()` (`commandv()`) tries no `.exe`.
- `posix_spawn()` of Cosmopolitan gives the child each descriptor with
  no `O_CLOEXEC` (`libc/proc/describefds.c`), and the sockets and the
  files of ERTS have no `O_CLOEXEC`. On Unix, `erl_child_setup` closes
  them. So `beam_com_spawn_nt()` adds a close action for each number from
  3 to 64 above the last descriptor. In a test, a listen socket of the VM
  stayed open in a port program (`ping -n 15`) for 14 s after its close;
  now a connection gets `econnrefused`.
- Since 5.1.0, `posix_spawn()` runs the actions in order, in a child of
  `vfork()` that is a part of the same process, with a copy of the
  descriptor table. 4.0.2 read the ends of the pipes from the table of the
  parent. So the ends first get copies at free numbers, then the others
  close, and then the copies go to 0 and 1 (or 3 and 4). In the child,
  `__wrap_close()` gives no error for a number that is not open.
- Do not hold `__fds_lock()` during `posix_spawn()`. The child has its own
  pid, and the unlock of a recursive mutex refuses another pid. The lock
  then stays taken, and the VM hangs.
- Since 5.1.0, a program that ignores SIGCHLD gets no exit status of a
  child on Windows, as on Unix. ERTS ignores the signal, so
  `spawn_nt_sigchld()` gives it the default action.
- The pid is known at once, so no message "Go" comes on the output of
  the program: the first event of the port (input, or a timer of 0 ms)
  sends the ack of the open.
- A thread for each program waits for its end, and writes the exit
  status to a pipe that the forker port reads. A native program exits
  with its code, not with a wait status (`code << 8`), and the thread
  converts it.
- The write end of the pipe is non-blocking, as on Unix. A pipe of
  Cosmopolitan on Windows has a buffer of 64 KiB (4 KiB in 4.0.2,
  `libc/calls/pipe-nt.c`). Cosmopolitan cancels a non-blocking write
  that does not fit, and gives `EAGAIN` (`libc/calls/readwrite-nt.c`).
  It does this also when a reader waits and a part of the data went
  into the pipe: that data is lost. And `poll()` and `select()` report a
  write end as ready at once, also when the pipe is full. In a test, 3000
  bytes to `cat` came back in 27 ms, and of 5000 bytes, only 40 came back
  in 20 s. The wraps of
  `write()`, `writev()` and `select()` in `c_src/cosmo/beam_com_pipe.c`
  get the free space of the pipe with `NtQueryInformationFile()`
  (`WriteQuotaAvailable`). A write gives at most that number of bytes to
  Cosmopolitan, so it completes at once, and a full pipe gives `EAGAIN`.
  `select()` does not report a full pipe: it waits in steps of 5 ms and
  reports the pipe when it has space again. `tests/cosmo/pipe_check.c`
  checks this on Windows; with no wraps, it fails.
- On Unix, `select()` reports a pipe only when `PIPE_BUF` (4096) bytes fit.
  Without this rule, a reader that takes one byte at a time (`dd bs=1`)
  got 1 or 2 bytes for each `select()` of the VM: 200,000 bytes were not
  complete after 60 s. So the wrap of `select()` waits for 4096 free bytes,
  but at most 5 ms, because a reader that waits for many bytes also makes
  the free space small.
- Windows subtracts the size of a read that waits from
  `WriteQuotaAvailable`. A reader that waits for as many bytes as an empty
  pipe holds gives 0, as a full pipe does. Most native programs read
  so (`python`, `git`, `findstr`): no write reached them, and the halt
  of the VM waited for the queue of the port. So for the value 0, the
  wrap starts a write of 1 byte with its own `OVERLAPPED`, and gives 1.
  To a reader that waits, the write completes at once. To a full pipe,
  the byte waits in the pipe until the reader reads; meanwhile a write
  gives `EAGAIN`, and `select()` does not report the pipe. The wrap
  never cancels this write: Windows can cancel a write after the reader
  took its byte, and `GetOverlappedResult()` then gives
  `ERROR_OPERATION_ABORTED` and a count of 0. In a test of 128 KiB and
  of 1 MiB, a byte came two times in each of 8 runs. At the close of
  the write end (`__wrap_close()`), a thread keeps a copy of the handle
  until the write ends, so the reader gets the byte and then the end of
  the file. Windows cancels a write that waits at the exit of the
  process, and the reader does not get its byte. On Unix, the data stays
  in the pipe. So after the first byte that waits, an `atexit()` handler
  waits at most 2 s, for all the bytes together (also the bytes of the
  closer threads). The `exit()` of Cosmopolitan runs the handler also
  from another thread, as ERTS calls it for `erlang:halt/0,1`. In a test,
  a reader that read 300 ms late got all of 4097 bytes, and the writer
  exited after 307 ms; before, it got 4096. A reader that never reads holds
  the exit for 2 s. `_exit()` and `ExitProcess()` (`erlang:halt/2` with
  `{flush, false}`) do not wait. A copy of the
  read end, as Cygwin keeps for its query of the free space, does not
  work here: a query on it wakes a native reader that waits in a
  synchronous `ReadFile()` on the overlapped handle, and that reader
  then sees the end of the file.
- `os.erl`: with `{unix, windows}`, `os:find_executable/1` tries the
  suffixes of Windows.

Kernel still resolves names with the DNS client of Erlang (no
`inet_gethost`).

**Possible upstream fix.** For a non-blocking write to a pipe on Windows,
write at most the free space of the pipe. `WriteQuotaAvailable` of the
write end is smaller while a reader waits, and the count of
`GetOverlappedResult()` after `CancelIoEx()` is not reliable for a
pipe. So keep a write that waits, as the wrap does, and do not cancel
it. In `poll()`, report the write end of a full pipe as not ready. In
`posix_spawn()`, give a way to close each descriptor that the file
actions do not name (as `posix_spawn_file_actions_addclosefrom_np()`). In
`commandv()`, try `.exe` and `.com` on Windows. Implement fd passing
between Cosmopolitan processes (the fd table is already serialized for `execve()` in
`_COSMO_FDS_V2`, and `DuplicateHandle()` can copy handles into a known
peer process). At minimum return `ENOTSUP`, not `EINVAL`.

Related notes from the same code reading (not yet seen in CI):

- `fork()` on Windows copies every private mapping of the parent with
  `WriteProcessMemory` (`libc/proc/fork-nt.c`), also large untouched
  anonymous mappings. For a runtime like ERTS (about 1 GiB of reserved
  literal area) this is slow and doubles the memory. A fast path for
  fork-then-exec (or a documented `posix_spawn()` recommendation) would
  help.
- `poll()` on Windows checks pipes every 200 ms (`POLL_INTERVAL_MS`), can
  report a pipe readable when `PeekNamedPipe` succeeds with 0 bytes, and
  never reports `POLLOUT` for an `O_RDWR` pipe polled with `POLLIN`
  (`libc/calls/poll-nt.c`).
- `uname()` gives sysname `"Windows"`, so `os:type()` is
  `{unix, windows}` in ERTS.
- `sched_getaffinity()` on Windows wants `size == sizeof(cpu_set_t)`
  exactly (`libc/proc/sched_getaffinity.c`); Linux accepts a larger size.

### C17. BSD and XNU: `sendmsg`/`recvmsg` do not convert `struct cmsghdr`

**Status:** 4.0.2 in CI (macOS arm64 and x86_64, FreeBSD, NetBSD, OpenBSD
7.3). HEAD source: `libc/sock/sendmsg.c` and `recvmsg.c` give the
`msghdr` to the kernel unchanged (only `msg_name` is converted).

**Effect.** Cosmopolitan's `struct cmsghdr` has the Linux layout (64-bit
`cmsg_len`, data at offset 16). The BSD and XNU kernels use a 32-bit
`cmsg_len`, so they read the high half of `cmsg_len` as the level, and
`sendmsg(SCM_RIGHTS)` fails with `EINVAL`. The data offset is also
different (12 on XNU, 16 on the BSDs). For `recvmsg`, the kernel writes
`msg_flags` at offset 44, which is the upper half of the 64-bit
`msg_controllen`, so `MSG_CTRUNC` is lost. In ERTS every port program
(`os:cmd/1`, `inet_gethost`) failed with
`Failed to write to erl_child_setup: 22` on macOS and the BSDs. It works
on Linux, where the layouts are the same.

**Workaround in BEAM.com.** `sys_uds.c` writes and reads the control
message in the native layout when `__hostos` is a BSD or XNU.

**Possible upstream fix.** In `sendmsg()`/`recvmsg()` on BSD and XNU,
convert each `cmsghdr` (length, level, type and data offset) and
`msg_flags`, in the same way as `msg_name` is already converted.

### C18. Windows: no public API for the name servers, no `crypt32` imports

**Status:** 4.0.2 (headers in the cosmocc package). Not a bug; notes for
programs that bring their own resolver or TLS stack.

**Name servers.** On Windows there is no `/etc/resolv.conf`.
Cosmopolitan's resolver reads the name servers from the registry in
`__get_resolv_conf_nt()` (`third_party/musl/resolvconf.c`), which is
reached through `__get_resolv_conf()`. The function is exported from
`libcosmo.a`, but its header (`third_party/musl/lookup.internal.h`) is
internal, it returns IPv4 servers only (at most `MAXNS`, 3) and no
`search` list (both are `TODO(jart)` in the source). The same is true
of `GetHostsTxtPath()` (`libc/calls/sysdir.internal.h`), which gives
`C:\Windows\System32\drivers\etc\hosts`. A program with its own
resolver (ERTS: `inet_res`) has no public way to get this information.
`GetAdaptersAddresses()` (iphlpapi) is imported and declared, so a
program can also read the servers itself.

**Certificates.** `libc/nt/` has no import stubs for `crypt32.dll`
(`CertOpenSystemStoreW`, `CertEnumCertificatesInStore`,
`CertCloseStore`). A program that wants the trusted roots of Windows
loads the DLL with `LoadLibrary()` and calls the functions through
`GetProcAddress()` pointers declared with `__attribute__((__ms_abi__))`
(the pattern of `libc/dlopen/dlopen.c`). This works.

**Workaround in BEAM.com.** `windows_setup()` in `c_src/cosmo/beam_com.c`
uses `__get_resolv_conf()` and `GetHostsTxtPath()` for an inetrc file,
and `crypt32` through `LoadLibrary()` for a PEM file.

**Possible upstream fix.** Move the two declarations to a public header
(for example `libc/calls/calls.h` or a new `libc/dns.h`), or add a
public function that returns the name servers, and consider `crypt32`
stubs in `libc/nt/`.

---

### C19. `cosmocc` does not take assembler files

**Status:** 3.3.2; HEAD (`tool/cosmocc/bin/cosmocc` stops with
"assembler input files not supported" for `.s` and `.S`).

**Symptom.** `cosmocc -c trampoline.S` fails, so a project cannot use
the per-CPU assembly files that many runtimes have (WAMR has one for
each CPU), even when the file selects the CPU with `#if`.

**Workaround in BEAM.com.** Compile the file with
`x86_64-unknown-cosmo-cc` and `aarch64-unknown-cosmo-cc`, and put the
aarch64 object in `.aarch64/` next to the x86_64 object (the layout that
`cosmocc` and `cosmoar` use).

**Possible upstream fix.** For `.S`, run the preprocessor and the
assembler of each CPU, as for C files. A `.s` file cannot be for both
CPUs, but `.S` with `#if defined(__aarch64__)` can.

### C20. No `mremap()`

**Status:** 3.3.2 (link error), HEAD (only `cosmo_mremap()` in
`libc/runtime/runtime.h`).

**Symptom.** Code that uses `mremap()` when `_GNU_SOURCE` is defined
does not link: `undefined reference to 'mremap'`. A configure test that
runs on the build machine (with the host compiler) finds `mremap()`.

**Workaround in BEAM.com.** WAMR is compiled with `WASM_HAVE_MREMAP=0`,
and it uses its own implementation.

**Possible upstream fix.** Export `mremap()` with the Linux signature
(`cosmo_mremap()` already exists), or document the name.

### C21. Windows: the exit code is the POSIX wait status

**Status:** HEAD (`libc/intrin/exit.c`, `_Exit()`).

**Symptom.** On Windows, a Cosmopolitan program that calls `exit(1)`
has the exit code 256 for cmd.exe, PowerShell and other Windows
programs (`exit(3)` gives 768, `exit(127)` gives 32512). Exit code 0 is
not changed, so the problem is easy to miss.

**Cause.** `_Exit()` gives Windows `status << 8` (the POSIX wait status),
so that a Cosmopolitan parent can decode it with `WEXITSTATUS()`
(`libc/proc/wait4-nt.c` returns the Windows exit code as the wait
status). A native Windows parent sees the shifted value.

**Workaround in BEAM.com.** `beam_com_exit()` (called from
`erts_exit_epilogue()` and for the errors of `beam_com.c`): on Windows it
calls `ExitProcess(status)` after the exit handlers (in a destructor of
priority 101, the last one), or at once for `_exit()`. A Cosmopolitan
parent now reads status 3 as "killed by signal 3"; BEAM.com is mostly
started by native programs on Windows, so the Windows convention wins.

**Possible upstream fix.** An option to give Windows the plain status
(for programs that are started by native Windows programs), or a way for
`wait4-nt.c` to tell a plain status from a wait status.

### C22. aarch64: x28 holds the thread pointer

**Status:** cosmocc 4.0.2 (`bin/cosmocc`: `-ffixed-x18 -ffixed-x28`;
`libc/thread/tls.h`: `__get_tls()` reads x28).

**Symptom.** Not seen as a crash: found before the first run, when the
ARM JIT of OTP was prepared. The ARM JIT keeps the Erlang register X3 in
x28 (`beam/jit/arm/beam_asm.hpp`). While JIT code runs, x28 would not
point at the thread information block, so every C function that the JIT
calls (BIFs, the garbage collector, allocators) and every signal handler
would read a wrong TLS pointer.

**Cause.** Cosmopolitan reserves x28 for its TLS on aarch64 (x18 is
reserved by macOS). Code that is not compiled by cosmocc, such as
generated code, must leave x28 alone.

**Workaround in BEAM.com.** The ARM JIT uses its register layout of
DEBUG builds under `__COSMOPOLITAN__`: X0-X2 in x25-x27, X3-X5 in the
caller-saved x15-x17. x28 is not used.

**Possible upstream fix.** Document the reserved registers next to the
aarch64 notes of cosmocc, for JITs and hand-written assembly.

### C23. The dependency pass (`-M`, `-MM`, `-E`) defines no CPU

**Status:** cosmocc 4.0.2 (`bin/cosmocc`, `INTENT=cpp`: `-U__x86_64__`
and the other CPU macros).

**Symptom.** `make depend` of OTP stops at `#error` lines that expect
x86_64 or aarch64 (`beam_jit_main.cpp`: "Platform lacks implementation
for clearing instruction cache").

**Cause.** For the preprocessor only, cosmocc removes the macros of the
CPU, because the output is for both CPUs. Code that selects by CPU gets
neither branch.

**Workaround in BEAM.com.** The wrapper files of the fat JIT take the
x86 files when no CPU is defined (the dependencies are the same), and
the `#error` of `beam_jit_main.cpp` does not apply to that pass.

**Possible upstream fix.** Document it; or make the dependency output
the union of the x86_64 and the aarch64 pass.

### C24. unveil() hides the APE loader from execve()

**Status:** cosmocc 4.0.2 (`libc/proc/execve-sysv.c`, `libc/calls/unveil.c`).

**Symptom.** After `unveil()` on Linux, a program that executes an APE
file (here: itself, for its helper programs) gets `ENOEXEC`: the helper
does not start.

**Cause.** When the kernel cannot run an APE file, `execve()` tries the
APE loader: `/usr/bin/ape`, `$TMPDIR/.ape-1.10`, `$HOME/.ape-1.10` and
`./.ape-1.10`. Landlock hides these paths unless they are unveiled.

**Workaround in BEAM.com.** When there are unveil rules, the launcher
also unveils the loader paths that exist (`rx`), the loader that runs
the process (`/proc/self/exe`, see C31), and its own file.

**Possible upstream fix.** Document it next to `unveil()`, or unveil the
loader that started the process automatically.

### C25. close() and the open of a file in another thread: a race

**Status:** 5.1.0 and the master branch of 2026-12-24
(`libc/calls/close.c`). 4.0.2 had another race at the same place. Fixed in
the release 5.1.0-patched.2 of the fork.

**Symptom.** `close()` of an open file gives -1 with `EBADF`, and the file
stays open for ever. With 8 threads that open and close `/dev/null`, after
16 to 856 calls of a thread (6 of 6 runs, Linux x86_64).

**Reproducer.** The table of the descriptors must have an entry for the
number. An open of `/zip` files makes the table larger.

```c
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <unistd.h>
static void *work(void *arg) {
  for (int i = 0; i < 100000; ++i) {
    int fd = open("/dev/null", O_RDONLY);
    if (close(fd)) printf("close(%d): errno %d\n", fd, errno);
  }
  return 0;
}
int main(void) {
  int z[40];
  pthread_t t[8];
  for (int i = 0; i < 40; ++i) z[i] = open("/zip/.cosmo", O_RDONLY);
  for (int i = 0; i < 40; ++i) close(z[i]);
  for (int i = 0; i < 8; ++i) pthread_create(t + i, 0, work, 0);
  for (int i = 0; i < 8; ++i) pthread_join(t[i], 0);
}
```

**Cause.** `close()` marks the entry of the descriptor as reserved
(`kFdReserved`), calls the `close` system call, and then clears the entry.
Between the last two steps, another thread can open a file and get the
same number from the kernel. Its `close()` then finds the mark of the first
thread, gives `EBADF`, and does not call the system.

In 4.0.2, `close()` cleared the entry with no mark. When a `/zip` open of
another thread came into the gap, `close()` cleared the entry of that open,
and its `read()` gave `EBADF`. About 1 start in 100 of a busy machine
stopped with `File operation error: ebadf` for a file of kernel. The mark
of 5.1.0 prevents this case.

**Workaround in BEAM.com.** None since that release. Before, `close()` of
the emulator held the lock of the table of the descriptors.

**Possible upstream fix.** On Unix, call `sys_close()` at once when the
entry is empty (`kFdEmpty`), and do not touch the table: the descriptor
belongs to the kernel alone. With it, 8 of 8 runs of the reproducer pass.

### C26. close() of a /zip file and the open of a real file: a race

**Status: fixed upstream** in 5.1.0. Open in 4.0.2 (`libc/runtime/zipos-close.c`,
`libc/calls/close.c`, `libc/calls/fstat.c`).

**Symptom.** A build of an Elixir project (`beam.com
examples/greeter_ex -o greeter_ex.com`, which reads many files of the zip at the same
time) sometimes dies with `SIGSEGV` (seen in CI on NetBSD, exit 139).
`beam.com mix format` (many files at the same time)
dies the same way in `__zipos_fstat()`, called by `fstat()` in
`efile_open()` of `read_file_nif` on a dirty I/O thread: 5 of 200 runs,
with 4 runs at the same time.

**Cause.** `__zipos_close()` calls the `close` system call first, then
frees the handle (`munmap()`), and `close()` clears the entry in `g_fds`
after that. The lock of the table is held, but the open of a real file
does not take it: in the gap, another thread opens a real file, gets the
number that the kernel has just freed, and calls `fstat()` on it.
`fstat()` (and `read()` and the others) sees the old `kFdZip` entry, and
uses the freed handle.

**Fix.** The `close()` of 5.1.0 clears the entry of a `/zip` descriptor
first, then calls the `close` system call, and then frees the handle.
Before, `__wrap_close()` of BEAM.com did this (0 of 400 runs failed).

### C27. mkdir() of a drive root gives EACCES on Windows

**Status:** 4.0.2 and 5.1.0 (`libc/calls/mkdirat-nt.c`).

**Symptom.** On Windows, `beam.com INPUT -o OUTPUT` of Elixir code failed:
`File.Error ... reason: eacces, action: "make directory (with -p)"` for
the temporary directory, which existed.

**Cause.** Elixir's `File.mkdir_p/1` makes each parent directory from
the root (`/C`, `/C/Users`, ...), and accepts only `eexist` for one that
exists. Cosmopolitan's `mkdir()` on Windows calls `CreateDirectory()`,
which is denied for a drive root (`C:\`), and gives `EACCES`. POSIX
says that `mkdir()` of an existing path gives `EEXIST`.

**Workaround in BEAM.com.** The emulator is linked with
`-Wl,--wrap=mkdir`, and `__wrap_mkdir()` in `c_src/cosmo/beam_com.c` gives
`EEXIST` in place of `EACCES` on Windows when the path exists.

**Possible upstream fix.** In `sys_mkdirat_nt()`, give `EEXIST` when
`CreateDirectory()` fails and the path exists.

### C28. chown() gives ENOSYS on Windows, also with -1 and -1

**Status:** 4.0.2 and 5.1.0 (`libc/calls/chown.c`, `fchownat.c`).

**Symptom.** On Windows, `mix test` stopped at the start: `File.Error
could not touch ".../mix_user_check_...": function not implemented`, in
`Mix.Utils.detect_user_id!/0`.

**Cause.** `prim_file:write_file_info/3` (which `File.touch/1` of Elixir
calls) always sets the owner, with `-1` and `-1` when the owner does
not change. POSIX changes nothing then, but Cosmopolitan's `chown()`
gives `ENOSYS` on Windows for all values.

**Workaround in BEAM.com.** The emulator is linked with
`-Wl,--wrap=chown`, and `__wrap_chown()` in `c_src/cosmo/beam_com.c`
calls the real `chown()` first. Where the system permits the call, the
result is that of the system: for example, Linux clears the setuid and
setgid bits of the file. When the system refuses the call with
`ENOSYS`, `EPERM` or `EACCES`, and the call changes no owner and no
group, the wrap gives 0 when the path exists, else the error of
`stat()` (`ENOENT`, on which `File.touch/1` makes the file). The
refusals are:

- `ENOSYS` of Cosmopolitan on Windows.
- `EPERM` of the sandbox of Linux, which has no promise `chown`
  (#172). Before the wrap, `file:change_mode/2` and
  `file:change_time/2` failed with it.
- The sandboxes of macOS (Seatbelt) and of OpenBSD (`unveil()`), which
  can refuse the call too.

`File.cp/3` of Elixir copies the owner of the source, and `mix release`
copies `config/runtime.exs` with it. `tests/run.sh` checks the bits on
Linux (`sandbox_check setid`) and the call in the sandbox, and
`tests/run.ps1` checks the call on Windows.

**Possible upstream fix.** In `chown()` and `fchownat()` on Windows,
return 0 for `-1` and `-1`, and for the owner and the group of the file,
when the path exists.

### C29. No `kqueue()` and `kevent()` for programs

**Status:** cosmocc 4.0.2, HEAD. `<sys/event.h>` is empty ("eventfd()
is meh").

**Reproducer.**

```c
#include <sys/event.h>
int main(void) { return kqueue(); }
/* error: implicit declaration of function 'kqueue' */
```

**Cause.** libc has the system calls as `sys_kqueue` and `sys_kevent`
(global, "no wrapper" in `libc/sysv/syscalls.sh`, with the numbers of
macOS, FreeBSD, NetBSD and OpenBSD, also on aarch64), but no header
declares them, and there is no `struct kevent`. The struct is not the
same on all systems: FreeBSD 12 adds `ext[4]` (64 bytes), NetBSD has a
32-bit filter and flags (40 bytes with `__kevent50`), and on NetBSD
`EVFILT_READ` is 0 and `EVFILT_VNODE` is 3 (-1 and -4 on the others).
On macOS, `sys_kevent` is not `kevent` (363) but `kevent64` (369):
`struct kevent64_s` (48 bytes, with `ext[2]`) and a `flags` argument
before the timeout, which is then a seventh argument. A call with the
arguments of `kevent()` gives the timeout pointer as `flags`; the first
version of the watcher did this, and on macOS it fell back to the
interval (CI of #29).

**Workaround in BEAM.com.** `c_src/cosmo/beam_com_watch.c` declares
`sys_kqueue()` and `sys_kevent()` itself, and has the four layouts of
`struct kevent`. It selects one at run time (`IsNetbsd()`,
`IsFreebsd()`, `IsXnu()`). On macOS it always gives
`KEVENT_FLAG_IMMEDIATE`, so the kernel does not read a timeout, and it
waits with `poll()` on the kqueue descriptor.

**Possible upstream fix.** Public `kqueue()` and `kevent()` with one
`struct kevent` (for example the FreeBSD layout) that libc converts to
the layout of the system, and `ENOSYS` on Linux and Windows.

### C30. `open()` cannot give `O_EVTONLY` (macOS)

**Status:** cosmocc 4.0.2, HEAD (`libc/calls/xoflags.c`).

**Symptom.** A descriptor that only watches a file with kqueue must be
opened with `O_EVTONLY` (0x8000) on macOS, so that it does not keep the
volume busy (an unmount or an eject then works).

**Cause.** `open()` takes the Linux values of the `O_*` flags, and
`__xoflags()` converts them to the values of the system. It gives
`EINVAL` for an unknown bit, and it has no flag for `O_EVTONLY`. The
system call stubs of `open` are hidden, so a program cannot call them.

**Workaround in BEAM.com.** The watcher opens with `O_RDONLY`. On macOS
it can then keep a removable volume busy while it runs.

**Possible upstream fix.** Add `O_EVTONLY` (0 on the other systems, or
`O_PATH` on Linux) to `<fcntl.h>` and to `__xoflags()`.

### C31. WSL: execve() of an APE file starts it as a Windows program

**Status:** cosmocc 4.0.2 (`libc/proc/execve-sysv.c`,
`libc/runtime/winmain.greg.c`).

**Symptom.** On WSL2 (Debian 13, with the default binfmt_misc entry
`WSLInterop`), `sh ./beam.com --version` prints `error: APE is running on
WIN32 inside WSL. You need to run: sudo sh -c 'echo -1 >
/proc/sys/fs/binfmt_misc/WSLInterop'`. Then ERTS stops, in some runs,
with `Failed to read from erl_child_setup: 104` and a crash dump. A
program that opens a port stops each time. A native file
(`--target x86_64-linux`) works.

**Cause.** The shell script of the APE file starts the first process
with the APE loader. BEAM.com then executes its own file again for
`erl_child_setup` (and `inet_gethost`, `epmd`). Cosmopolitan's
`execve()` gives the APE file to the kernel first, and starts the APE
loader only when the kernel gives `ENOEXEC`. On WSL, the `WSLInterop`
entry (magic `MZ`) matches the APE file, so the kernel accepts it and
starts it as a Windows program. There, `IsWslChimera()` in
`winmain.greg.c` prints the error and exits with 77. The same occurs
on Linux with any binfmt_misc entry for `MZ` (for example Wine).

**Workaround in BEAM.com.** `beam_com_execve()` in `c_src/cosmo/beam_com.c`:
on Linux, when `/proc/self/exe` is not the program file (a loader runs
it) and the file to start is an APE file, it executes `/proc/self/exe`
(the loader) with the arguments `ape - FILE ARGV0 ARGV1 ...`. The
kernel never gets the APE file. The helper programs, `epmd`, the
`spawn_executable` ports of `erl_child_setup` and the file watcher
script of the tools use it. A native file starts itself as before.
`tests/run.sh` checks it with a `WSLInterop` entry in the binfmt_misc
of a user namespace (Linux 6.7 or later).

**Possible upstream fix.** In `sys_execve()`, on Linux, when the process
runs under the APE loader (or on WSL, where `/proc/sys/fs/binfmt_misc/
WSLInterop` exists), start an APE file with the loader first, not with
the kernel. Or: in `winmain.greg.c`, when `IsWslChimera()`, execute the
file again with the Linux loader in place of the exit.

### C32. macOS arm64: the child of fork() can hang in the fork handlers of libSystem

**Status:** cosmocc 4.0.2, APE loader 1.10 (`ape/ape-m1.c`, `sys_fork()`).
Seen in CI on macOS 26.6 arm64, in 3 of about 10 runs (October 2026).
Not seen on macOS x86_64, Linux or the BSDs.

**Symptom.** After a run of `beam.com` (for example `beam.com --strace
--version`, or `beam.com examples/hashsum.erl -- abc`), a process
`.ape-1.10 bin/beam.com ...` stays, with PPID 1 and the state `R<`. It
uses the CPU and does not stop. The program itself ended correctly.
`tests/run.sh` fails with "processes still running after the tests".

**Cause.** On XNU arm64, the APE loader gives Cosmopolitan its system
calls, and `sys_fork()` calls `fork()` of libSystem. That `fork()` runs
the fork handlers of libSystem in the child (`libSystem_atfork_child`).
The emulator has threads when it forks (`forker_start()`, for
`erl_child_setup`). The `sample` of the process that stays shows one of
two stacks:

- `sys_fork` → `fork` → `libSystem_atfork_child` →
  `dispatch_atfork_child` → `_objc_atfork_child`, at all samples.
- `sys_fork` → `fork` → `libSystem_atfork_child` → `xpc_atfork_child` →
  `-[OS_xpc_object dealloc]` → `cache_t::bad_cache` → `_objc_fatal` →
  `abort_with_reason`. The signal goes to the handler of Cosmopolitan,
  which does not return.

So the child never gets to its `execve()`. This is the known limit of
`fork()` in a process with threads on macOS: the handlers of
libobjc and libxpc are not safe there.

**Fix in BEAM.com.** On macOS arm64, `forker_start()` starts
`erl_child_setup` with `posix_spawn()` of libSystem, which runs no fork
handlers (`beam_com_spawn_helper()` in `c_src/cosmo/beam_com.c`, and
`patches/otp/0001-cosmopolitan.patch`). The APE loader gives `dlopen()`
and `dlsym()` (version 6 of its table), so the program gets
`posix_spawn()` through `cosmo_dlopen()` and `cosmo_dltramp()`:

- The file actions do what the child of `forker_start()` did: the end
  of `erl_child_setup` at fd 3, and the end of the emulator closed.
  `POSIX_SPAWN_SETSID` gives the new session of `setsid()`.
- The file of the process is the loader (`_NSGetExecutablePath()`). It
  runs this file again as `LOADER - FILE erl_child_setup MAX_FILES`,
  with `BEAM_COM_PROGRAM=erl_child_setup`, as `beam_com_exec_helper()`
  does.
- When a function of libSystem is not there or `posix_spawn()` fails,
  `fork()` starts the child as before. macOS x86_64 and the other
  systems use `fork()`.

The other forks of BEAM.com do not change: `erl_child_setup` has one
thread when it starts the port programs, and `start_epmd()` forks before
the threads of the emulator.

**Possible upstream fix.** The APE loader gives Cosmopolitan
`posix_spawn()` of libSystem (it runs no fork handlers), and
Cosmopolitan uses it on XNU for `posix_spawn()` and for a `vfork()`
that executes a program at once.

### C33. x86_64: memchr() of 0 bytes reads 16 bytes

**Status: fixed upstream** in 5.1.0. Open in 4.0.2
(`libc/intrin/memchr.c`). Seen in CI one time in about 50 runs of the unit
tests (October 2026).

**Symptom.** `beam.com test --cover` stopped with `Uncaught SIGSEGV
(SEGV_MAPERR)` in `memchr`, which `decode_packet_3` called. `RDX` (n)
was 0, and `RDI` (s) was the first byte after a mapping.

**Reproducer.**

```c
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>
int main(int argc, char **argv) {
  long pg = sysconf(_SC_PAGESIZE);
  size_t n = argc - 1; /* 0 with no argument; not a constant */
  char *m = mmap(0, 2 * pg, PROT_READ | PROT_WRITE,
                 MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
  munmap(m + pg, pg);
  printf("%p\n", memchr(m + pg - n, '\n', n)); /* n = 0: SIGSEGV */
  return 0;
}
```

With a length of 0 that is a constant, GCC gives `NULL` at compile
time, and the program does not call `memchr()`.

**Cause.** `memchr_sse()` reads the aligned 16 bytes at `s & -16`
before it compares `s` with the end, also when `n` is 0. When `s` is the
first byte after a mapping that ends on a page boundary, that read
faults. The C standard permits `memchr(end, c, 0)`, and the result is
`NULL`. ERTS calls `memchr(ptr, '\n', 0)` for an empty binary in
`decode_packet/3` (`packet_get_length()`), so a binary that ends exactly
at the end of a mapping stopped the VM. `memrchr()` reads nothing when
`n` is 0. On aarch64, `memchr()` has another implementation.

**The other functions.** `tests/cosmo/libc_edges.c` calls 20 functions
with buffers that end at the end of a mapping, and with buffers that
start after a page that is not mapped, for each length from 0 to 80.
With cosmocc 4.0.2 on x86_64, three functions fault: `memchr()` and
`memccpy()` with a length of 0, and `strncpy()` (C34). With 5.1.0, no
function faults, on x86_64 and aarch64. `step_test` runs the program, and
a fault stops the build. Before, a wrap of the emulator gave `NULL` for a
length of 0.

### C34. strncpy() reads the source past n bytes

**Status:** fixed in sntran/cosmopolitan 5.1.0-patched.1 ("Fix overread
in strncpy() and stpncpy()"). Open in 4.0.2 and 5.1.0
(`libc/str/strncpy.c`).

**Symptom.** `tests/cosmo/libc_edges.c` (C33): `strncpy(dst, src, n)`
faults for each `n` when the `n` bytes of `src` end at the end of a
mapping and have no NUL.

**Cause.** `strncpy()` calls `strlen(src)` first, so it reads the
source up to its NUL, also past `n` bytes. The C standard lets the
source be an array with no NUL in its first `n` bytes, and then the
function reads only `n` bytes. The two calls of `strncpy()` in ERTS
(`inet_drv.c` and `inet_gethost.c`) copy strings that end with a NUL,
so ERTS does not get the fault today. C code that copies a field of a
fixed size can get it.

**Possible upstream fix.** `srclen = strnlen(src, dstlen)` in place of
`strlen(src)` in `strncpy()`.

### C35. The `#if` guards of ERTS cannot compare two errno names

**Status: fixed upstream** in 5.1.0. Open in 4.0.2 (`libc/errno.h`), with
Erlang/OTP 29.1.1 (`erts/emulator/beam/erl_errno_str.c`).

**Symptom.** The VM gave the atom `errno_N` in place of the name of the
BEAM for 11 to 13 POSIX errors, by host. On Linux, a loop of symbolic
links gave `{error,errno_40}` in place of `{error,eloop}`, and a second
`recv` on a socket gave `errno_114` in place of `ealready`. The other names were
`edeadlk`, `eidrm`, `enobufs`, `enostr`, `enodata`, `enosr`,
`enotempty`, `eopnotsupp`, `etime`, `etimedout`, and `ewouldblock`. The
names of the errors that only one host has, such as `eremoteio` on Linux
and `eauth` on macOS and the BSDs, were also `errno_N`. The differential
test of `wasm_tcp` (`tests/support/tcp_diff.ex`) found it.

**Cause.** In Cosmopolitan 4.0.2, each errno name is a variable, because
its value comes from the host at run time. `libc/errno.h` has
`#define ELOOP ELOOP`, so `#ifdef ELOOP` is true. But in `#if`, the
preprocessor reads the name as 0. `errno_name()` of ERTS has a guard
for each pair of names that can have one value, for example
`#if !defined(ENOENT) || ENOENT != ELOOP`. With Cosmopolitan, each such
guard is `0 != 0`, so it leaves the case out. Then `errno_name()` calls
`errno_name_fallback()`, because Cosmopolitan has no
`strerrorname_np()`. The cases of the fallback for these names are
comments. Cosmopolitan declares most of the names of one host, such as
`ECHRNG` and `EAUTH`, but it has no `#define` for them, so `#ifdef`
leaves them out too.

Also, for a name that a host does not have, Cosmopolitan can give the
value of a near name: `ETIME` is `ETIMEDOUT` (60) on FreeBSD and
OpenBSD, and `ENOSR` is `ENOMSG` (90) on OpenBSD.

**Fix.** In 5.1.0, each errno name is a constant with the number of Linux,
on each system. The libc changes the numbers of the host. Thus the guards of
ERTS work, and the same error has the same name on each system. An error
that only one system has gets the name of the nearest error of Linux: for
example, `EPWROFF` of macOS is `enodev`.

**What stays in BEAM.com.** `libc/errno.h` leaves out 37 numbers that a
Linux kernel can give, such as `EUCLEAN` and `EREMOTEIO`.
`patches/otp/0001-cosmopolitan.patch` defines 36 of them in
`erl_errno_str.c`, and `errno_name_fallback()` then has their names.
`ELIBACC` (79) stays out, because 79 is `EFTYPE` in `libc/errno.h`. A check
of the numbers 1 to 133 gives the names of a native BEAM on Linux for all
others. In CI, `tests/errno_test.exs` checks `eloop` and `ealready`, and
`tests/run.sh` checks `eloop` on each system.

**Possible upstream fix.** The other names of Linux in `libc/errno.h`.

### C36. macOS arm64: a child of fork() faults with all signals blocked

**Status:** 4.0.2 (`libc/proc/fork.c`), seen one time in CI, in 1 of 24
runs of the job "Run on macOS arm64".

**Symptom.** The build of `examples/greeter_ex` did not stop, and the
watchdog of `tests/run.sh` stopped it. A child that `erl_child_setup`
made with `fork()`, for a port program, stayed in the state R for 4
minutes, before its `execve()`. The emulator waited for the port
program. All 687 samples of `sample` were at one address. With the
symbol table of a build of the same commit (`tests/symtab.py`), the
stack was `erl_child_setup_main` → `fork` → `_fork` → `__dll_remove`,
at the store `elem->next->prev = elem->prev` (`str x0, [x2, #8]`).

**Cause.** In the child, `_fork()` takes the thread out of
`_pthread_list` and puts it back as the only thread. The store of
`dll_remove()` faulted: the next element of the list was not a valid
address in the child. `_fork()` blocks all signals (`BLOCK_SIGNALS`),
so the signal of the fault stays pending, and macOS runs the same store
again, with no end. We do not know why the list was wrong.
`erl_child_setup` has one thread, so the list holds one element when
the data is correct. The value of `me` comes from x28, the TLS register
of Cosmopolitan. The trampoline of `cosmo_dltramp()` blocks the signals
during a call of libSystem because x28 is not the TLS there, but the
calls of libSystem in libc (the table `__syslib`: `mmap`, `munmap`,
`clock_gettime`, `sigaction` and others) do not. A signal handler that
runs in such a call reads its TLS from a wrong x28. This is one
possible cause.

**Workaround in BEAM.com.** On macOS arm64, `erl_child_setup` makes its
children with the `fork()` of libSystem, through `cosmo_dltramp()`
(`beam_com_helper_fork()` in `c_src/cosmo/beam_com.c`, and
`patches/otp/0001-cosmopolitan.patch`). `erl_child_setup` has one
thread, so the locks of the `fork()` of Cosmopolitan have no other
holder. The child keeps the list of threads of its parent, and keeps
the signal mask of `erl_child_setup`: a fault in the child then stops
it with a report, and the port gets the exit status. The other systems
use `fork()`. `tests/run.sh` starts 200 port programs, one after the
other, on each system.

**Possible upstream fix.** In `_fork()`: let a synchronous signal (a
fault) stop the child, and block the signals in each call of
`__syslib`, as `cosmo_dltramp()` does.

### C37. closefrom() does nothing on macOS

**Status: fixed upstream** in 5.1.0. Open in 4.0.2
(`libc/calls/closefrom.c`).

**Symptom.** On macOS, each port program got the descriptors of the
emulator that do not have `FD_CLOEXEC`: in CI, `lsof` showed pipes of
the emulator and the `com.apple.netsrc` sockets of libSystem in a child
of `erl_child_setup`. A native BEAM on macOS closes them.

**Cause.** `closefrom()` gives `ENOSYS` on XNU, and closes nothing.
The `configure` of OTP finds `closefrom()` in Cosmopolitan, so
`erl_child_setup` calls `closefrom(4)` and does not check the result.
The native build on macOS has no `closefrom()`, and closes each
descriptor of `/dev/fd`.

**Fix.** The `closefrom()` of 5.1.0 closes each number up to the limit of
the descriptors (`ulimit -n`) on macOS. `erl_child_setup` calls it one
time for each start of the VM. The loop takes 1.4 ms for a limit of
10,240, and 130 ms for 1,048,576 (measured on Linux). `tests/run.sh`
checks that a port program gets only the descriptors 0, 1 and 2, on Linux
and macOS.

### C38. O_NONBLOCK and FD_CLOEXEC are not constants

**Status: fixed upstream** in 5.1.0. Open in 4.0.2.

**Symptom.** glib 2.90.0 does not compile: "expression in static
assertion is not constant" for `G_STATIC_ASSERT (O_NONBLOCK !=
FD_CLOEXEC)` in `glib/glib-unix.c`.

**Cause.** Cosmopolitan 4.0.2 finds the values of `O_NONBLOCK` and of some
other flags at run time, for the OS that runs the file. So they are
variables, not constants.

**Fix.** In 5.1.0, the flags of `open()` and `FD_CLOEXEC` are constants with
the numbers of Linux, on each system.

### C39. MCAST_JOIN_SOURCE_GROUP with no struct group_source_req

**Status:** 4.0.2.

**Symptom.** glib 2.90.0 does not compile: "storage size of
'mc_req_src' isn't known" in `gio/gsocket.c`.

**Cause.** The headers of Cosmopolitan define `MCAST_JOIN_SOURCE_GROUP`
but not `struct group_source_req`. glib uses the struct when the macro
is defined.

**Workaround in BEAM.com.** `patches/libvips/glib-cosmopolitan.patch`:
no source-specific multicast for IPv6 with Cosmopolitan. libvips does
not use it.

**Possible upstream fix.** Add `struct group_source_req` (and `struct
group_req`) to the headers of Cosmopolitan, or remove the macro.

### C40. A program with target_clones never ends

**Status:** 4.0.2, x86_64.

**Symptom.** The `meson setup` of libvips 8.18.7 stops at the check "Has
target_clones attribute". Its test program uses 100% of a CPU, and
never ends.

**Reproducer.** Compile and run with `x86_64-unknown-cosmo-cc`:

```c
static int __attribute__((target_clones("default,avx")))
has_target_clones(void) { return 0; }
int main(void) { int (*func)(void) = has_target_clones; return func(); }
```

**Cause.** Not known. GCC makes an ifunc resolver for a function with
`target_clones`, and the static programs of Cosmopolitan have no
dynamic loader to run it.

**Workaround in BEAM.com.** `scripts/libvips.sh` runs each test program
of meson with a limit of 20 s, so the check fails, and libvips uses no
`target_clones`.

**Possible upstream fix.** A compile error for `target_clones` and
`ifunc` in cosmocc, so that the check fails at once.


### C41. aarch64: the Rust code of Linux uses x18 and x28

**Status:** 4.0.2 and 5.1.0, aarch64. Rust nightly-2026-07-27 and nightly-2026-11-01.

**Symptom.** A staticlib of Rust (std of `aarch64-unknown-linux-musl`)
links with cosmocc, and crashes on Linux and macOS in the unwinding of
a panic.

**Cause.** cosmocc compiles the aarch64 code with `-ffixed-x18
-ffixed-x28`: x28 holds the thread data of Cosmopolitan. The std of Rust
for Linux uses both registers (2830 instructions in a small probe).

**Workaround in BEAM.com.** The aarch64 crate and its std build again
with `RUSTFLAGS="-C target-feature=+reserve-x18,+reserve-x28"` and
`-Zbuild-std=std,panic_unwind`, with a nightly Rust and rust-src
(`build_rust_nif` in `scripts/steps.sh`, `tests/programs/rust_probe`).
Only the C shims of BEAM.com then use x28. Rust warns that this feature
of `-Ctarget-feature` will be removed (rust-lang/rust#116344).

**Possible upstream fix.** A Rust target for Cosmopolitan, or a stable
flag of rustc that reserves a register.

### C42. The std of Rust for musl has the numbers of Linux

**Status:** 4.0.2, and in part 5.1.0, where errno, the signals and the
flags of `open()` have the numbers of Linux on each system.

**Symptom.** A staticlib of Rust (std of `*-unknown-linux-musl`) runs on
Linux x86_64, and fails on the other systems: the clocks, errno, the
flags of `open()` and `mmap()`, and the futex. On Linux aarch64,
`available_parallelism()` crashes.

**Cause.** The std of Rust has the values of Linux in its code.
Cosmopolitan sets many of these values for each system at run time, and its
`syscall()` takes only the numbers of Linux x86_64. Also, the
`pthread_attr_t` of musl has 56 bytes (64 in Cosmopolitan), and the
`struct stat` of musl aarch64 has 128 bytes (144 in Cosmopolitan).

**Workaround in BEAM.com.** `c_src/rust/cosmo_rust.c` translates the
calls: the clocks, the futex (to `cosmo_futex_wait()` and
`cosmo_futex_wake()`), `getrandom`, `pthread_attr_*` (a box with a
pointer), `open`, `openat`, `mmap`, `getauxval`, and the `stat` family.
Each other system call gives `ENOSYS`, and the std then takes its
fallback. `objcopy --redefine-sym` gives these calls their `beam_rs_`
names in the archive of the crate.

**Possible upstream fix.** A Rust target for Cosmopolitan, with the
constants of its libc.

### C43. The unwinder stops at 4 bytes of zero in `.eh_frame`

**Status:** 4.0.2.

**Symptom.** A panic of Rust in the object of `ld -r` of a crate stops
the program: "failed to initiate panic, error 5" (`_URC_END_OF_STACK`).
The same archive, linked into the program with no `ld -r`, unwinds.

**Cause.** The unwinder of Cosmopolitan reads `.eh_frame` from
`__eh_frame_start` to `__eh_frame_end`, one entry after the other, and
stops at an entry of length 0. The program has no `.eh_frame_hdr`. The
`.eh_frame` of the object from LLVM can have a size of 4 modulo 8. The
link of the program then puts 4 bytes of zero before the next `.eh_frame`
(alignment 8), and the unwinder finds no entry after them.

Also, `ld -r --gc-sections` makes `.eh_frame` smaller and keeps all the
relocations of `.rela.eh_frame`, so the FDEs that stay are wrong (GNU ld
of cosmocc 4.0.2). rust-lld gives the same result for the panic.

**Workaround in BEAM.com.** `scripts/rust_link.sh` uses `ld -r` with
no `--gc-sections`, and the crate builds with LTO, which removes the code
that it does not use. When the size of `.eh_frame` is 4 modulo 8, the
link script `c_src/rust/eh_frame_pad.ld` adds an unused CIE of 20 bytes
at its end. (ld removes an unused CIE of an input file, so the script
writes the CIE as data.) `tests/programs/rust_probe` checks a panic.

**Possible upstream fix.** An unwinder that skips an entry of length 0
before `__eh_frame_end`, or an `.eh_frame_hdr` in the program.

### C44. x86_64: code with `-fstack-protector` crashes on macOS and Windows

**Status:** 4.0.2.

**Symptom.** `libpdfium.a`, compiled by `x86_64-unknown-cosmo-c++` with
`-fstack-protector` and linked into beam.com, works on Linux. On macOS
x86_64 and on Windows, the program stops with SIGSEGV at the start of the
first protected function (`FT_Set_Default_Properties+18`, from
`FPDF_InitLibrary`).

**Probable cause.** GCC reads the guard at `%fs:0x28`. Cosmopolitan keeps
its TLS in `%gs` on these systems (see W1), so the read of `%fs` is not
valid there. We did not check which reads of `%fs` the start code of
Cosmopolitan rewrites.

**Workaround in BEAM.com.** `-fno-stack-protector` for both CPUs in
`patches/pdfium/toolchain.gn`. `tests/programs/ex_pdfium_check` passes on
the five systems of CI.

**Possible upstream fix.** A canary that cosmocc gives in the same place
on each system, or a warning from cosmocc for `-fstack-protector*`.

### C45. Thread stacks with `MAP_GROWSDOWN` fail under Rosetta

**Status:** 4.0.2. sntran/cosmopolitan 4.0.2-patched.8 fixes three faults
of `slackmap()` (C45 of its `PATCHES.md`, sntran/tailwind.com issue 49).
BEAM.com keeps the workaround below.

**Symptom.** In a Linux container of Apple `container run --arch amd64`
(Rosetta), an x86_64 ELF file of `--target x86_64-linux` stops with
SIGSEGV (`SEGV_MAPERR`) at the start. The fault moves with the flags: in
`aoff_get_free_block` of ERTS, in `__mspace_malloc` with `+Meamin`, and
in `__get_symbol` with `--strace`. Each address is near the stacks of
the threads (issue 149).

**Cause.** On Linux, `slackmap()` in `libc/intrin/stack.c` makes the
stack of each new thread. It selects an address below the other maps,
puts a guard page there with `MAP_FIXED_NOREPLACE`, and puts the top page
of the stack above it with `MAP_GROWSDOWN`. The kernel then grows the
stack down. Under Rosetta, the `mmap()` calls of the guard page give
`EEXIST` over about 4.4 MB, and the program faults in memory near these
stacks. Cosmopolitan does not use `slackmap()` under QEMU user mode
(`IsQemuUser()`), or when a thread stack is larger than the soft
`RLIMIT_STACK`. With `ulimit -s 64`, the same file runs under Rosetta,
with the JIT.

**Workaround in BEAM.com.** `c_src/cosmo/beam_com.c` defines
`IsQemuUser()`, which gives 1. The linker then does not take the one of
Cosmopolitan, so each thread stack is a plain `mmap()` with a guard page
(`mprotect()`), on each system. Cosmopolitan uses the same path when
`cosmo_dlopen()` is linked. Cosmopolitan calls `IsQemuUser()` only there
and in its check of memory leaks. `tests/run.sh` checks that a start on
Linux has no `MAP_GROWSDOWN`.

**Possible upstream fix.** A check for Rosetta next to the check for
QEMU, or an option to turn off `slackmap()`.

### C46. The default stack of a thread is 80 KB

**Status:** 4.0.2.

**Symptom.** In a beam.com with the NIF of vix, the AVIF save of libvips
stops with SIGSEGV in a thread "libvips worker", at an AVX2 store to the
stack.

**Cause.** `pthread_attr_init()` gives a stack of 80 KB
(`GetStackSize()`), and `pthread_create()` uses it for a thread with no
attributes. glibc gives 8 MB, and the C runtime of Windows gives 1 MB.
glib makes the workers of libvips with the default size, and the AV1
encoder of aom needs more. A small program with a buffer of 500 KB on
the stack of a thread stops in the same way.

**Workaround in BEAM.com.** `c_src/cosmo/beam_com.c` defines
`pthread_attr_init()` with a stack of 1 MB. The linker then does not take
the one of Cosmopolitan (it is alone in its object file), so each thread
that does not set its stack size gets 1 MB. The threads of ERTS and of
Rust set their own sizes.

**Possible upstream fix.** A larger default, or a default from
`RLIMIT_STACK`, as glibc does.

### C47. pledge() "inet" refuses the buffer options of a socket

**Status:** fixed in sntran/cosmopolitan 4.0.2-patched.1. Open in 4.0.2. The branch master of 2026-11-02 has the same lists.

**Symptom.** In a sandbox with the network (`--allow-net`, or
`BEAM_COM_ALLOW=net`), `inet:getopts/2` gives no `sndbuf`, `recbuf`,
`nodelay` or `linger` for a TCP socket, and `inet:setopts/2` of
`sndbuf`, `recbuf` and `linger` has no effect. Both calls give `ok`,
because inet leaves out an option that the system refuses. Postgrex and
Mint read `sndbuf` and `recbuf` after each connect, so they cannot
connect (issue 157).

**Cause.** On Linux, the promise "inet" of `pledge()` allows
`setsockopt()` and `getsockopt()` only for a list of options
(`AllowSetsockoptRestrict()` and `AllowGetsockoptRestrict()` of
`libc/calls/pledge-linux.c`). `SO_SNDBUF`, `SO_RCVBUF` and `SO_LINGER`
are in neither list, and `TCP_NODELAY` is not in the list of
`getsockopt()`. A refused call gives `EPERM` with
`PLEDGE_PENALTY_RETURN_EPERM`. The `pledge()` of OpenBSD allows all the
options of `SOL_SOCKET` except `SO_RTABLE` with "inet", and `TCP_NODELAY`
of `IPPROTO_TCP`.

**Fix in sntran/cosmopolitan.** The commit "pledge: "inet" allows the
buffer options of a socket on Linux" adds one BPF fragment after each of
the two fragments of upstream:

- `setsockopt()`: `SO_SNDBUF`, `SO_RCVBUF` and `SO_LINGER` of
  `SOL_SOCKET`.
- `getsockopt()`: the same three options, and `TCP_NODELAY` of
  `SOL_TCP`.

`tests/run.sh` checks the
options with `sandbox_check sockopts`, and checks with
`sandbox_check rawopt` that the sandbox still refuses another option
(`TCP_CONGESTION`).

**Possible upstream fix.** Add these options to the two lists.
### C48. aarch64: seccomp() makes the system call sendmsg

**Status:** 4.0.2.

**Symptom.** On Linux aarch64, `seccomp(SECCOMP_SET_MODE_FILTER, flags,
prog)` does not install a filter. It gives the result of
`sendmsg(operation, flags, prog)`.

**Cause.** The aarch64 branch of `libc/calls/seccomp.c` puts 211 in x8.
211 is `sendmsg` on aarch64. The number of `seccomp` there is 277 (on
x86_64 it is 317).

**Workaround in BEAM.com.** `c_src/cosmo/beam_com_net.c` makes the
system calls of the supervisor of `--allow-net` itself (`netd_sys()`),
with the numbers of each CPU.

**Possible upstream fix.** `"i"(277)` in the aarch64 branch.

### C49. x86_64: the APE loader has a code segment that cannot be read

**Status:** fixed in sntran/cosmopolitan 4.0.2-patched.1. Open in 4.0.2.

**Symptom.** In a Linux container of Apple `container --arch amd64`
(Rosetta), an APE file stops with SIGSEGV before the program starts. The
shell part of the file writes the APE loader to `~/.ape-1.10` and
starts it, and the loader crashes, also with no argument (issue 149).

**Cause.** The first `PT_LOAD` segment of `bin/ape-x86_64.elf` (the
code of the loader) has `PF_X` with no `PF_R`. The kernel of x86_64
lets a program read such a page all the same. Rosetta for Linux runs on
arm64, which has pages that can be executed but not read, and it must
read the x86_64 code to translate it. The segments of `ape-aarch64.elf`
and of the programs have `PF_R`.

**Fix in sntran/cosmopolitan.** The commit "ape: make the code of the
x86_64 loader readable" gives the code segment `PF_R` and `PF_X` in
`ape/loader.lds`. apelink puts this loader in each APE file.
`step_test` checks the loader in `beam.com`. A loader that an older file
wrote to `~/.ape-1.10` stays there: remove it once.

**Possible upstream fix.** `PF_R | PF_X` for the code segment in the
linker script of the loader (`ape/loader.lds`).

### C50. unveil() of Linux does not control the removal of files

**Status:** fixed in sntran/cosmopolitan 4.0.2-patched.1. Open in 4.0.2.

**Symptom.** In each sandbox on Linux, also with `--allow-read` only, the
program can delete each file and each empty directory that its user can
delete: `file:delete/1` and `file:del_dir/1` give `ok` outside the paths
of the rules. A rename from outside the rules gives `exdev`, not
`eacces`. `tests/sandbox_claims.txt` found it.

**Cause.** `unveil()` of `libc/calls/unveil.c` makes a ruleset of
Landlock that handles only the rights of `UNVEIL_READ`, `UNVEIL_WRITE`,
`UNVEIL_EXEC` and `UNVEIL_CREATE`. These have no
`LANDLOCK_ACCESS_FS_REMOVE_FILE` and no `LANDLOCK_ACCESS_FS_REMOVE_DIR`,
so Landlock does not control `unlink()` and `rmdir()`. On OpenBSD, the
permission "c" of `unveil()` allows both the creation and the removal of
files.

**Fix in sntran/cosmopolitan.** The commit "unveil: "c" controls the
removal of files on Linux" adds the two rights of removal to
`UNVEIL_CREATE`. The paths of `--allow-write` have "c", so the program
can remove a file there, and nowhere else.

**Possible upstream fix.** Add `LANDLOCK_ACCESS_FS_REMOVE_FILE` and
`LANDLOCK_ACCESS_FS_REMOVE_DIR` to `UNVEIL_CREATE`.

### C51. macOS arm64: the APE loader maps the program over regions of malloc

**Status:** fixed in sntran/cosmopolitan 4.0.2-patched.1. Open in 4.0.2, APE loader 1.10 (`ape/ape-m1.c`), macOS 26.6.2
(25G83).

**Symptom.** About 1 start in 300 to 1 in 600 of a program with a
sandbox hangs before ERTS starts, with the CPU in use (`R<` in `ps`)
(issue 177). The stack is not always the same. In some hangs the thread
spins in the `+initialize` of a class of libobjc, under the first
`os_log()` of `sandbox_init()`. In others, `malloc()` of Cosmopolitan
jumps to address 0 (`EXC_BAD_ACCESS`, `pc = 0`), and the fault comes
again for ever. A start with no sandbox did not hang in 600 starts.

**Cause.** In a hang, the data of the program at the end of `.bss` are
zero: `__dlmalloc` and the other pointers of `dlmalloc.o`, `g_heaps`,
`mparams`, `__foreign`, and the TLS block that `x28` points to. Two pages
of 16 KB are zero, and they hold data a short time before. `vmmap` gives
the cause:

```
VM_ALLOCATE                 800000000-800800000  r-x/rwx
MALLOC_SMALL (empty)        800800000-800c00000  rw-/rwx  DefaultMallocZone
MALLOC_SMALL                800c00000-801000000  rw-/rwx  DefaultMallocZone
```

The malloc zone of libSystem has regions at the fixed addresses of the
data and of the `.bss` of the program (`0x800800000` and up). The APE
loader is a program of libSystem, so its `malloc()` can make these
regions before the loader maps the program. `Spawn()` of `ape-m1.c` then
maps each segment with `MAP_FIXED`, which replaces the region. libSystem
still gives out blocks of the region, so a later call of libSystem from
the program (`cosmo_dlopen()`, `sandbox_init()`, `os_log()`) gets memory
in the program, and `calloc()` or a free writes over its data. A probe
of the range at the start of `main()` of the loader found it in use in
about 7 starts of 10.

**Fix in sntran/cosmopolitan.** The commit "ape-m1: check that the fixed
addresses of a program are free" changes `ape/ape-m1.c`, which is
`bin/ape-m1.c` of cosmocc. The loader:

1. reserves `0x800000000`-`0x801000000` with `PROT_NONE` at the start of
   `main()`, when the range is free;
2. before it maps a program with fixed addresses, removes the
   reservation, and maps each range of a `PT_LOAD` segment without
   `MAP_FIXED`: macOS gives back the hint only when the range is free;
3. when a range is in use, starts itself again with `execve()`
   (`APE_LOADER_TRIES` counts the tries, at most 64).

On the runner `macos-latest`, 3,000 sandboxed starts with this loader
gave no hang and no failure. The old loader gave 4 hangs in 2,655
starts in the same test. A new start costs about 4 ms. The longest
series was 22 new starts.

Caution: the shell header compiles the loader only when
`$TMPDIR/.ape-1.10` (or `~/.ape-1.10`) does not exist. A Mac keeps the
loader of an older APE file there until a person removes it.

**Possible upstream fix.** The loader must not map over a mapping that
is there: a check of each range, or a base address of the programs
outside the ranges of the malloc of macOS. A reproducer: a loop of
starts of an APE program that calls `sandbox_init()` of libSystem, and
`vmmap` of a process that hangs.

### C52. /zip maps the file one time, and a change in place stops the program

**Status:** 4.0.2 (`libc/runtime/zipos-*.c`), Linux x86_64. Not a bug
of the design: the zip file system reads its own file one time.

**Symptom.** A running program does not see a new entry that `zip` puts
into its file: `zip` writes a new file and renames it, and `/zip` still
reads the old file. When a tool writes into the same file (Python
`zipfile` with mode `a`), the next `file:list_dir("/zip")` of the
program stops it with `SIGSEGV` in `readdir_zipos`.

```sh
cp beam.com t.com
./t.com -noshell -eval 'timer:sleep(3000), io:format("~p~n", [file:list_dir("/zip")]), halt().' &
sleep 1
python3 -c 'import zipfile; z = zipfile.ZipFile("t.com", "a"); z.writestr("x.txt", "x"); z.close()'
```

**Cause.** The first use of `/zip` maps the file of the program and
reads its central directory one time. The map stays for the life of
the process, and a write into the file changes the bytes under it.

**Workaround in BEAM.com.** The process `beam_com_reload`
(`src/beam_com_reload`) watches the path of the file. When a new file is
in its place, it reads that file as a plain file, and loads each changed
module. For new files of `priv/`, it copies the application to the cache
directory and moves its code path there (`PROGRAMS.md`, "New code in a
running program"). The docs tell people to write a new file and rename
it, never to write into the file.

**Possible upstream fix.** A check of the path of the program (inode
and size) at an open of `/zip`, as `OpenZip()` of redbean
(`tool/net/redbean.c`) does at a reload: a new map for the new file,
and the old map stays for the files that are open.

### C53. bind() refuses a Unix socket with a short path

**Status:** fixed in sntran/cosmopolitan 5.1.0-patched.1 ("Support short
unix socket addresses"). Open in 4.0.2 and 5.1.0 (`libc/sock/bind.c`).

**Symptom.** `gen_tcp:listen(0, [{ifaddr, {local, "/tmp/a.sock"}}])`
gives `{error, einval}`. The same call with a path of 14 bytes or more
works, and `gen_tcp:connect({local, Path}, 0, [])` works with each path.

**Cause.** `bind()` accepts an address only when its size is at least
`sizeof(struct sockaddr_in)` (16 bytes). For `AF_UNIX`, `inet_drv` of
OTP gives `offsetof(struct sockaddr_un, sun_path)` plus the length of
the path, as POSIX permits. Thus a path of 13 bytes or fewer gives
`EINVAL`. `connect()` has no such check.

```c
#include <sys/socket.h>
#include <sys/un.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
int main(void) {
  struct sockaddr_un a = {AF_UNIX};
  strcpy(a.sun_path, "/tmp/c53");
  int fd = socket(AF_UNIX, SOCK_STREAM, 0);
  int rc = bind(fd, (void *)&a, offsetof(struct sockaddr_un, sun_path) + 9);
  printf("%d\n", rc);  /* -1 (EINVAL); 0 on glibc */
}
```

`tests/cosmo/net_check.c` and `tests/run.sh` check short paths. Before,
the wrap of `bind()` gave the libc a longer copy of the address.

### C54. symlink() on Windows reads a relative target from the working directory

**Status: fixed upstream** in 5.1.0. Open in 4.0.2
(`libc/calls/symlinkat-nt.c`). Seen on Windows Server 2025 (x86_64).

**Symptom.** `mix release` of a Phoenix app on Windows makes a release
with no `priv` of the app, so the server gives 404 for each static
file. `File.exists?("_build/prod/lib/hello/priv")` gives `false`, and
`stat()` of the link gives `EACCES`. `dir` shows the link as
`<SYMLINK>`, not `<SYMLINKD>`.

**Cause.** Windows has two kinds of symbolic links: a link to a file and
a link to a directory. A link to a file that points to a directory
gives "access denied" when a program opens it. `sys_symlinkat_nt()`
makes a link to a directory only when `GetFileAttributes()` of the
target gives a directory. For a relative target, it calls
`GetFileAttributes()` with the target as it is, so Windows reads it
from the working directory, not from the directory of the link. Mix
makes `_build/prod/lib/APP/priv` with the target `../../../../priv`
from the directory of the project.

```c
#include <stdio.h>
#include <sys/stat.h>
#include <unistd.h>
int main(void) {
  struct stat st;
  mkdir("t", 0700); mkdir("t/priv", 0700); mkdir("t/lib", 0700);
  symlink("../priv", "t/lib/priv");
  printf("%d\n", stat("t/lib/priv", &st));  /* -1 on Windows; 0 on Linux */
}
```

**Fix.** `sys_symlinkat_nt()` of 5.1.0 reads a relative target from the
directory of the link. `tests/programs/file_names_check.erl` checks it.
Before, the wrap of `symlink()` in BEAM.com added a `/` to such a target.

### C55. The path functions change the name of a named pipe

**Status:** HEAD (`libc/calls/mkntpath.c`). Seen on Windows Server 2025
(x86_64).

**Symptom.** `open("\\\\.\\pipe\\openssh-ssh-agent", O_RDWR)` gives
`ENOENT`, also with the form `//./pipe/openssh-ssh-agent`, while the
agent of Windows OpenSSH runs. `file:open/2` of Erlang gives
`{error, enoent}`.

**Cause.** `__mkntpath2()` gives the path to `__normntpath()`, which
removes each `.` part ("/./"). Thus `\\.\pipe\NAME` becomes
`\\pipe\NAME`, and `CreateFile()` gets a UNC path of a server named
`pipe`. The form `\\?\pipe\NAME` is not a pipe.

**Workaround in BEAM.com.** The git client starts the helper program
`ssh_agent_bridge` (`c_src/cosmo/beam_com_agent.c`). It opens the pipe
with `CreateFile()` of Windows, and copies the messages of the agent
between the pipe and its standard I/O.

**Possible upstream fix.** In `__mkntpath2()`, keep a path that starts
with `\\.\` or `//./` (a device path of Win32) as it is, as the code
already does for `\\?\`.

### C56. fexecve() of an ELF file with FD_CLOEXEC fails with ENOEXEC

**Status: fixed upstream** in 5.1.0. Open in 4.0.2
(`libc/proc/fexecve.c`), Linux x86_64.

**Symptom.** `fexecve()` of a memfd with `MFD_CLOEXEC` that holds an
ELF program gives `ENOEXEC`. Without `MFD_CLOEXEC`, and with glibc, the
program runs.

```c
#define _GNU_SOURCE
#include <fcntl.h>
#include <stdio.h>
#include <sys/mman.h>
#include <unistd.h>
int main(void) {
  char *argv[] = {"echo", "ok", NULL}, *envp[] = {NULL}, buf[65536];
  int in = open("/bin/echo", O_RDONLY), fd = memfd_create("t", MFD_CLOEXEC);
  ssize_t n;
  while ((n = read(in, buf, sizeof(buf))) > 0)
    write(fd, buf, n);
  fexecve(fd, argv, envp);
  perror("fexecve"); /* "Exec format error"; glibc prints "ok" */
}
```

**Cause.** For a descriptor with `FD_CLOEXEC`, `fexecve()` reads the
first bytes with `IsApeLoadable()`, which gives true for an ELF file too.
So it does not start `/proc/self/fd/N`: it copies the file to a new
memfd and converts it with `ape_to_elf()`, which finds no APE header
and fails with `ENOEXEC`. `strace` shows `memfd_create("fd_to_mem_fd")`
and no `execve()`.

**Workaround in BEAM.com.** A program of the zip runs from a memfd
(`zip_exec()` of `c_src/cosmo/beam_com.c`): beam.com calls the execve
system call of `/proc/self/fd/N` itself (`__sys_execve()`), with the
memfd still `FD_CLOEXEC`, so the program does not get the descriptor.

**Possible upstream fix.** Copy to a memfd only for an APE file (the
magic `MZqFpD='` or `jartsr='`), and call `fexecve_impl()` for an ELF
file.

### C57. macOS 27 arm64: no hint below 0x7000000000, and the program is in the shared region

**Status:** fixed in sntran/cosmopolitan 4.0.2-patched.1. Open in 4.0.2, APE loader 1.10 (`ape/ape-m1.c`), macOS 27.0.1
(26A434), the runner `xcode-27` of GitHub.

**Symptom.** The patched APE loader of C51 stops with "the fixed
addresses of the program are in use" after 64 starts. A program with an
older loader starts, but `load_nif/2` of a native NIF object fails with
"no free memory near the program" (sntran/tailwind.com#27).

**Cause.** macOS 27 reserves the address space of the shared region
from its end (about `0x33b0dc000`) to `0xfc0000000`: one entry in the
submap of the shared region, with no access (`---/---`) and no tag.
`vmmap` does not show it. A guard follows, from `0xfc0000000` to
`0x7000000000`. The fixed addresses of a program (`0x800000000`) and
all memory within 4 GB of them are in the reservation. A probe on the
runner gave:

| Call at `0x800000000` | Result |
|---|---|
| `mmap()` with a hint, also with `MAP_JIT` | `0x7000000000` |
| `mmap()` with `MAP_FIXED` | `0x800000000` |
| `mmap()` with `MAP_FIXED` and `MAP_JIT` | `EINVAL` |
| `mach_vm_allocate()` with `VM_FLAGS_FIXED` | `KERN_NO_SPACE` |
| `mmap()` with `MAP_FIXED` in the guard (`0x1000000000`) | `EACCES` |

So a hint never works below `0x7000000000`, also for free memory, and
`MAP_FIXED_NOREPLACE` of Cosmopolitan (a hint on XNU) fails there.
`MAP_FIXED` replaces the reservation in the process, and the kernel
puts no other mapping in it.

**Fix in sntran/cosmopolitan, and workaround in BEAM.com.**

1. The commit of C51 in sntran/cosmopolitan: when the hint for a range of the
   program fails, `RangeUsable()` checks the range with
   `mach_vm_region_recurse()`. Each part of the range must be free, or
   must be in a submap with no access and no tag. Then `MAP_FIXED` maps
   it. Else the loader starts again, as for C51.
2. `c_src/cosmo/beam_com_nif.c`: `map_at()` does the same check
   through `cosmo_dlsym()` of libSystem. `MAP_JIT` cannot go near the
   program, so the code of such a module is plain memory, and
   `mprotect()` makes it executable after the relocations.

`tests/cosmo/nif_load_check.c` passes on the runner `xcode-27` with
this loader. Caution: a Mac that ran an older APE file keeps the old
loader in `$TMPDIR/.ape-1.10` or `~/.ape-1.10` (C51). Remove it once on
macOS 27.

**Possible upstream fix.** A check of the ranges in the loader and in
`mmap()` of Cosmopolitan for `MAP_FIXED_NOREPLACE` on XNU, or a base
address of the programs above `0x7000000000`.

### C58. Windows on ARM64: the aarch64 half has no Windows layer

**Status:** fixed in sntran/cosmopolitan 4.0.2-patched.1. Open in 4.0.2, Windows 11 on ARM64 (the runner `windows-11-arm`
of GitHub).

**Symptom.** An APE file on Windows on ARM64 always runs its x86_64
half, under the x64 emulation of Windows. The aarch64 half, and the
aarch64 JIT of BEAM.com, never run there.

**Cause.** There are three causes:

1. Windows starts an APE file as a PE file, and the PE header of an APE
   file names only x86_64 code. No loader for Windows on ARM64 exists
   (`ape-m1.c` is the loader for macOS on ARM64).
2. `SUPPORT_VECTOR` of aarch64 has no `_HOSTWINDOWS` (`libc/dce.h`).
   The Windows code of the libc is x86_64 code, in three forms:
   `#ifdef __x86_64__` in about 50 C files, the import table of a PE
   file (`.idata`, 675 stubs of `libc/nt`), and assembly files.
3. The start code, the signals, the threads and `fork()` of Windows
   use the registers and the context record of x86_64.

**Fix in sntran/cosmopolitan, and its use in BEAM.com.** A loader, and
a libc with a Windows layer for aarch64. The x86_64 half does not
change.

1. `ape/ape-arm64.c` of sntran/cosmopolitan is the loader
   `bin/ape-arm64.exe` of cosmocc, a
   native program of Windows on ARM64 with no C library. It maps the
   aarch64 ELF half at its fixed addresses and starts it. The program
   gets a pointer to `LoadLibraryA()` and `GetProcAddress()` in `x15`,
   and the number 4 (`_HOSTWINDOWS`) in `x3`. The loader has no
   high-entropy ASLR (`/highentropyva:no`; ARM64 refuses
   `/dynamicbase:no`). With high entropy, Windows put the stacks and the
   heaps of the new process at random addresses up to about 3 TiB, and
   1 start in 4000 found a block at 32 GiB, the address of the aarch64
   half ("cannot map the image", error 487). Without it, the highest of
   these blocks was below 2 GiB in each of 4000 starts of a test
   program.
2. The commit "Windows on ARM64: a Windows layer for the aarch64 libc"
   of sntran/cosmopolitan (about 80 files, and 735 files that
   `libc/nt/codegen.sh` and `libc/sysv/gen.sh` make) changes the libc
   of aarch64:
   - Each function of Windows is a slot that the start code fills with
     `GetProcAddress()`. A stub jumps through its slot
     (`adrp`, `ldr`, `br`).
   - `cosmo()` moves the program to its own stack and does the work of
     `WinMain()`: the arguments, the environment and the standard
     handles.
   - A signal handler returns with `NtContinue()` and the full context
     record of ARM64. A thread starts with `CreateThread()` and the
     thread pointer in `x28`.
   - Windows checks the stack pointer against the limits of the TEB.
     The start code and each new thread set wide limits, because a
     signal handler can run on an alternate stack.
   - `fork()` starts the loader again with the variable `_APE_FORK`,
     and the parent writes its memory into the child.
   - `posix_spawn()` and `execve()` start an APE file with an aarch64
     half through the loader of the current process.
   - `__clear_cache()` calls `NtFlushInstructionCache()`. A read of
     `ctr_el0` is an illegal instruction in a process of Windows.
   - The entry of the System V calls (`systemfive()`) gives `ENOSYS` on
     Windows, as `__systemfive` of x86_64 does, and `sched_yield()`
     calls `SleepEx()`. An `svc` instruction on Windows is a system call
     of the NT kernel, with other numbers. Without this change,
     `chown()` gave `ENOENT` or `ENOTDIR`, and OTP calls `chown()`
     before each change of a mode or of a time of a file.
   - The constructor of `libc/intrin/armlse.c` asks
     `IsProcessorFeaturePresent()` (feature 34,
     `PF_ARM_V81_ATOMIC_INSTRUCTIONS_AVAILABLE`) for the LSE atomic
     instructions. Windows gives no auxiliary vector, so `AT_HWCAP` is
     0 there, and each atomic operation used the exclusive loop
     (`ldaxr` and `stxr`) of `libc/intrin/aarch64/atomics.S`.
   - The exclusive loop of each acquire operation (`_acq` and
     `_acq_rel`) ends with `dmb ish`. Without the barrier, a later load
     can occur before the store of the loop. The scheduler of ERTS sets
     its sleep flag with an acquire compare-and-swap, and then reads
     its work flags. The thread that adds work writes the work flags,
     and then reads the sleep flag. When both reads see the old value,
     the scheduler sleeps with work, and the VM can stop. About 1 start
     of `beam.com` in 100 stopped this way on some runners. In the
     store buffer test of `hello.c`, the loop with no barrier gave
     this result in 2 % to 4 % of the rounds. With LSE, and with the
     barrier, it gave none in 2,000,000 rounds. On other systems, a
     CPU with no LSE (for example the Cortex-A72) also uses the loop.
3. `patches/otp/0002-jit.patch`: the JIT uses fixed cache line sizes
   and `__clear_cache()` on Windows, as on macOS, for the same reason.
4. The workflow of sntran/cosmopolitan builds cosmocc with this libc,
   in each mode of `tool/cosmocc/package.sh`, and adds
   the loader as `bin/ape-arm64.exe`.
5. `beam.com` holds the loader at `/zip/bin/ape-arm64.exe`. The x86_64
   half asks `IsWow64Process2()` for the machine. On ARM64 it writes
   the loader to the cache and starts it with its own file
   (`win_arm64_start()` in `c_src/cosmo/beam_com.c`).

The checks: `tests/programs/win_arm64/hello.c` (20 checks of the libc)
and `tests/programs/win_arm64/vm.erl` (13 checks of the VM). CI runs
them, and all of `tests/run.ps1`, on `windows-11-arm`.

**Possible upstream fix.** `_HOSTWINDOWS` in the support vector of
aarch64, with a loader as `ape-m1.c`, or an ARM64 PE header that
Windows on ARM64 selects. The patch shows the parts that need a change.

### C59. Windows: select() sees a pipe up to 10 ms late when the set has sockets

**Status:** 4.0.2 and 5.1.0 (`libc/calls/poll-nt.c`), Windows on x86_64
and on ARM64. With 5.1.0, the file below gives a mean of 30 ms.

**Symptom.** On Windows, a download with `httpc` got about 0.6 MB/s. A
ping-pong of one byte over loopback TCP in the mode `{active, once}`
took 13 to 15 ms for each round trip (Linux: 0.05 ms). This C file
measures the time from a `write()` to the return of `select()`, with a
listening socket in the set:

```c
#include <arpa/inet.h>
#include <netinet/in.h>
#include <pthread.h>
#include <stdio.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>
static int p[2];
static double sent;
static double ms(void) {
  struct timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return t.tv_sec * 1e3 + t.tv_nsec / 1e6;
}
static void *writer(void *arg) {
  usleep(2000);
  sent = ms();
  write(p[1], "x", 1);
  return 0;
}
int main(void) {
  struct sockaddr_in a = {.sin_family = AF_INET};
  int s = socket(AF_INET, SOCK_STREAM, 0), i;
  double total = 0;
  char c;
  a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  bind(s, (struct sockaddr *)&a, sizeof(a));
  listen(s, 1);
  pipe(p);
  for (i = 0; i < 100; i++) {
    pthread_t t;
    fd_set r;
    pthread_create(&t, 0, writer, 0);
    FD_ZERO(&r);
    FD_SET(p[0], &r);
    FD_SET(s, &r);
    select((p[0] > s ? p[0] : s) + 1, &r, 0, 0, 0);
    total += ms() - sent;
    read(p[0], &c, 1);
    pthread_join(t, 0);
  }
  printf("%.3f ms late\n", total / 100); /* Windows: 10 to 15; Linux: 0.08 */
}
```

**Cause.** On Windows, `select()` uses `poll()`
(`libc/calls/poll-nt.c`). Its loop checks each pipe with
`PeekNamedPipe()`, and then waits in `WSAPoll()` for the sockets, for
at most `POLL_INTERVAL_MS` (10 ms,
`libc/calls/syscall_support-nt.internal.h`). A write to a pipe does
not stop `WSAPoll()`, so `poll()` sees the pipe only at the next turn
of the loop. ERTS has no `poll()` with Cosmopolitan (C3), so its poll
thread uses `select()`, with a pipe that wakes it when its set changes
(`create_wakeup_pipe()` of `erts/emulator/sys/common/erl_poll.c`). In
the mode `{active, once}`, each read arms the socket again, and that
change of the set waited up to 10 ms. `socketpair()` is not a fix,
because on Windows it gives named pipes (C16).

**Workaround in BEAM.com.** On Windows, the wake-up of the poll thread
is a TCP connection on `127.0.0.1` in place of a pipe
(`patches/otp/0007-windows-wakeup.patch`, `beam_com_wakeup_pair()` of
`c_src/cosmo/beam_com_net.c`). Both sockets go into `WSAPoll()`, so a
wake-up stops the wait at once. The pair uses the real `socket()`,
`bind()` and `connect()`, not the wraps of `--allow-net`, because it
is not a network connection of the program. The accepted socket must
be the socket of the `connect()`: another program can connect to the
port first. When the pair fails, the pipe stays. The libc calls
`WSACleanup()` in a handler of `atexit()` (`libc/sock/kntwsadata.c`),
while the poll thread still waits on the pair. Its read then gave
`ENETDOWN`, and ERTS stopped with "Failed to read on wakeup pipe" (one
run aborted). Winsock counts the calls of `WSAStartup()`, so the pair
calls it one more time, and Winsock stays until the end of the
process. `tests/run.ps1` and `tests/run.sh` fail each check whose
output has this message.

On the Windows runners of CI, the round trip of the ping-pong now takes
0.1 to 0.4 ms. A download of 129 MB with `httpc` took 212 s
(0.6 MB/s), and now takes about 2 s (50 to 70 MB/s), on x86_64 and on
ARM64. `tests/programs/poll_check.erl` (in `tests/run.ps1` and
`tests/run.sh`) fails when a round trip takes 2 ms or more.

**Possible upstream fix.** Wait for the pipes and the sockets at the
same time, for example with `WSAEventSelect()` for the sockets and one
`WaitForMultipleObjects()` for their events and the handles of the
pipes.

### C60. Windows: send() on a non-blocking socket blocks

**Status:** 4.0.2 and 5.1.0 (`libc/sock/send-nt.c`,
`libc/sock/sendto-nt.c`), Windows on x86_64 and on ARM64.

**Symptom.** On Windows, a transfer of 64 MB over loopback TCP between
two processes of one VM got about 1.1 MB/s, and in some runs it did not
end. In one run, a `receive ... after` of 120 s in the receiver did not
end either.

**Cause.** `sys_send_nt()` calls `__winsock_block()` with `nonblock`
false, also for a socket with `O_NONBLOCK`. A comment in
`libc/sock/winsockblock.c` gives the reason: `CancelIoEx()` of a send
can make `WSAGetOverlappedResult()` report an error for a send that
completed. `writev()` of a socket calls `sys_send_nt()`
(`libc/calls/writev-nt.c`). Thus a send of ERTS (`writev()` in
`inet_drv.c`) waits until the peer reads, and the scheduler thread that
runs the port waits with it. When the reader is in the same VM, its
port task or its timer can be on that scheduler.

Also a server that sends a large response to a slow client held a
scheduler for the time of the send. A download sends little data, so it
did not have this problem (see C59).

**Workaround in BEAM.com.** `c_src/cosmo/beam_com_sock.c`. For a socket
with `O_NONBLOCK`, the wraps of `send()`, `write()`, `writev()`, and
`sendto()` and `sendmsg()` with no address call `beam_com_sock_send()`.
It puts the socket in the non-blocking mode of Winsock
(`ioctlsocket(FIONBIO)`), and calls `WSASend()` with no `OVERLAPPED`.
Such a call never waits: it sends the bytes that fit and gives their
exact count, or it fails with `WSAEWOULDBLOCK` (`EAGAIN`). The libc
already puts each socket of `connect()` and `accept()` in this mode
(`libc/sock/connect-nt.c`, `accept-nt.c`), and its overlapped calls
(`recv()`) still wait as before. A send to an address (UDP) stays with
the libc. On the Windows runners of CI, `tests/cosmo/sock_check.c`
moves 32 MiB through a non-blocking loopback pair in one thread in
43 ms (x86_64) and 65 ms (ARM64, x64 emulation), and a send into a full
socket gives `EAGAIN`. With the calls of the libc, the check stops at
the first send that does not fit. `tests/programs/send_check.erl` (in
`tests/run.ps1` and `tests/run.sh`) moves 64 MiB between two processes
of one VM, and 16 MiB with one scheduler online.

**Possible upstream fix.** The same in `sys_send_nt()` and
`sys_sendto_nt()`: for a socket with `O_NONBLOCK`, a `WSASend()` with no
`OVERLAPPED`, in the place of an overlapped call that waits.

### C61. Windows: select() fails with E2BIG above 128 fds

**Status:** fixed in sntran/cosmopolitan 4.0.2-patched.1. Open in 4.0.2 (`libc/calls/select-nt.c`), Windows.

**Symptom.** On Windows, with about 64 pairs of loopback sockets in one
VM, the next socket got no event: each turn of the poll thread logged
"erts_poll_wait() failed: e2big", and no socket or port got an event.

**Cause.** `sys_select_nt()` copies the bits of the `fd_set`s into
`struct pollfd fds[128]`, and gives `E2BIG` for fd 129 and more. ERTS
uses the `select()` back-end (C3), and its set has each socket that
waits for an event, each listen socket, the pipes of the ports and the
wake-up pair. A server with about 125 idle connections thus stopped all
of its network I/O.

**Fix in sntran/cosmopolitan.** The commit "Windows: select() above 128
fds, and errors in each set": the array
has an entry for each fd of the sets. It stays on the stack for 128 fds
or fewer, and is on the heap for more. An array of `FD_SETSIZE` entries
on the stack (8 KiB) is above the limit of 4096 bytes for a frame of the
libc. `tests/programs/fds_check.erl` makes 150 pairs (300 sockets), and
one message on each pair must arrive. With the fix, the probe of 100
pairs passed on both Windows runners of CI; before, it stopped at the
pair 65.

**Possible upstream fix.** The same.

### C62. Windows: poll() of 64 fds or more does not wait

**Status:** fixed in sntran/cosmopolitan 4.0.2-patched.1. Open in 4.0.2 (`libc/calls/poll-nt.c`), Windows.

**Symptom.** On Windows, with 40 idle pairs of loopback sockets in one
VM, the VM used 1.8 s (x86_64) to 3.0 s (ARM64) of CPU in 5 s. With 25
pairs, it used 0 to 31 ms.

**Cause.** `sys_poll_nt()` takes its fast path, one `WSAPoll()` and one
`WaitForMultipleObjects()`, only for 63 fds or fewer. For more fds, it
polls parts of 64 fds with the timeout 0, and then waits with
`_park_norestart(target)`. That function takes a time of the wall clock
(`libc/calls/park.c`, as `clock_nanosleep-nt.c` gives it), but `target`
is a time of the monotonic clock: a date in 1970. Thus the wait ended at
once, and the loop used a CPU. Also, a part of 64 files gave `EINVAL`,
because a wait takes at most 63 files and the event of the signals.

**Fix in sntran/cosmopolitan.** The commit "Windows: poll() of any count
of sockets, and a wait with the wall clock":

- The fast path takes any count of sockets, because `WSAPoll()` has no
  limit. Only the files and pipes of `WaitForMultipleObjects()` have a
  limit of 63. Above 64 sockets, the arrays are on the heap.
- With more than 63 files and pipes, the other path gives
  `_park_norestart()` a time of the wall clock, and its parts have 63
  fds.

`tests/programs/fds_check.erl` fails when the VM with 300 idle sockets
uses 1 s of CPU or more in 3 s. With the fix, the VM with 40 idle pairs
used 0 ms of CPU in 5 s on both Windows runners of CI.

**Possible upstream fix.** The same.

### C63. Windows: select() reports an error only in readfds

**Status:** fixed in sntran/cosmopolitan 4.0.2-patched.1. Open in 4.0.2 (`libc/calls/select-nt.c`), Windows. Found by reading
the code; no symptom seen.

**Cause.** `sys_select_nt()` sets the bit of `readfds` for `POLLIN`,
`POLLHUP`, `POLLERR` and `POLLNVAL`, also for an fd that was not in
`readfds`, and the bit of `writefds` only for `POLLOUT`. On Linux, an fd
with an error or a hangup is ready in each set that asked for it, and
only there. ERTS removes the events that it does not wait for
(`erl_check_io.c`), so a socket that waits only for `POLLOUT` (a send
that waits for room) did not see the error, and `select()` returned at
once again. In the CI runs, `WSAPoll()` also gave `POLLWRNORM` for a
reset connection, so the send ended: a reset while a send waits gave
`{error, closed}` in 1 ms.

**Fix in sntran/cosmopolitan.** The commit of C61: an error or
a hangup makes the fd ready in each set that asked for it, and an fd is
ready only in a set that asked for it. `tests/programs/fds_check.erl`
checks the reset while a send waits.

**Possible upstream fix.** The same.

### C64. Windows: close() of a written file waits for the disk

**Status:** fixed in sntran/cosmopolitan 4.0.2-patched.1. Open in 4.0.2 (`libc/calls/close-nt.c`), Windows.

**Symptom.** On the Windows ARM64 runner of CI, the close of a file
after a write of 1 byte took 8.7 ms (Linux: 26 us), and 100 calls of
`file:write_file/2` took 1.0 s (Linux: 26 ms). While another process
wrote files, a round trip over loopback took up to 70 ms. On the x86_64
runner, the close took 0.26 ms.

**Cause.** `sys_close_nt()` calls `FlushFileBuffers()` for each disk
file that was open for writing. Its comment gives the reason: without
it, a later `unlink()` could fail with an access error. Also
`__wrap_close()` of `c_src/cosmo/beam_com.c` (C25) holds the lock of the
fd table during the close, and `select()` (C59) and each new fd take
that lock. Thus the poll thread waited for the flush.

**Fix in sntran/cosmopolitan.** The commit "Windows: close() does not
flush a written file to the disk": no flush at `close()`, as on Linux
and as in native Windows programs, also Erlang/OTP for Windows.
`fsync()` still flushes.
`tests/programs/close_check.erl` fails when the median of the close of a
written file is 2 ms or more. With the fix, on the ARM64 runner, the close
took 71 us (median), 100 calls of `file:write_file/2` took 37 ms, and the
longest round trip over loopback while another process wrote files took
0.64 ms (before: 8.7 ms, 1.0 s and 64 ms).

**Possible upstream fix.** The same. An `unlink()` that fails with a
sharing error can wait and try again, as `rmdir()` does (C68).

### C65. Windows: close() of a socket with a linger leaks the connection

**Status:** 4.0.2 and 5.1.0 (`libc/sock/closesocket-nt.c`,
`libc/calls/close.c`), Windows.

**Symptom.** On Windows, after `gen_tcp:close/1` of a socket with
`{linger, {true, 10}}` and data in flight, the peer got the data but
never the end of the stream (Linux: `{error, closed}` at once).

**Cause.** The libc puts each socket in the non-blocking mode of Winsock
(`connect-nt.c`, `accept-nt.c`). Winsock refuses `closesocket()` of a
non-blocking socket with `SO_LINGER` on and a time above 0, with
`WSAEWOULDBLOCK`, and the socket stays open. `close()` frees the fd for
each result of `closesocket()`, so the connection stayed open with no
owner, and its handle leaked.

**Workaround in BEAM.com.** `beam_com_sock_close()` of
`c_src/cosmo/beam_com_sock.c`, which `__wrap_close()` calls: before the
close of such a socket, it turns the linger off. Then `closesocket()`
returns at once, and Windows sends the data that waits and the end of
the stream in the background. On Linux, `close()` waits for the linger,
and that wait can hold the poll thread (O29). A linger with the time 0
(a reset) does not change. `tests/programs/close_check.erl` checks that the peer gets
all the data and the end. With the fix, the peer got the 200000 bytes and
the end of the stream in 1 ms on both Windows runners of CI.

**Possible upstream fix.** In `sys_closesocket_nt()`, put the socket in
the blocking mode before `closesocket()` when the linger is on, or keep
the fd when `closesocket()` fails.

### C66. Windows: SO_REUSEADDR is SO_EXCLUSIVEADDRUSE, and SO_REUSEPORT is missing

**Status:** 4.0.2 and 5.1.0 (`libc/sysv/consts.sh`,
`libc/sock/setsockopt.c`), Windows.

**Symptom.** On Windows, a second UDP socket on one port with
`[{reuseaddr, true}, {reuseport, true}]` gave `{error, eaddrinuse}`
(Linux, and Erlang/OTP for Windows: `{ok, Socket}`). Two programs that
receive one UDP multicast port (mDNS, SSDP) could not run on one Windows
host. A new listen socket on the port of a closed listener still worked.

**Cause.** `SO_REUSEADDR` has the value of `SO_EXCLUSIVEADDRUSE` on
Windows, and `SO_REUSEPORT` is 0. `setsockopt()` refuses 0 with
`ENOPROTOOPT`, and its fallback (`setsockopt_polyfill()`) then tries
`SO_REUSEADDR`, which is again `SO_EXCLUSIVEADDRUSE`. Thus
`{reuseport, true}` made the port exclusive. The real `SO_REUSEADDR` of
Winsock acts as `SO_REUSEADDR` and `SO_REUSEPORT` together on BSD, so
Erlang/OTP for Windows sets it only when a program gives both options
(`inet_drv.c`, the code of `__WIN32__`).

**Workaround in BEAM.com.** `patches/otp/0009-windows-reuse.patch`: on
Windows, the inet driver does what Erlang/OTP for Windows does. It sets
`SO_REUSEADDR` of Winsock (the value 4, which `setsockopt()` passes as
it is) only when both options are on, and `inet:getopts/2` gives the two
options from that state. `reuseaddr` alone sets nothing, as on Windows
with Erlang/OTP. `tests/programs/reuse_check.erl` opens two UDP sockets
on one port, and checks that a second TCP listener with `reuseaddr`
alone still gets `eaddrinuse`.

**Possible upstream fix.** A value for `SO_REUSEPORT` on Windows, and
no fallback from `SO_REUSEPORT` to `SO_EXCLUSIVEADDRUSE`.

### C67. Windows: a timer of 1 ms takes about 15 ms

**Status: fixed upstream** in 5.1.0. Open in 4.0.2
(`libc/calls/clock_nanosleep-nt.c`), Windows. Erlang/OTP for Windows has
the same behavior.

**Symptom.** On Windows, 100 calls of `timer:sleep(1)` took 1.45 s
(x86_64) and 1.6 s (ARM64); on Linux, 0.2 s.

**Cause.** The waits of ERTS (`select()`, futexes and
`pthread_cond_timedwait()`) end at a tick of the system timer, about
15.6 ms by default. The libc of 4.0.2 raised the timer resolution only
during `clock_nanosleep()`. Erlang/OTP for Windows does not raise it.

**Fix.** A program of 5.1.0 that has `clock_nanosleep()` calls
`timeBeginPeriod(1)` at its start, for the life of the process. Before,
BEAM.com did this itself. `tests/programs/timer_check.erl` fails on Windows
when 100 timers of 1 ms take 800 ms or more.

### C68. Windows: rmdir() of a directory that is not empty waits 2 s

**Status:** fixed in sntran/cosmopolitan 4.0.2-patched.1. Open in 4.0.2 (`libc/calls/unlinkat-nt.c`), Windows.

**Symptom.** On Windows, `file:del_dir/1` of a directory with a file
took 2.1 s and gave `{error, eexist}` (Linux: 40 us). It held a dirty
I/O scheduler for that time.

**Cause.** `sys_rmdir_nt()` tries `RemoveDirectory()` again after a
sleep of 1, 2, 4 ... 1024 ms when it fails with `ERROR_DIR_NOT_EMPTY`.
The retry covers a child that is deleted but still open: its deletion
waits until the last handle closes. A directory with a real entry thus
waited 2 s for no gain.

**Fix in sntran/cosmopolitan.** The commit "Windows: rmdir() of a
directory with a real entry fails at once": before
each wait, the libc opens each entry of the directory with
`FILE_READ_ATTRIBUTES`. An entry whose deletion waits does not open, and
a real entry opens. With a real entry, `rmdir()` fails at once with
`ENOTEMPTY`. `tests/programs/rmdir_check.erl`
fails when `file:del_dir/1` of a directory with a file takes 500 ms or
more.

**Possible upstream fix.** The same.

### C69. macOS: a wait with a deadline that passed never ends

**Status:** fixed in sntran/cosmopolitan 4.0.2-patched.2. Open in 4.0.2 (`libc/intrin/cosmo_futex.c`), macOS x86_64 and arm64. The branch master of 2026-11-19 has the commit 7e35bc85 "Fix past timestamp lock bug on Windows and XNU": a deadline before the current time gives `ETIMEDOUT`, but a deadline equal to the current time still waits forever.

**Symptom.** On macOS x86_64 (the runner `macos-15-intel`),
`tests/programs/timer_check.erl` (200 waits of 1 ms) stopped in about 1
run in 350, with no output. Each thread of the VM waited, and the
timer did not run. The CI of PR 215 hit it once, and the watchdog of
`tests/run.sh` killed the program after 120 s.

**Cause.** On XNU, `cosmo_futex_wait()` gives `ulock_wait()` a relative
timeout in microseconds. When the deadline passed after the check of
the caller, `cosmo_futex_fix_timeout()` gives a timeout of 0, and
`ulock_wait()` waits forever for a timeout of 0. A scheduler of ERTS
waits up to its next timer with `ethr_event_twait()`, and that timer can
be due a few microseconds before the call. In a VM that stopped, the
thread of the timer waited in system call 515 (`ulock_wait`) with the
timeout register `r10` at 0. A program that calls `cosmo_futex_wait()`
with a deadline 1 ms in the past never returns on macOS, and returns
`ETIMEDOUT` at once on Linux.

**Fix in sntran/cosmopolitan.** The commit "cosmo_futex: a wait with a
deadline that passed ends on XNU (C69)": a timeout of 0 gives
`ETIMEDOUT` at once, with no call of `ulock_wait()`. The check C69 of
`tool/cosmocc/check/fixes.c` waits with a futex and with
`pthread_cond_timedwait()` 1 s after the deadline. On macOS, it fails
with the libc of 4.0.2 (the child waits until its alarm) and passes
with the fix.

**Possible upstream fix.** In `cosmo_futex_fix_timeout()` of master,
`<= 0` in place of `< 0`, so that a deadline equal to the current time
also gives `ETIMEDOUT`.

### C70. macOS arm64: a program from posix_spawn() through cosmo_dltramp() has each signal blocked

**Status:** 4.0.2 (`libc/dlopen/foreign_tramp.S`), macOS arm64. Fixed in
BEAM.com.

**Symptom.** Under `beam.com` on macOS arm64, each port program started
with HUP, INT, QUIT, USR1, USR2, TERM and the other signals blocked. A
trap of `/bin/sh` did not run, and `kill -TERM` did not stop a program.
For example, a test of `mix.com test` started a fake release
(`/bin/sh` with `trap 'exit 0' TERM`), and the release did not stop
when the test sent it TERM. `ps` showed the mask as 0, but Perl
(`sigprocmask`) in the port program showed each signal blocked. On
Linux, the mask of a port program is empty.

**Cause.** The trampoline of `cosmo_dltramp()` blocks all signals during
the call of a function of a foreign library (`__sig_block` in
`foreign_tramp.S`). The `posix_spawn()` of libSystem gives the new
program the signal mask of the caller, unless its attributes set a
mask. `beam_com_spawn_helper()` (C32) starts `erl_child_setup` with that
`posix_spawn()` through the trampoline. `erl_child_setup` unblocks only
SIGCHLD, and each port program gets its mask.

A program that a port program starts gets the same mask, also another
VM of `beam.com`, for example a release that a test starts.

**Fix in BEAM.com.** `beam_com_spawn_helper()` sets
`POSIX_SPAWN_SETSIGMASK` with an empty mask
(`posix_spawnattr_setsigmask()`). The dispositions do not change.

**The other paths.** On macOS 27 arm64, from a process with an empty
mask, a probe of each other way to start a thread or a process gave the
mask of the caller:

- `pthread_create()` of Cosmopolitan: the thread of ERTS, and the thread
  of a NIF (`enif_thread_create()`). `_pthread_start()` sets the mask of
  the creator before its block (`oldsigs`).
- The `fork()` of libSystem through `cosmo_dltramp()`
  (`beam_com_helper_fork()`, C36), also after the `execve()` of the
  child: the child returns through the trampoline, which restores the
  mask.
- The `fork()` and the `posix_spawn()` of Cosmopolitan.

The other calls of `cosmo_dltramp()` in BEAM.com start no thread and no
process (`sandbox_init()`, `getattrlist()`, `_NSGetExecutablePath()`,
`mach_vm_region_recurse()`). Cosmopolitan uses the trampoline only in
`libc/dlopen/`. The two blocks of all signals in `beam_com_net.c` are
on purpose: the threads of the resolver and of the supervisor of
`--allow-net` take no signals, and the old mask comes back after their
`pthread_create()`.

**SIGSYS.** On macOS and the BSD systems, the runtime of Cosmopolitan
ignores SIGSYS at its start (`libc/runtime/cosmo2.c`, "disable enosys
trapping"), so that a system call that the kernel does not know gives
`ENOSYS`. An exec keeps an ignored signal, and `erl_child_setup` is a
program of Cosmopolitan, so a port program got SIGSYS ignored. With the
usual OTP, it gets the default action.

A reset in the child of `erl_child_setup` before its exec is not safe:
`beam_com_exec_helper()` and `beam_com_execve()` run after it, and an
unknown system call there would stop the child. The safe point is the
execve system call itself. The emulator is linked with
`-Wl,--wrap=__sys_execve`, the system call that each `execve()` of
Cosmopolitan and `ape_execve()` make, also for the tries of the APE
loader and of `/bin/sh`. `__wrap___sys_execve()` gives SIGSYS its
default action, makes the system call, and ignores SIGSYS again when
the call fails. Only the execve system call runs between the two
`sigaction()` calls, and each kernel knows it.

Caution: a disposition is for the whole process. The wrap acts only in
a child of `beam_com_helper_fork()`, the fork of each port program,
which has one thread. Not a compare of `getpid()`: Cosmopolitan keeps
the pid in `__pid`, and the `fork()` of libSystem on macOS arm64 does
not change it. The restore sets `SIG_IGN` itself, because Cosmopolitan
set it with `sys_sigaction()`, and `sigaction()` does not give it as the
old action. On macOS 27 arm64, a probe with this code gave SIGSYS its
default action in the program of a port child, kept it ignored after a
`fork()` of Cosmopolitan, and ignored it again after a failed `execve()`.

The usual OTP ignores SIGFPE (`sys_float.c`), and a port program gets it
ignored. `beam.com` does not ignore it.

**Test.** `tests/programs/signal_check.erl`:

1. A port program reads its whole mask and its dispositions, signals 1
   to 31 (`/proc/self/status` on Linux, else `perl`, else `ps` on FreeBSD
   and NetBSD): no signal is blocked, and only SIGPIPE is ignored.
2. `/bin/sh` traps each catchable signal of POSIX that it sends to
   itself.

`tests/run.sh` first finds the signals that a shell cannot trap there
also with no VM, in the background as `check_once` starts a program, and
gives them to the check as `skip`. Such a signal can be ignored in step
1, and step 2 skips it. In CI, a shell with no job control gives a
background program TSTP, TTIN and TTOU ignored on FreeBSD, NetBSD and
OpenBSD (`perl` on OpenBSD showed them ignored). The VM passes that on,
as the usual OTP does: ERTS does not set these three signals.
3. TERM stops a shell with no trap.
4. TERM from another port program stops a fake release.
5. The VM gets HUP, USR2, ALRM and TSTP from a port program.

On macOS 27 arm64, from a clean start, rc.8 fails 25 checks, and the
Erlang/OTP of Homebrew passes the mask check. The traps of SIGFPE (it
ignores SIGFPE) and of SIGCHLD fail there. The bash 3.2 of macOS also
fails the trap of SIGCHLD with no VM, so the baseline of `tests/run.sh`
skips it there.

In CI run 773 (`fix/port-signal-mask`), the check passed on macOS
arm64, macOS 27 arm64, macOS x86_64, Linux x86_64 and Linux aarch64. The
BSD systems failed the traps of TSTP, TTIN and TTOU, from the background
shell (the baseline above came after that run). On NetBSD, step 5 also
stopped the VM (C71).

**Possible upstream fix.** A caller of `cosmo_dltramp()` cannot know
the mask that the foreign function sees. Cosmopolitan can document it
next to `cosmo_dltramp()`, or give the foreign function the mask of the
caller.

### C71. NetBSD: a signal handler stops a thread that waits in nsync

**Status:** fixed in sntran/cosmopolitan 4.0.2-patched.3. Open in 4.0.2
(`third_party/nsync/mu_semaphore_sem.c`), NetBSD x86_64. Seen in CI run
773, in `tests/programs/signal_check.erl`.

**Symptom.** A port program sent SIGHUP to the VM, with
`os:set_signal(sighup, handle)`. Three threads stopped at once with
`unassert(result == ETIMEDOUT || result == ECANCELED) failed` in
`mu_semaphore_sem.c:127`, and then the VM stopped with SIGILL (exit 132).

**Cause.** On NetBSD, nsync waits with the kernel semaphores
(`sys_sem_wait()`, `sys_sem_timedwait()`). When a signal handler runs on
a thread that waits there, the system call gives EINTR. The two waits
accept only ECANCELED (and ETIMEDOUT), so EINTR stops the process. A
handled signal of the VM can come to any thread that does not block it.

**Fix in sntran/cosmopolitan.** The commit "nsync: a semaphore wait of
NetBSD waits again after EINTR (C71)": `nsync_mu_semaphore_p_sem()` and
`nsync_mu_semaphore_p_with_deadline_sem()` wait again after EINTR, with
the same deadline. First, `pthread_testcancel_np()` gives a cancelation
its effect. The check C71 of `tool/cosmocc/check/fixes.c` sends SIGUSR1
20 times into a handler of each of two threads that wait on a condition
variable. The job `check-netbsd` of the fork runs it on NetBSD: it fails
with the libc of 4.0.2 and passes with the fix.

### C72. aarch64: siglongjmp() changes x19 of the caller

**Status:** fixed in sntran/cosmopolitan 4.0.2-patched.4. Open in 4.0.2
and HEAD (`libc/runtime/sigsetjmp.S`), aarch64 on each system. Seen with
the SIGILL probes of OpenSSL (`crypto/armcap.c`), under qemu with the
CPU `cortex-a53`.

**Symptom.** A program that calls `sigsetjmp(jb, 1)` and comes back
through `siglongjmp()` has a bad value in a variable of the caller. The
check program of OpenSSL stopped with SIGSEGV. A loop counter became
2147220183, the value of the signal mask.

**Cause.** On aarch64, `jmp_buf` has 176 bytes, and `sigjmp_buf` adds
three slots: x30 at 176, x19 at 184, and the signal mask at 192
(`__sigsetjmp_tail()` uses `sizeof(jmp_buf) + 8 + 8`). The aarch64
code of `sigsetjmp()` keeps x19 of the caller at `176+8+8`, the slot of
the mask. `__sigsetjmp_tail()` then writes the mask over it. A return
through `siglongjmp()` loads x19 from that slot, so the caller gets the
mask in x19. A direct return of `sigsetjmp()` is correct. The x86_64
code uses the correct slots.

**Reproducer.** `tool/cosmocc/check/fixes.c` of the fork, check C72: six
values stay in registers across `sigsetjmp(jb, 1)` and a
`siglongjmp()`. With 4.0.2 it fails on aarch64 (qemu, `-cpu max` and
`-cpu cortex-a53`). With the fix it passes, and it passes on x86_64.

**Fix in sntran/cosmopolitan.** The commit "sigsetjmp: on aarch64, x19
of the caller has its own slot (C72)" keeps x19 at offset 184.

### C73. aarch64: assembly code that writes x28

**Status:** fixed in sntran/cosmopolitan 4.0.2-patched.6. Open in 4.0.2
and HEAD (`libc/calls/sigaction.c`), aarch64 on each system. Found in the
build of OpenSSL with its assembly code (`step_openssl`), before the code
ran in `beam.com`.

**Problem.** Cosmopolitan keeps the pointer to the TIB of a thread in
x28, and its C code compiles with `-ffixed-x28 -ffixed-x18`. On Linux
and XNU, the kernel starts a signal handler with the registers of the
interrupted code, and the libc of 4.0.2 calls the handler at once.
Assembly code of another project can use x28 as a register of its own,
as the AAPCS64 permits: it keeps the value and puts it back before it
returns. A signal that comes while such code runs gives the handler a
bad thread pointer, and its first access to TLS (for example `errno`)
reads or writes a bad address. In OpenSSL 4.0.3, SHA-1, the scalar code
of SHA-256 and SHA-512, SHA-3, ChaCha20, the Montgomery code of `bn`,
P-256 and SM2, MD5, and vpsm4 write x28.

**Reproducer.** `tool/cosmocc/check/fixes.c` of the fork, check C73: a
thread keeps 16 in x28 while it gets 200 signals, and a fault comes
while x28 holds 16. With the libc of 4.0.2-patched.4, the child stops
with SIGSEGV. Under qemu, the scalar SHA-512 code of OpenSSL in one
thread and 500 signals to that thread also stop the process.

**Fix.** The commit "aarch64: a signal handler gets the thread pointer
when x28 holds another value (C73)" and its three follow-ups keep a
second copy of x28 for each thread:

- Linux: `tpidr_el0`.
- XNU: a key of `pthread_key_create()` of libSystem. XNU puts the
  number of the CPU in `tpidr_el0` at a context switch.
- Windows: the TLS slot of the libc in the TEB.

The new signal entries `__sigenter_linux_arm64` and
`__sigenter_xnu_arm64` load x28 from the copy before the handler runs,
and the Windows signal paths do the same. `fixupobj` keeps an `mrs` of
`tpidr_el0` that `hint #0x7f` follows.

4.0.2-patched.5 also wrote `tpidr_el0` on XNU at the first call of
`__set_tls()`, before `__hostos` was set. `malloc()` of libSystem reads
the number of the CPU there, and a program of the CI of BEAM.com hung in
`sandbox_init()` on macOS arm64. 4.0.2-patched.6 writes `tpidr_el0` only
on Linux, and the check C73 reads it at `main` on XNU.

**Use in BEAM.com.** The aarch64 build of OpenSSL keeps the assembly
code that writes x28. `check_openssl_asm` of `scripts/steps.sh` writes
each write to x18 or x28 to `aarch64-registers.txt`, and stops the build
for a write to x18 (SSL1).

### C74. x86_64: the `.init` section of another project

**Status:** 4.0.2 and HEAD, x86_64. No fault seen: `step_openssl` found
it in the source of OpenSSL before a build.

**Problem.** The start code of Cosmopolitan is the section `.init`
(`ape/ape.lds`, `libc/runtime/init.S`): straight code that keeps
pointers in `%rdi` and `%rsi` from one part to the next. Code of another
project that puts a call into `.init`, for example
`call OPENSSL_cpuid_setup` of `crypto/x86_64cpuid.pl` in OpenSSL, goes
into that chain. The C function changes `%rdi` and `%rsi`, and it runs
before the libc is ready (it calls `getenv()`).

**Workaround in BEAM.com.** `patches/openssl/0001-cpuid-setup.patch`
removes the call. `OPENSSL_init_crypto()` calls `OPENSSL_cpuid_setup()`
in all cases. The patch also removes the constructor of the aarch64
setup with Cosmopolitan, so a program that does not use crypto does not
run the SIGILL probes at each start.

**Possible upstream fix.** Keep the start chain in sections of its own
names (`.init.*`) only, and refuse or document a plain `.init` from
another object.

### C75. macOS: a wait with no deadline ends with `ETIMEDOUT` after 71.6 minutes

**Status:** fixed in sntran/cosmopolitan 4.0.2-patched.7. Open in 4.0.2
and in the branch master of 2026-11-19 (`libc/intrin/cosmo_futex.c`),
macOS x86_64 and arm64. Issue 232.

**Symptom.** On macOS arm64, an idle VM stopped 4,295 seconds (71.6
minutes) after its start. `beam.com idle.exs` with
`Process.sleep(:infinity)` printed 29 lines
`pthread/ethr_event.c:523: Fatal error in wait__(): Connection timed out (60)`
and one line
`common/ethr_mutex.c:1378: Fatal error in ethr_cond_wait(): Connection timed out (60)`.
Each thread that waited since the start, such as a dirty scheduler,
called `abort()` at the same time. Then the crash report did not end
(C76).

**Cause.** On XNU, `cosmo_futex_wait()` gives `ulock_wait()` a relative
timeout of 32 bits, in microseconds. For `ulock_wait()`, only the
timeout 0 is no timeout.

- For a wait with no deadline, the libc gave the timeout `-1u`. That
  value is a timeout of 2^32 - 1 microseconds, and `ulock_wait()` gave
  `ETIMEDOUT` after 71.6 minutes.
- For a deadline of more than 2^32 - 1 microseconds, the libc gave `-1u`
  too. The wait ended with `ETIMEDOUT` 71.6 minutes after its start,
  before its deadline.

On macOS arm64, `pthread_cond_wait()` gives that `ETIMEDOUT` to its
caller. ERTS accepts only 0 and `EINTR` from a wait with no deadline
(`wait__()` of `erts/lib_src/pthread/ethr_event.c`, and
`ethr_cond_wait()`), and it calls `abort()` for each other result. On
macOS x86_64, `pthread_cond_wait()` uses nsync, which waits again when
no deadline passed. On both CPUs, `sem_wait()` stopped at an assert, and
`pthread_join()` gave `EBUSY`.

**Fix in sntran/cosmopolitan.** The commit "cosmo_futex: a wait does not
end at 71.6 minutes on XNU (C75)": a wait with no deadline has the
timeout 0. A wait with a longer deadline waits in parts: after
`ETIMEDOUT`, it calculates the time that remains, and it waits again
until the deadline. `fixes.com long` of `tool/cosmocc/check/fixes.c` is
a check of 75 minutes, which the workflow of the fork runs on macOS by
hand: `pthread_cond_wait()`, `sem_wait()` and `pthread_join()` must end
only at their wake, and `pthread_cond_timedwait()` only at its deadline
or at its wake. On macOS arm64 (the runner `macos-latest`):

- With the libc of the official cosmocc 4.0.2, `pthread_cond_wait()`
  gave `ETIMEDOUT` and `pthread_join()` gave `EBUSY` after 4,294,970 ms,
  and then the program stopped.
- With the fix, the three waits with no deadline ended with 0 at their
  wake, after 4,405 seconds. `pthread_cond_timedwait()` gave `ETIMEDOUT`
  at its deadline, after 4,350,002 ms.

**Possible upstream fix.** The same change applies to master.

### C76. macOS arm64: the crash report does not end, and the process uses each processor

**Status:** fixed in sntran/cosmopolitan 4.0.2-patched.7. Open in 4.0.2
and in the branch master of 2026-11-19 (`libc/log/oncrash_arm64.c`,
`libc/log/oncrash_amd64.c`), each system. Issue 232.

**Symptom.** On macOS arm64, with an `addr2line` on the `PATH` or in the
variable `ADDR2LINE`, a VM that called `abort()` did not end. After the
fault of C75, 30 threads called `abort()` at the same time: one thread
waited in `AppendFileLine()`, each other thread used a whole processor
(1,700% on 18 processors), and the process answered no request. A
runner of GitHub (`macos-latest`) showed the fault with the build of the
edge release and the `addr2line` of GNU Binutils 2.47:

- `:erlang.halt(:abort)` did not end in 120 seconds, with no processor
  load.
- An idle VM that got `SIGABRT` 20 times was alive after 63 seconds,
  with 18 threads in the loop of the lock.
- With no `addr2line`, the VM ended at once with the status 134 in both
  cases.

**Cause.** The fault has two parts.

1. On aarch64, the report runs `addr2line` for each frame
   (`AppendFileLine()`): `vfork()`, `execve()`, a read of its output to
   the end, and then `wait4()`. ERTS ignores `SIGCHLD`
   (`erts_sys_unix_later_init()`), so the system removes a child at its
   end. On XNU, a `wait4()` that waits at that time continues only when
   the process has no other child, and a VM always has the child
   `erl_child_setup`. The stack of the thread was `__oncrash` →
   `__oncrash_impl` → `AppendFileLine` → `sys_wait4`, and the VM had no
   `addr2line` child. A C program with 30 threads and the same
   `addr2line` ended at once, because it does not ignore `SIGCHLD`.
2. Only one thread at a time makes a crash report. `__oncrash()` kept
   each other thread that crashed in a loop with no pause and no limit
   (`SpinLock()`), for the lock of the report. With a thread that holds
   the lock for good, the process never ends.

The report of x86_64 starts `addr2line` only on Linux, so part 1 shows
only on aarch64. Part 2 is on each system and each CPU.

**Reproducer.** `tool/cosmocc/check/fixes.c` of the fork, check C76: 16
threads call `abort()` at the same time in three programs. One has an
`addr2line` that does not end. One ignores `SIGCHLD` and has another
child. One sends its report to a pipe that is full. On macOS arm64,
with the libc of the official cosmocc 4.0.2, each program used the
processors until the alarm of the check ended it after 60 seconds. With
the fix, the programs end in 5 seconds, in 74 ms, and in 10 seconds,
with less than 100 ms of processor time each.

**Fix in sntran/cosmopolitan.** The commit "Crash report: each wait of
the report has a limit (C76)":

- The report asks for the end of `addr2line` with `WNOHANG`, with pauses
  of 1 ms.
- `addr2line` has 5 seconds for all the frames of a report. Then the
  report stops it, and the frames show their symbols.
- A thread waits for the lock of the report with pauses of 10 ms, for 10
  seconds at most. After that time, a signal other than `SIGTRAP` and
  `SIGQUIT` ends the process with its default action.
- On Windows on aarch64, the report starts no `addr2line`, as on x86_64.

On macOS arm64, `vfork()` is `fork()`, and the child of a `fork()` of a
process with threads can stop in the fork handlers of libSystem (C32).
The limit of 5 seconds also ends such a child.

**Use in BEAM.com.** `tests/run.sh` runs the abort check of
`script_check.b.com` again with an `addr2line` in `ADDR2LINE`. With an
older build, `BEAM_COM_CRASH_REPORTS=0` turns the report off: an
`abort()` then ends the VM at once.

**Possible upstream fix.** The same change applies to master.

### C77. A COMDAT group stays after `objcopy` makes its symbol local

**Status:** 4.0.2 (GNU ld and objcopy 2.42 of cosmocc). The GNU
binutils of Linux do the same.

**Symptom.** A custom build with `vix` (the part avif) and `ex_pdfium`
crashed on x86_64 in an AVIF save of an image with alpha (issue 234):
SIGSEGV at 0x70, in libheif. libheif encodes the alpha band as a second
image, and an error text of that encode uses a `std::stringstream`. Its
constructor wrote the address 0x10 as the vtable of its
`std::basic_stringbuf<char>`: the vtable had the address 0, plus 16.

**Cause.**

- `scripts/rust_link.sh` makes the object of a NIF of Rust with `ld -r`.
  Then `objcopy --keep-global-symbol` makes each other name local. The
  NIF of ex_pdfium has the C++ code of `libpdfium.a`. C++ code has a
  COMDAT group for each template and inline function. PDFium
  `chromium/8125` has a group for the vtable of
  `std::basic_stringbuf<char>`, and PDFium `chromium/7881` has none.
- objcopy makes the symbol of the group local, but the group keeps its
  name. The link of the program keeps the first group of each name, and
  discards each later group of the same name. `custom_build.py` sorts
  the NIFs, so `ex_pdfium.a` comes before `vix.a`.
- The discarded groups of libheif held the only global definitions of
  the vtable, which are weak. A weak symbol with no definition has the
  address 0, and the link gives no error.
- In the aarch64 half of the same file, the vtable has its correct
  address, and the save works. The cause of this difference is not known.

The native NIF object of ex_pdfium (`scripts/nif_object.sh`) had the same
fault: `ld -r` with `libcxx.a` kept the groups of PDFium, and the object
had 40 undefined weak names, such as functions of
`std::basic_stringbuf<char>`.

**Reproducer.** `tests/cosmo/rust_link_check.sh`: two C++ files that use
the vtable of one template. The first goes through `rust_link.sh`, and
the second comes after it in an archive. With the `rust_link.sh` of
BEAM.com 11e6314, the program crashes with SIGSEGV.

**Workaround in BEAM.com.** `scripts/rust_link.sh` gives `ld -r` the
option `--force-group-allocation`. `ld -r` keeps one copy of each group
of the crate, and puts its members into the usual sections. The object
then has no group, and its local copies do not change the groups of the
other objects. The script refuses an object with a group. With this
object, the native NIF object of ex_pdfium has 3 undefined weak names:
`gettid`, `__cxa_pure_virtual` and `__cxa_thread_atexit_impl`.

- `make test` runs the reproducer (`step_test` of `scripts/steps.sh`).
- `custom-build-parts.yml` runs `tests/programs/vix_check` with its
  build, which links vix, ex_pdfium and rusty_csv. The check saves an
  AVIF with alpha. `build.yml` (each pull request) and
  `custom-build-caches.yml` (main) run this workflow.

**Possible upstream fix.** objcopy could remove the group of a symbol
that it makes local, or write a warning. The linker keeps one group of
each name, so the fix is in the tool that makes the name local.

### C78. `select()` refuses more than 1,024 fds

**Status:** fixed in sntran/cosmopolitan 4.0.2-patched.9. Open in 4.0.2
and in the branch master of 2026-11-19 (`libc/calls/pselect.c`), each
system. Issue 240.

**Symptom.** `max_fds` of `erlang:system_info(check_io)` was 1024, also
with a limit of 20,000 open files (`ulimit -n`). Plain OTP takes the
limit of open files: 1,048,576 on the host of issue 240. A socket above
fd 1023 opened, but its `driver_select()` failed with "fd=1024 is larger
than the largest allowed fd=1023". The socket got no events, and the
caller got no error. Each open web page holds one websocket, so a node
served about 1,000 pages.

**Cause.**

- ERTS uses its `select()` back-end (C3). It limits `max_fds` to
  `FD_SETSIZE`, because its fd sets are `fd_set`. On macOS only,
  `_DARWIN_UNLIMITED_SELECT` makes its sets grow with the largest fd.
- `pselect()` of Cosmopolitan refuses `nfds` above `FD_SETSIZE` with
  `EINVAL` on each system. The kernels of Linux, the BSDs and XNU take
  larger sets, and Cosmopolitan gives them the sets of the caller. On
  macOS arm64, Cosmopolitan calls the kernel (`svc`), not the `select()`
  of libSystem, which has the limit.
- On Windows, `sys_select_nt()` clears one `fd_set` (`FD_ZERO`).

**Fix in sntran/cosmopolitan.** `pselect()` takes `nfds` above
`FD_SETSIZE`, except on Windows. The copies of the sets for `--strace`
stay only for `nfds` of `FD_SETSIZE` or less. The check C78 of
`tool/cosmocc/check/fixes.c` puts a socket at fd 1100 and waits on it
with `select()` and `pselect()`.

**Change in BEAM.com.** `erl_poll.c` in
`patches/otp/0001-cosmopolitan.patch`:

- `_DARWIN_UNLIMITED_SELECT` also with Cosmopolitan: the fd sets of
  macOS, which grow with the largest fd. Cosmopolitan has no `NFDBITS`
  and no `fd_mask`, so `ERTS_FD_SIZE` counts words of `unsigned long`. A
  set has the size of one `fd_set` or more, because the libc copies one
  `fd_set`, and clears one on Windows.
- `erts_poll_init()` calls `select()` one time, with `FD_SETSIZE + 1` as
  `nfds` and no fd in the set. When `select()` refuses it (on Windows, or
  with a libc without this fix), `max_fds` stays `FD_SETSIZE`. Else
  `max_fds` is the limit of open files, as in plain OTP.
- `tests/programs/fd_limit_check.erl` opens 1,100 UDP sockets and sends
  one datagram to the socket with the highest fd. `tests/run.sh` raises
  the soft limit of open files to 4096 for it.

`select()` reads each fd of the set at each wait, in the kernel and in
ERTS. With tens of thousands of connections, `epoll` or `kqueue` is
faster. Plain OTP uses `epoll` on Linux and `kqueue` on macOS and the
BSDs.

**Possible upstream fix.** The same change of `pselect()`. Windows can
keep the limit, or `sys_select_nt()` can clear `(nfds + 63) / 64` words
in place of one `fd_set`.

### C79. The socket NIF: names and calls that are not there

**Status:** 4.0.2-patched.9 (`libc/runtime/sysconf.c`,
`libc/sysv/consts.sh`, `libc/sock/recvmsg.c`, `libc/sock/sendmsg.c`),
each system. Issue 246.

**Symptom.** The build had `--disable-esock`, and
`socket:open(inet, stream, tcp)` gave `{error, {invalid, {protocol,
tcp}}}`. Thus `gen_tcp` and `gen_udp` with `{inet_backend, socket}`
failed. With the NIF, the compile and the boot failed:

- `prim_socket_nif.c` names `IPPROTO_IGMP`, and
  `unix_socket_syncio.c` names the field `ifr_mtu` of `struct ifreq`.
  Cosmopolitan has neither.
- `on_load()` of the NIF asserts that `sysconf(_SC_IOV_MAX)` is above 0.
  `sysconf()` of Cosmopolitan does not know `_SC_IOV_MAX` and gives -1,
  so the VM stopped at boot. The constant `IOV_MAX` is 1024, or 16 on
  Windows.
- On the BSDs and XNU, the libc gives the control data of `recvmsg()`
  and `sendmsg()` to the kernel in the Linux layout (C17). For a call
  with an address, the libc gives the kernel a copy of `struct msghdr`,
  and copies back only the address. The kernel thus writes
  `msg_controllen` and `msg_flags` into the copy. The NIF always gives
  `recvmsg()` an address and a control buffer, so it read a control
  buffer that the kernel did not write.
- On the BSDs and XNU, `recvmsg()` converts the address buffer to the BSD
  layout as an input address, before the call. For `recvmsg()` this
  buffer is output only. The NIF gives a buffer of zeros (`AF_UNSPEC`),
  so each `socket:recvmsg/2` failed with `{error, epfnosupport}`, and
  the kernel got no call.
- On Windows, `recvmsg()` and `sendmsg()` refuse a call with a control
  buffer (`EINVAL`). Thus each `socket:recvmsg/2` failed.

**Workaround in BEAM.com.**

- `erts_cosmo.h` defines `IPPROTO_IGMP` as 2, and `ifr_mtu` as
  `ifr_ifru.ifru_ivalue`, the `int` at the start of the union on Linux,
  the BSDs and XNU.
- `patches/otp/0010-socket-nif.patch`: the NIF uses `IOV_MAX` when
  `sysconf()` fails. Its `recvmsg()` and `sendmsg()` give the BSD and
  XNU kernels a control buffer in the native layout, as `sys_uds.c` does
  (C17). `recvmsg()` reads the native entries until an entry of length
  0, and writes them in the Linux layout. It gives the libc an address
  buffer with the family of the socket (from `getsockname()`), and for
  `AF_UNIX` a path of 103 bytes, the longest path of the BSD layout. The
  libc converts that buffer, and then it writes the address of the
  kernel back. When the call has an address,
  the flags of the message (`MSG_TRUNC`, `MSG_CTRUNC`) are lost, and
  `msg_flags` is 0. On Windows, `recvmsg()` gets no control buffer and
  gives no control message, and `sendmsg()` with a control message
  fails with `einval`.
- `tests/programs/socket_check.erl` checks TCP, UDP, the select messages
  of `nowait`, `sendmsg` and `recvmsg` with the control message of
  `{ip, recvttl}`, the options, and `gen_tcp` and `gen_udp` with
  `{inet_backend, socket}`.

The NIF supports only the options and the control messages whose names
Cosmopolitan defines. `socket:supports(options)` thus has fewer options
than plain OTP on Linux, for example no `{ip, recvtos}`, `{ip, pktinfo}`,
`{socket, bindtodevice}`, `{socket, protocol}` or `{socket, domain}`.
`net:if_names/0` gives `{error, enotsup}`, because Cosmopolitan has no
`if_nameindex()`.

**Possible upstream fix.** `_SC_IOV_MAX` in `sysconf()`, the names
`IPPROTO_IGMP` and `ifr_mtu`, and the change of C17, which also copies
back `msg_controllen` and `msg_flags`. `recvmsg()` must not convert the
address buffer before the call: it can give the kernel a buffer of
`sizeof(union sockaddr_storage_bsd)` bytes.

On Linux, the `pledge()` of 5.1.0 permits `sendmsg` and `recvmsg` with the
promise `dns`, which `--allow-net` gives. In 4.0.2 they needed the promises
`sendfd` and `recvfd`, so these calls of the NIF gave `eperm` with no
`--allow-run`.

### C80. `readdir()` stops the program for a directory with large offsets

**Status:** 4.0.2 and 5.1.0 (`libc/stdio/dirstream.c`), FreeBSD and
NetBSD.

**Symptom.** On FreeBSD 15.1 with ZFS,
`file:list_dir("/etc/ssl/certs")` stopped the VM (`SIGILL`):

```
libc/stdio/dirstream.c:462: unassert(seeky <= INT_MAX) failed
```

The directory has 120 names. Another directory with 3,000 names gave no
error. A NIF library that reads the root certificates of the system
(rustls, in explorer) stopped the VM in the same way.

**Cause.** `readdir_unix()` calls `lseek(fd, 0, SEEK_CUR)` before each
`getdents()` on FreeBSD and NetBSD, and it keeps the offset in the high
32 bits of the position for `telldir()`. It thus asserts that the offset
is `INT_MAX` or less. An offset of a directory of ZFS is a value of the
file system, not a count of bytes, and it can be larger.

**Workaround in BEAM.com.** The emulator is linked with
`-Wl,--wrap=lseek` (`DIR_WRAPS` of `scripts/steps.sh`).
`__wrap_lseek()` of `c_src/cosmo/beam_com.c` gives `INT_MAX` for a larger
offset of a directory on these systems. Only `telldir()` and `seekdir()`
use the value, and the emulator does not call them.
`tests/programs/list_dir_check.erl` lists the directories of the
certificates and a directory with 3,000 files.

**Possible upstream fix.** Keep the offset of the kernel in a field of
its own, and give `telldir()` the index of a saved position, as the libc
of FreeBSD does.

### C81. x86_64: `fenv_t` has 8 bytes, and `fegetenv()` writes 32

**Status:** 4.0.2 and the master branch of 2026-11-19.

**Reproducer.** `lrintl()` keeps an `fenv_t` on its stack. In a NIF, the
call after it stopped the VM with `SIGSEGV`, because the saved `rbp` had a
part of the state of the FPU:

```c
#include <fenv.h>
#include <stdio.h>
int main(void)
{
    struct { fenv_t env; long after[3]; } x = {0};
    fegetenv(&x.env);
    printf("%zu %lx %lx %lx\n", sizeof(x.env), x.after[0], x.after[1], x.after[2]);
}
```

It prints `8`, and values that are not 0.

**Cause.** `libc/runtime/fenv.h` has `typedef void *fenv_t` for x86_64.
`fegetenv()` stores the 28 bytes of `fnstenv` and the 4 bytes of `mxcsr`.
The type of musl has these 32 bytes.

**Workaround in BEAM.com.** `lrintl()` of
`c_src/cosmo/beam_com_nif_iso.c` is one `fistpll`.

**Possible upstream fix.** A structure of 32 bytes for `fenv_t`, as in musl.

### C82. aarch64: `strtold()` and `modfl()` use the long double of x86

**Status:** 4.0.2 and the master branch of 2026-11-19.

**Reproducer.** On arm64, `strtold("1", NULL)` gives `4.10413e-4936`, and
`modfl(2.5L, &whole)` with a value that the compiler does not know gives
2.5 and 0.

**Cause.** `strtold()` calls `strtorx()` of gdtoa, which writes the 80 bits
of x86. `long double` of aarch64 has 128 bits, and gdtoa has `strtorQ()`
for it. `modfl()` reads the exponent and the bits of the number with a
structure of x86.

**Workaround in BEAM.com.** `c_src/cosmo/beam_com_ldbl.c` has the two
functions, and `strtold_l()`. It is in the VM, for the NIFs, and in TinyCC:
on arm64, the compiler gave each `long double` constant of the C code a
wrong value.

**Possible upstream fix.** `strtorQ()` in `third_party/gdtoa`, and
`truncl()` in `modfl()` for each CPU.

### C83. `sscanf()` with `%Lf` stores a double

**Status:** 4.0.2 and the master branch of 2026-11-19.

**Reproducer.** `sscanf("2.5", "%Lf", &x)` with a `long double x = 0` gives
1 and a value near 0, on both CPUs.

**Cause.** `vcscanf()` reads the length `L` and then writes a `double` to
the address. The other 8 bytes stay as they are.

**Workaround in BEAM.com.** None. `std::stold()` and the streams of C++ use
`strtold()`.

**Possible upstream fix.** `strtold()` and a store of a `long double` for
the length `L`.

### C84. `wcstod()`, `wcstof()`, `wcstold()` and `swprintf()` stop the program

**Status:** 4.0.2 and the master branch of 2026-11-19.

**Reproducer.** `wcstod(L"1", NULL)` stops the program with
`assert(!"not implemented") failed`, and `swprintf()` with "not supported
yet by cosmo libc". `std::stod(L"1")` and `std::to_wstring(1.5)` call them.

**Workaround in BEAM.com.** `c_src/cosmo/beam_com_nif_iso.c` has the four
functions, and `vswprintf()`. Each one uses the function for narrow text: a
number has only characters of ASCII, and a text goes through UTF-8.

**Possible upstream fix.** The same functions, or the ones of musl.

### C85. Windows x86_64: the FPU of a thread has a precision of 53 bits

**Status:** 4.0.2 and 5.1.0.

**Symptom.** In a thread on Windows, `truncl()`, `roundl()`, `rintl()`,
`lroundl()`, `modfl()` and `exp10l()` give wrong values, and
`strtold("0.1", NULL)` is not `1.0L / 10`.

**Cause.** Windows starts each thread with the control word 0x27f of the
x87 registers. `cosmo()` loads 0x37f (`libc/runtime/cosmo.S`), only in the
main thread. `WinThreadEntry()` of `libc/runtime/clone.c` does not. The
functions above add and subtract 2^63, which needs 64 bits. On Linux, the
same functions fail after `fldcw` with 0x27f.

**Workaround in BEAM.com.** The emulator is linked with
`-Wl,--wrap=pthread_create` (`THREAD_WRAPS` of `scripts/steps.sh`).
`__wrap_pthread_create()` of `c_src/cosmo/beam_com.c` loads 0x37f at the
start of each thread on Windows.

**Possible upstream fix.** The `fldcw` of `cosmo.S` in `WinThreadEntry()`.

### C86. Windows: a backslash before a quote moves behind it in an argument

**Status:** fixed in sntran/cosmopolitan 5.1.0-patched.1 ("Fix backslashes
before quotes in Windows command lines"). Open in 4.0.2 and 5.1.0.

**Symptom.** A program that `posix_spawn()` or `execve()` starts on Windows
gets `"\a"\` for the argument `\"a\"`. For example, `make` starts `sh -c`
with each recipe, so `cc -DV=\"1\"` gets another macro, and
`$(shell erl -eval "io:format(\"~s\", [x])")` stops with a syntax error.

**Reproducer.** `mkntcmdline()` and then `GetDosArgv()`, on each system
(`tests/cosmo/libc_edges.c`): of the 5,461 arguments of up to six characters
of `a`, a space, `"` and `\`, 1,485 come back wrong.

**Cause.** `mkntcmdline()` counts the backslashes, and writes them at the
next character that is not a quote. At a quote, it writes `"""` and keeps
the count. The comment of the function says that it round-trips with
`GetDosArgv()`.

**Possible upstream fix.** In the branch for `"` of `mkntcmdline()`: write
`slashes * 2` backslashes, and set `slashes` to 0.

### C87. Windows: execve() of a program that a native program started

**Status:** fixed in sntran/cosmopolitan 5.1.0-patched.1 ("Fix execve()
on Windows when the parent isn't cosmo"). Open in 5.1.0. 4.0.2 does not
have this fault.

**Symptom.** `cmd.exe` starts an APE program, which calls `execve()`. Then
`cmd.exe` reads an exit code such as 587202792 at once, and the new program
still runs.

**Cause.** On Windows, `execve()` gives the new process to its parent, and
exits with a number that only a parent of Cosmopolitan knows. In 5.1.0,
`getppid()` gives the number of each parent, also of a native program, so
`execve()` finds a parent of Cosmopolitan in each case.

**Fix in sntran/cosmopolitan.** `sys_getppid_nt_win32()` gives 0 for a
parent that is not a process of Cosmopolitan. `execve()` then waits for the
new process, and gives its exit code.

### C88. x86_64: the thread-local code of another compiler

**Status:** 5.1.0, by design. Not a bug of Cosmopolitan.

**Symptom.** A crash on macOS and Windows x86_64 in Rust code that uses a
thread-local variable. No fault on Linux.

**Cause.** The std of Rust gets the address of a thread-local variable from
`__tls_get_addr()`. In the link of a program, `ld` makes
`mov %fs:0,%rax` from this call. macOS and Windows keep the thread
pointer at another place. A program of 4.0.2 changed these instructions at
its start (`__morph_tls()`). A program of 5.1.0 does not. The compiler of `cosmocc` puts a call
of `__get_tls_REG()` into the assembly code of C and C++ (`tlscc`), and the
code of another compiler does not get it. On aarch64, `fixupobj` changes
the code of each object.

**Workaround in BEAM.com.** `c_src/rust/tls_x86_64.c`, which
`scripts/rust_link.sh` runs, puts a call of `__get_tls_rax()` in the place
of `__tls_get_addr()` before the link. It knows the general dynamic and the
local dynamic form, and gives an error for each other form.
`tests/cosmo/rust_link_check.sh` checks both forms.

### C89. mkdir() of a path that ends with `..` gives `EILSEQ`

**Status:** 5.1.0 and the master branch of 2026-12-24
(`libc/calls/isevilpath.c`). 4.0.2 does not have this check. Fixed in the
release 5.1.0-patched.2 of the fork. The fork keeps the check of the names.

**Symptom.** `File.mkdir_p("a/../b")` of Elixir fails with `unknown POSIX
error: eilseq` on each system.

**Reproducer.**

```c
#include <errno.h>
#include <stdio.h>
#include <sys/stat.h>
int main(void) {
  mkdir("a", 0755);
  if (mkdir("a/..", 0755)) printf("%s\n", errno == EEXIST ? "ok" : "not EEXIST");
}
```

**Cause.** `mkdir()`, `mknod()`, `rename()`, and `open()` with `O_CREAT` ask
`__is_evil_path()`. It refuses a name that has a control character or bytes
that are not UTF-8, or that ends with a dot or a space, because Windows
changes such a name. It permits `.` and `..`. But the loop that looks for
the last part of the path stops at the slash, not after it. So for `a/..`
the last part is `/..`, which ends with a dot.

**Workaround in BEAM.com.** Only for the names themselves. The emulator is
linked with `-Wl,--wrap=__is_evil_path` (`NAME_WRAPS` of `scripts/steps.sh`),
and `__wrap___is_evil_path()` in `c_src/cosmo/beam_com.c` permits each name on
Unix. The kernel decides, as with a native BEAM: a program of Erlang can make
the file `foo.`. `tests/programs/file_names_check.erl` checks the names and
the path `a/..` on each system.

**Possible upstream fix.** In the loop of `__is_evil_path()`, compare
`c[-1]` with the slash before `--c`.

### C90. Windows: `/tmp` is not the temporary directory

**Status:** 5.1.0, by design. 4.0.2 took `/tmp` for the directory of
`GetTempPath()`.

**Symptom.** On Windows, a program that writes to `/tmp/x` gets `ENOENT`.
The probe of Rust stopped at its first file, because
`std::env::temp_dir()` gives `/tmp` when `TMPDIR` is not set.

**Cause.** `__mkntpath()` of 5.1.0 makes `C:\tmp\x` from `/tmp/x`, as from
each other path that starts with a slash. Most computers have no `C:\tmp`.

**Workaround in BEAM.com.** The emulator is linked with
`-Wl,--wrap=__mkntpath` and `-Wl,--wrap=__mkntpathat` (`PATH_WRAPS` of
`scripts/steps.sh`). In `c_src/cosmo/beam_com.c`, the wraps put the
directory of `GetTempPath()` in the place of `/tmp`, as 4.0.2 did. Thus a
project for Unix, the std of Rust, SQLite and the NIF libraries of Linux
find their temporary directory. `tests/programs/file_names_check.erl`
checks it.

**Possible upstream fix.** None: this is the design. `__get_tmpdir()` and
`tmpfile()` of the libc use `GetTempPath()`.

### C91. The compilers do not know `-MQ`

**Status:** 5.1.0 and the master branch of 2026-12-24
(`tool/build/tlscc.c`). 4.0.2 has no `tlscc`. Fixed in the release
5.1.0-patched.2 of the fork.

**Symptom.** Each project of Meson stops at its first file: `tlscc: fatal
error: too many input arguments`.

**Reproducer.** `x86_64-unknown-cosmo-cc -MD -MQ x.o -MF x.d -c x.c`

**Cause.** `tlscc` reads the arguments of the compiler. The list of the
flags that take the next argument has `-MF` and `-MT`, but not `-MQ`. So
the file after `-MQ` counts as an input file.

**Workaround in BEAM.com.** None since that release.

**Possible upstream fix.** `-MQ` in the list `kJoinArgs`.

### C92. Linux with no IPv6: `getifaddrs()` fails

**Status:** 5.1.0 and the master branch of 2026-12-24
(`libc/sock/ifaddrs.c`). 4.0.2 does not read the IPv6 addresses. Fixed in
the release 5.1.0-patched.2 of the fork.

**Symptom.** `inet:getifaddrs/0` gives `{error, enoent}` in a container
with no IPv6, or with `ipv6.disable=1`. Thus the module `peer` does not
start a node over TCP.

**Cause.** `getifaddrs()` reads `/proc/net/if_inet6`. A kernel with no
IPv6 does not have this file, and the function gives the error of the open.
It also leaks its socket and its memory.

**Workaround in BEAM.com.** None since that release.

**Possible upstream fix.** When the file does not open, list the IPv4
addresses only.

### C93. C++: `std::remove_extent_t` in the signature of a function template

**Status:** 5.1.0 and the master branch of 2026-12-24
(`third_party/libcxx/__type_traits/remove_extent.h` and
`remove_all_extents.h`). 4.0.2 has GCC 14, which has no such built-in
trait. Fixed in the release 5.1.0-patched.2 of the fork.

**Symptom.** Abseil (in PDFium) does not compile: `use of built-in trait
'__remove_extent(...)' in function signature; use library traits instead`.

**Reproducer.**

```cpp
#include <type_traits>
template <class T> int f(const std::remove_extent_t<T> *p) { return *p; }
int main() { int a[2] = {0}; return f<int[2]>(a); }
```

**Cause.** The libc++ of Cosmopolitan uses the built-in trait when the
compiler has it. GCC 16 has it, but GCC cannot give a name to a function
template with a built-in trait in its signature. For `remove_cv`,
`remove_pointer` and some others, libc++ has a check for GCC.

**Workaround in BEAM.com.** None since that release.

**Possible upstream fix.** `&& !defined(_LIBCPP_COMPILER_GCC)` in the two
headers.

### C94. The error of a socket (`SO_ERROR`) is not a number of Linux

**Status:** 5.1.0 and the master branch of 2026-12-24
(`libc/sock/getsockopt.c` and `getsockopt-nt.c`). On macOS and the BSDs,
4.0.2 does not have it, because its `errno` has the numbers of the system.
Fixed in the release 5.1.0-patched.2 of the fork.

**Symptom.** On macOS, FreeBSD, NetBSD and OpenBSD, `gen_tcp:connect/3` to
a port with no listener gives `{error, enodata}`, not `econnrefused`. On
Windows, a program gets the number of Winsock (10061).

**Reproducer.** A `connect()` with `O_NONBLOCK` to such a port, then
`poll()`, then `getsockopt(fd, SOL_SOCKET, SO_ERROR, ...)`
(`tests/cosmo/sock_check.c`). macOS and the BSDs give 61. This is
`ECONNREFUSED` there, and `ENODATA` on Linux.

**Cause.** In 5.1.0, `errno` has the numbers of Linux on each system. The
wrapper of a system call changes the number, but `getsockopt()` gives the
value of `SO_ERROR` as the kernel wrote it. On Windows,
`sys_getsockopt_nt()` reads the error and changes its number. Then it
continues and asks Winsock again. This writes the number of Winsock over
the first value.

**Workaround in BEAM.com.** None since that release.
`tests/cosmo/sock_check.c` checks the number of a refused connection.

**Possible upstream fix.** Call `__errno_host2linux()` for `SO_ERROR` in
`getsockopt()`, and return after the first read in `sys_getsockopt_nt()`.

### C95. pthread_mutex_unlock() writes into the mutex after the unlock

**Status:** 5.1.0 and the master branch of 2026-12-24
(`libc/intrin/pthread_mutex_unlock.c`), each system. 4.0.2 does not have
this fault. Fixed in the release 5.1.0-patched.2 of the fork.

**Symptom.** A program with threads stops with SIGSEGV or with a panic of
nsync, each time at another place. With vix as a native NIF object, 4 of
30 runs failed on Linux x86_64, and 1 of 2 on OpenBSD. With 4.0.2, 0 of
150 runs failed.

**Reproducer.** `tests/cosmo/mutex_check.c`: a thread waits for another
one with a mutex and a condition variable, destroys them, and uses their
memory again. Of 100,000 mutexes, 100 to 300 got a write after that.

**Cause.** A mutex of 5.1.0 has a pointer to its unlock function, which the
first unlock sets. `pthread_mutex_unlock_impl()` calls `nsync_mu_unlock()`
first, and then writes the pointer. In between, another thread can take
the lock, release it, destroy the mutex and free its memory. POSIX permits
this. The write then changes the memory of another object.

**Workaround in BEAM.com.** None since that release.
`tests/cosmo/mutex_check.c` stays as a check of the libc.

**Possible upstream fix.** Write the pointer before `nsync_mu_unlock()`.

### C96. Windows: an argument `C:\dir` goes to the program as `/C/dir`

**Status:** 5.1.0, by design (`libc/runtime/winmain.greg.c`). 4.0.2 changes
such an argument only when the file exists.

**Effect.** A program of Cosmopolitan gets `/c/d e/` for the argument
`c:\d e\`: each argument that starts with a letter, `:` and `\`. Both
names are for the same file, so a path still works. A program that needs
the text of the argument gets another one.

**Workaround in BEAM.com.** None. `tests/programs/peer_check.erl` uses no
such argument.

### C97. Windows: a path on the system drive has no drive

**Status:** 5.1.0, by design (`libc/calls/mkunixpath.c`). 4.0.2 gives
`/C/Users/me`.

**Effect.** `__mkunixpath()` removes the drive of `$SYSTEMDRIVE`: on most
computers, `getcwd()` gives `/Users/me` for `C:\Users\me`. A path without
a drive is still correct for the program itself. But the libc writes a
path as `C:\Users\me` in the arguments and the variables of a new program
only when the path starts with a drive. So a program of Windows gets
`/Users/me`, and that name has a meaning only on the current drive.

**Symptom.** The `tailwind` of a new Phoenix project does not find
`phoenix-colocated/hello/colocated.css`: `NODE_PATH` has names such as
`/Users/me/hello/deps`.

**Workaround in BEAM.com.** `__wrap___mkunixpath()` of
`c_src/cosmo/beam_com.c` gives the path its drive again. It reads the drive
before the call of the libc, because `GetProgramExecutableName()` gives one
buffer for the two paths. `tests/programs/file_names_check.erl` checks the
work directory and the path of the program.

### C98. FreeBSD: posix_openpt() and openpty() fail with EINVAL

**Status:** 5.1.0 and the master branch of 2026-12-24
(`libc/calls/posix_openpt.c`). Not in 4.0.2. Fixed in the release
5.1.0-patched.2 of the fork.

**Cause.** Since 5.1.0, the `O_` flags have the numbers of Linux on each
system, and the libc translates them for each system call. The system call
`posix_openpt()` of FreeBSD gets them without the translation. `O_NOCTTY`
of Linux is not a flag that it knows, so it gives `EINVAL`.

**Symptom.** `openpty()` fails. In BEAM.com, only `openpty()` of a NIF
library of Linux uses this function (`tty 1` of `tests/cosmo/so_probe.c`).

**Workaround in BEAM.com.** None since that release.
`tests/cosmo/so_probe.c` opens a terminal on each system.

### C99. The libc gives EFAULT for memory that it did not map

**Status:** 5.1.0 and the master branch of 2026-12-24
(`libc/calls/readv.c`, `libc/sock/recv-nt.c` and many other functions). Not
in 4.0.2. Fixed in the release 5.1.0-patched.2 of the fork.

**Effect.** `read()`, `write()`, `open()`, `recv()` and other functions ask
`__kisdangerous()` for each address, and give `EFAULT` when the memory is
not in the list of the libc. Only `mmap()` of the libc makes an entry of
this list. So these functions refuse memory that a program gets from the
system itself: `VirtualAlloc()` on Windows, a raw system call on Linux, and
the `malloc()` of a library that `cosmo_dlopen()` loads.

**Symptom.** On Windows, explorer cannot make an HTTPS request: the `read()`
of the root certificates and the `recv()` of its NIF library give `EFAULT`.
On each system, Erlang can fail to write a binary of a NIF library to a file
or a socket.

**Reproducer.** `tests/cosmo/mem_check.c`.

**Workaround in BEAM.com.** None since that release.
`tests/cosmo/mem_check.c` stays as a check of the libc.

**Fix in the fork.** For an address that the libc does not know,
`__kisdangerous()` asks the system. On Windows, it uses `VirtualQuery()`. On
the other systems, it calls `sigprocmask()` with an operation that does not
exist: the kernel first reads the set of signals at the address, and gives
`EFAULT` for bad memory and `EINVAL` for good memory.

### C100. Windows: a file with another name than `.name` stays hidden

**Status:** 5.1.0 and the master branch of 2026-12-24
(`libc/calls/open-nt.c`). Not in 4.0.2. In the release 5.1.0-patched.2 of
the fork, a program can write such a file again, and `rename()` removes the
attribute. A new file with a dot is still hidden.

**Effect.** A new file with a dot at the start of its name gets the Hidden
attribute of Windows. `rename()` does not remove it. When a program then
opens the file with `O_TRUNC`, `CreateFile()` of Windows gives
`ERROR_ACCESS_DENIED`, because the call does not name the attribute. 4.0.2
has the second part for a file that another program hid.

**Symptom.** Many programs write `.name.tmp`, and then rename it to `name`.
The Explorer does not show the file, and a second write gives `EACCES`:

```erlang
ok = file:write_file(".t", "x"),
ok = file:rename(".t", "t"),
{error, eacces} = file:write_file("t", "y").
```

**Workaround in BEAM.com.** `__wrap_CreateFile()` of `c_src/cosmo/beam_com.c`
makes no file hidden, as a native BEAM. Else the Explorer would not show the
`.gitignore` and the `.formatter.exs` of a new project. A hidden file stays
hidden when a program writes over it. `tests/programs/file_names_check.erl`
checks both.

**Possible upstream fix.** `open()` keeps the Hidden and the System attribute
of a file that exists, and `rename()` and `link()` remove the Hidden
attribute when the new name has no dot at its start.

### C101. NetBSD: readdir() ends too early while another program removes files

**Status:** 5.1.0 (`libc/stdio/dirstream.c`). 4.0.2 has it only in very
large directories.

**Cause.** The kernel of NetBSD gives `EINVAL` for the next read of a
directory when the entry at the place of this read is gone. The buffer of
`readdir()` had 32,768 bytes in 4.0.2, and has 2,904 bytes in 5.1.0. So a
directory with 1,000 files needs about 11 reads, not 1 or 2.

**Symptom.** `readdir()` gives `NULL` with `errno` 22, and the names after
this place do not come. In a test with 1,000 files, of which a second
program removed 500, 26 of 40 scans were not complete (0 of 40 with 4.0.2).
The check "mac_listener (1000 files)" of `tests/run.sh` failed in 1 of 2 runs
of CI: the watcher reported files that still existed as removed.

**Workaround in BEAM.com.** The watcher (`read_names()` of
`c_src/cosmo/beam_com_watch.c`) reads all names before it looks at the
first file, and starts again after an error.

**Possible upstream fix.** A larger buffer.

### C102. Windows: PowerShell stops at once when no console window exists

**Status:** 5.1.0 and the master branch of 2026-12-24
(`libc/proc/creationflags-nt.c`). Not in 4.0.2. Fixed in the release
5.1.0-patched.2 of the fork.

**Cause.** When `GetConsoleWindow()` gives nothing, 5.1.0 starts each new
program with `DETACHED_PROCESS`, so that no window opens for it. The program
then has no console. PowerShell and other programs of .NET stop at once
without a console. A process has no console window when it is a service or a
scheduled task, or when another program starts it with `CREATE_NO_WINDOW`,
as in CI.

**Symptom.** `powershell -Command "Write-Output hi; exit 3"` from a port
gives no output and the status 0.

**Workaround in BEAM.com.** None since that release.
`tests/programs/peer_check.erl` checks PowerShell.

**Fix in the fork.** `__get_creation_flags_nt()` asks for the console with
`GetConsoleCP()`. When this process has a console, also one with no window,
the program gets it. Else the program gets a new console with no window
(`CREATE_NO_WINDOW`). 4.0.2 opened a window in the second case. This change
needs the fix of C103: with this change alone, a program with no console
cannot start a program that calls `execve()`.

### C103. Windows: a program that execve() starts stops with status 31

**Status:** 5.1.0 and the master branch of 2026-12-24
(`libc/calls/ntspawn.c`). In 4.0.2, only when the parent uses another
console. Fixed in the release 5.1.0-patched.2 of the fork.

**Cause.** `execve()` starts a new process, and names the parent of this
process as its parent (`PROC_THREAD_ATTRIBUTE_PARENT_PROCESS`). Windows then
takes the console from the parent: `CreateProcess()` uses the number of the
console handle in this process, and looks for this number in the parent.
Each process that gets its console from its parent has the same number (4).
But the first process of a console has another number, for example 0x6c, and
a process with no console has no such handle. The new process then cannot
connect to a console.

**Symptom.** The new process stops with status 31 (`ERROR_GEN_FAILURE`)
before its first instruction, or its parent gets no status. Each program
that `beam.com` starts from its zip uses `execve()`, for example `cc` and
`make`. Two cases:

- `beam.com` is the first program of its console: a double click, or the
  command of a new tab in Windows Terminal. The build of a C NIF then waits
  with no end.
- The parent has no console. With the fix of C102 alone, this is `sh` in a
  recipe of `make`: `make: *** [Makefile:2: all] Error 31`.

**Workaround in BEAM.com.** None since that release.
`tests/programs/console_check.erl` checks both cases.

**Fix in the fork.** `ntspawn()` makes a handle of the console of this process
in the parent, and gives its number to `CreateProcess()` with
`PROC_THREAD_ATTRIBUTE_PSEUDOCONSOLE`. The new process then has the console
of this process, as after `execve()` on Unix. Windows has this attribute
since Windows 10 1809. `BaseGetConsoleReference()` of `kernelbase.dll` gives
the handle. Without the attribute or the function, `CreateProcess()` does what
it did before.

### C104. Windows: waitpid() right after posix_spawn() has no end

**Status:** 5.1.0 and the master branch of 2026-12-24
(`libc/proc/wait4-nt.c`). Not in 4.0.2. Fixed in the release
5.1.0-patched.2 of the fork.

**Cause.** `posix_spawn()` uses `vfork()`. The child of `vfork()` is first an
event object, and after `execve()` a worker thread of the libc closes the
event and takes the handle of the process. `waitpid()` reads the handle,
makes a semaphore for the signals, and then waits for both. The worker
thread can close the event between these steps. Windows gives the number of
a closed handle to the next object, which is then the semaphore. So
`waitpid()` waits two times for its own semaphore, and not for the child.

**Symptom.** On Windows on ARM64, about 5 of 100 processes that start their
first child wait with no end, although the child stopped. The programs `sh`,
`make` and `cc` of `beam.com` are such processes. On Windows x64, 2,160
chains of processes under load did not show it.

**Workaround in BEAM.com.** None since that release. In the fork,
`waitpid()` waits for its own copy of the handle. With it, 1,200 chains had no
hang.

### C105. Windows: a child is lost after a signal interrupts waitpid()

**Status:** 4.0.2, 5.1.0 and the master branch of 2026-12-24
(`libc/proc/wait4-nt.c`). Fixed in the release 5.1.0-patched.2 of the fork.

**Cause.** The worker thread of the libc does not look at a child while a
thread waits for it with `waitpid(pid)`. When a signal interrupts this
`waitpid()`, nothing tells the worker thread to look at the child again.

**Symptom.** After the child stops, `waitpid(pid, &status, WNOHANG)` gives 0
with no end, and the program gets no `SIGCHLD`.

**Workaround in BEAM.com.** None. We saw this fault only in a test program,
not in BEAM.com. In the fork, `waitpid()` wakes the worker thread when it
stops its wait.

### C106. Windows: fork() fails with EAGAIN when a process has many maps

**Status:** 5.1.0 and the master branch of 2026-12-24
(`libc/intrin/maps.c`). Fixed in the release 5.1.0-patched.3 of the fork.

**Cause.** The libc keeps a list of the memory maps in tables of 64 KiB. The
first table is in the program. For the next ones, Windows selects a low
address, where each new process has its heaps and stacks. `fork()` needs the
table at the same address in the child.

**Symptom.** With 900 maps, 1 or more of 12 calls of `fork()` failed in 10 of
32 processes on Windows on ARM64. With the fix, none failed.

**Workaround in BEAM.com.** None. On Windows, `beam.com` starts its programs
with `posix_spawn()`, which does not copy the memory.

### C107. Windows: a program that another shell starts loses its output

**Status:** 4.0.2, 5.1.0 and the master branch of 2026-12-30
(`libc/intrin/fds.c`, issue 1559 of jart/cosmopolitan). Fixed in the release
5.1.0-patched.3 of the fork.

**Cause.** A program of Cosmopolitan gives its child a list of the open
handles in the variable `_COSMO_FDS_V2`. A program of Cosmopolitan removes the
variable when it starts, but `cmd.exe` and PowerShell do not know it. So they
give it to the programs that they start. The libc of such a program then
closes the handles that Windows gave it for its input and output, and uses the
numbers of the list. These numbers are of another process.

**Symptom.** Two cases, each with the processes `beam.com`, then `cmd.exe` or
PowerShell, then `beam.com` again:

- `cmd /c "beam.com ... > file"` writes an empty file.
- After `Start-Process` of PowerShell, no number of the list is a handle of
  the new process. Windows later gives such a number to a new object. In 14
  of 261 starts of `tests/programs/console_check.erl` this was the end of a
  pipe, and the libc made a copy of it for `kprintf()`. The reader of the pipe
  then waited with no end.

**Workaround in BEAM.com.** None since that release.

**Fix in the fork.** The libc uses a handle of the list only when the process
inherited it. For the input and the outputs, the handle must also be the same
object as the one that Windows gave (`CompareObjectHandles()`). Then two
programs that write to one file continue to use the same position.

### C108. Windows: execve() loses the output with many open files

**Status:** 4.0.2, 5.1.0 and the master branch of 2026-12-24
(`libc/proc/describefds.c`). Fixed in the release 5.1.0-patched.3 of the fork.

**Cause.** `execve()` makes a copy of each open handle in the parent process,
and puts the number of the copy in place of the number in this process. It
compared the input and the outputs with each open file, also after it had
replaced them. The number of a copy can be equal to the number of another
file in this process, and then the output becomes that file.

**Symptom.** With 300 open files, `execve()` of `cmd.exe` lost the output each
time. The programs of Cosmopolitan are not affected, because they read the
list of C107.

**Workaround in BEAM.com.** None. We saw this fault only in a test program,
not in BEAM.com.

### C109. x86_64: a read of thread-local data changes the flags of the CPU

**Status:** 5.1.0 (`libc/sysv/tlsasm.S`, issue 1558 of
jart/cosmopolitan). Fixed in the master branch of 2026-12-26, and in the
release 5.1.0-patched.4 of the fork.

**Cause.** The compilers of cosmocc put a call of `__get_tls_REG()` in
place of a read of `%fs:0`. The read does not change the flags of the CPU,
but the function did. A compiler can put the read between a compare and
its jump. Then the jump goes the wrong way, with no message.

**In BEAM.com.** A scan of the machine code found none of these places in
the emulator (246 calls) and in tailwind.com 0.7.0 (605 calls). A native
NIF object of cosmocc 5.1.0 can have such a place. It calls the function of
`beam.com`, so the fix in `beam.com` is enough for it.

**Workaround in BEAM.com.** None.

### C110. Windows: an empty UDP datagram gives `EINVAL`

**Status:** 4.0.2 and 5.1.0 (`libc/sock/iovec2nt.c`, issue 1561 of
jart/cosmopolitan). The master branch of 2026-12-26 gives no error, but it
does not send the datagram. Fixed in the release 5.1.0-patched.4 of the
fork.

**Cause.** `__iovec2nt()` leaves out each empty buffer. For a send of 0
bytes, it gave Winsock a list of 0 buffers, and `WSASendTo()` refuses that
with `WSAEINVAL`. The fork gives Winsock one empty buffer.

**Symptom.** `gen_udp:send/4` and `socket:sendto/3` of `<<>>` fail with
`einval`. A send with no address, on a connected socket, works:
`c_src/cosmo/beam_com_sock.c` does it (C60).

**Workaround in BEAM.com.** None. `udp_empty()` of
`tests/programs/socket_check.erl` checks it on each system.

### C111. Windows: the programs that one `cmd.exe` starts have one process id

**Status:** 5.1.0 and the master branch of 2026-12-30
(`libc/runtime/winmain.greg.c`, a comment in issue 1559 of
jart/cosmopolitan). Fixed in the release 5.1.0-patched.5 of the fork.

**Cause.** It is the same as in C107, with the variable `_COSMO_PID`. A
program of Cosmopolitan gives its child the process id in this variable.
`cmd.exe` does not know the variable, and gives it to each program that it
starts.

**Symptom.** `beam.com` starts `cmd.exe`, and `cmd.exe` starts two programs.
Then `getpid()` gives the same number in both programs, the number of
`cmd.exe`. They also share the file of their signals.

**Workaround in BEAM.com.** None.

**Fix in the fork.** The variable `_COSMO_PPID` has the process id that
Windows gives the parent. The libc uses `_COSMO_PID` only when this id is the
id of its real parent. After `execve()` in a program of `cmd.exe`, the old
process stays and is the parent, so the variable now has the id of that
process. Before, it had 0.

### C112. Windows: fstat() changes the position in a file of another program

**Status:** 4.0.2, 5.1.0 and the master branch of 2026-12-30
(`libc/calls/winexec.c`, pull request 1563 of jart/cosmopolitan). Fixed in
the release 5.1.0-patched.5 of the fork.

**Cause.** `fstat()` reads the first two bytes of a file, to know if it is a
program. When another program such as `cmd.exe` opened the file, this read
moves the position in the file. Both programs share that position.

**Symptom.** In `(first.com & findstr x) < file`, `findstr` does not get the
first two bytes when `first.com` calls `fstat()` for its input.

**Workaround in BEAM.com.** None.

### C113. Linux: pledge() allows more than its promises say

**Status:** 4.0.2 and 5.1.0 (`libc/calls/pledge-linux.c`). Fixed in the master
branch of 2026-12-30, and in the release 5.1.0-patched.5 of the fork.

**Cause.** Two faults in the filters for the kernel:

- The filter of `setsockopt()` checks the level and the number of an option
  each on its own. So a number of one level was allowed at each level.
- A jump of the filter of `open()` for the promise "cpath" went to the
  instruction that allows the call.

**Symptom.** A program with `--allow-net` could set options of a socket that
are not in the list, for example `SO_ATTACH_FILTER`: it has the number of
`IPV6_V6ONLY`. With "cpath" alone, a program could open a file that exists.
`beam.com` always gives "rpath" and "wpath" too, and the rules for the paths
are Landlock rules. So the second fault had no effect there.

**In BEAM.com.** The options `tos`, `ttl` and `keepcnt` of `inet` worked only
because of the first fault. The fork has them in the list, and a program can
also read them, and `keepintvl`. `packetopts` of
`tests/programs/sandbox_check.erl` checks this.

### C114. Windows: kill() has no effect on a program that is not of Cosmopolitan

**Status:** 5.1.0 and the master branch of 2026-12-30
(`libc/proc/kill-nt.c`). The second fault is in 4.0.2 too. Fixed in the
release 5.1.0-patched.5 of the fork.

**Cause.** The libc writes a signal into a file in `C:\ProgramData\cosmo`,
and the libc of the other program reads it. Since 5.0.0, `posix_spawn()`
makes this file for each child, also for a program that does not read it.
`kill()` then gives 0, and nothing occurs.

**Symptom.** `SIGTERM` does not end a child such as `ping.exe` or `cmd.exe`.
And `kill(PID, 0)`, which only asks if a process exists, ends the process
when PID is its number of Windows.

**Workaround in BEAM.com.** None.

**Fix in the fork.** Windows refuses to shorten a file while a process maps
it. So `kill()` can find if the child reads its file. If not, it uses
`TerminateProcess()`, as 4.0.2 did. Without this fix, the fix of C111 would
make `kill()` of `cmd.exe` worse: a program in `cmd.exe` got the signal only
because it had the process id of `cmd.exe`.

### C115. Windows: `program >> file` writes over the start of the file

**Status:** 4.0.2, 5.1.0 and the master branch of 2026-12-30
(`libc/intrin/fds.c`). Fixed in the release 5.1.0-patched.5 of the fork.

**Cause.** The libc keeps its own position for each open file. For an input
or an output that another program opened, it started at 0. For `>>`,
`cmd.exe` opens the file and moves the position of the handle to the end.

**Symptom.** After `echo first>f` and `beam.com ...>>f` in `cmd.exe`, the
output of `beam.com` replaces the start of the file. In
`(echo first& beam.com ...)>f`, it replaces the output of `echo`. Two programs
in `(a & b)<f` both read the start of the file.

**Workaround in BEAM.com.** None.

**Fix in the fork.** The libc starts at the position of the handle.

**What stays.** A file that a program of Cosmopolitan opened has no position
in its handle. `cmd.exe` cannot write to it with `echo` ("The parameter is
incorrect"), and a program that Python starts with `subprocess` begins at 0.

## WAMR (WebAssembly Micro Runtime)

Seen with WAMR 2.4.5 and its `cosmopolitan` platform, in a fat (x86_64 +
aarch64) build with `cosmocc`.

### W1. The `cosmopolitan` platform must not write the GS base

**Symptom.** The first call into WebAssembly works, and the next call to
`printf()` crashes in `pthread_mutex_lock()` (Cosmopolitan's TLS).

**Cause.** On x86_64, WAMR writes the GS base register (`wrgsbase`,
`os_writegsbase()`, unless `WASM_DISABLE_WRITE_GS_BASE=1`). Cosmopolitan
keeps its thread-local storage pointer in `%gs` (`libc/thread/tls.h`).

**Workaround in BEAM.com.** `-DWASM_DISABLE_WRITE_GS_BASE=1`.

**Possible upstream fix.** Set `WASM_DISABLE_WRITE_GS_BASE=1` in the
`cosmopolitan` platform (`platform_internal.h` or
`shared_platform.cmake`).

### W2. `invokeNative_general.c` only works on 32-bit targets

**Symptom.** A WASI call (`fd_write`) crashes in
`wasm_runtime_get_wasi_ctx()` with `WAMR_BUILD_INVOKE_NATIVE_GENERAL=1`
on x86_64.

**Cause.** The generic trampoline passes the arguments as 32-bit words,
so the 64-bit `exec_env` pointer becomes two arguments.

**Workaround in BEAM.com.** The assembly trampolines
(`invokeNative_em64.s`, `invokeNative_aarch64.s`), selected with `#if`
as in `invokeNative_osx_universal.s`.

**Possible upstream fix.** Refuse `WAMR_BUILD_INVOKE_NATIVE_GENERAL` on
64-bit targets in CMake, or make the C version pass `uint64` words there.

### W3. A fat build needs the target to follow the compiler

**Symptom.** With `WAMR_BUILD_TARGET=X86_64`, CMake adds x86-only flags
(`-mindirect-branch-register`), which the aarch64 compiler of `cosmocc`
refuses, and `BUILD_TARGET_X86_64` is also defined for the aarch64 half.

**Workaround in BEAM.com.** BEAM.com compiles the WAMR sources with its
own flags, and a forced-include header defines `BUILD_TARGET_X86_64` or
`BUILD_TARGET_AARCH64` from `__x86_64__` and `__aarch64__`.

**Possible upstream fix.** A "universal" target for the `cosmopolitan`
platform, as for macOS universal binaries.

### W4. The AOT relocations of aarch64 need `BUILD_TARGET`

**Symptom.** `core/iwasm/aot/arch/aot_reloc_aarch64.c` does not compile:
`'BUILD_TARGET' undeclared`.

**Cause.** `get_current_target()` uses the string `BUILD_TARGET`, which
only the CMake files of WAMR define (`config_common.cmake`). A build with
its own flags (W3) does not have it. The x86_64 file does not use it.

**Workaround in BEAM.com.** `c_src/wasm/wamr_target.h` defines
`BUILD_TARGET` as `"X86_64"` or `"AARCH64"`, from the CPU of the
compiler. `c_src/wasm/aot_reloc.c` includes the relocation file of that
CPU.

**Possible upstream fix.** A default for `BUILD_TARGET` from the
`BUILD_TARGET_*` macros in `config.h`.

### W5. AOT code on macOS arm64 needs `MAP_JIT` in a Cosmopolitan build

**Status:** WAMR 2.4.5. CI runs the AOT file of `nif_check` on macOS
arm64.

**Cause.** macOS on Apple silicon runs new machine code only from memory
with `MAP_JIT`, and a thread changes its access with
`pthread_jit_write_protect_np()`. `posix_memmap.c` and the AOT loader do
this under `__APPLE__`. `cosmocc` does not define `__APPLE__`: the OS is
known only at run time (`IsXnuSilicon()`), as for the JIT of ERTS (O13).

**Workaround in BEAM.com.**
[`patches/wamr/0001-cosmopolitan-aarch64-jit.patch`](../patches/wamr/0001-cosmopolitan-aarch64-jit.patch):
with `IsXnuSilicon()`, `os_mmap()` adds `MAP_JIT` to executable memory,
and `os_thread_jit_write_protect_np()` calls `__jit_begin()` and
`__jit_end()` of Cosmopolitan.

**Possible upstream fix.** Run-time checks in the `cosmopolitan`
platform: `MAP_JIT` in `os_mmap()`, the write protection in
`os_thread_jit_write_protect_np()`, and the cache flush in
`os_icache_flush()`, as `patches/otp/0002-jit.patch` does for asmjit.

### W6. `os_icache_flush()` does nothing on aarch64 out of macOS

**Status:** WAMR 2.4.5 (`core/shared/platform/common/posix/posix_memmap.c`).

**Cause.** The function calls `sys_icache_invalidate()` on macOS, and
does nothing on other systems. On Linux this works: the kernel makes the
caches agree when a page becomes executable, and the AOT loader makes
the code executable after it writes it. Other aarch64 systems are not
known.

**Workaround in BEAM.com.** The same patch as W5: `os_icache_flush()`
calls `__builtin___clear_cache()` on aarch64 (Cosmopolitan's
`__clear_cache()` calls `sys_icache_invalidate()` on macOS).

**Possible upstream fix.** `__builtin___clear_cache()` on aarch64 when
the system is not macOS.

### W7. An AOT file does not record its bounds checks

**Status:** WAMR 2.4.5 (`wamrc`, `aot_loader.c`).

**Effect.** `wamrc` compiles without software bounds checks by default
on 64-bit targets: the code then needs the guard pages of a runtime with
hardware bounds checks. A runtime without them (as BEAM.com, built with
`WASM_DISABLE_HW_BOUND_CHECK=1`) loads such a file with no error, and an
access out of the linear memory can then write other memory. The file
has no flag for it, so the loader cannot refuse it.

**Workaround in BEAM.com.** [`NIFS.md`](NIFS.md) tells to compile the
AOT files with `--bounds-checks=1` (and with `--cpu` for a generic CPU).

**Possible upstream fix.** A feature flag for the bounds checks in the
target information of the AOT file, which the loader compares with the
runtime.

### W8. `wasm_runtime_call_indirect()` does not set the thread of the call

**Status:** WAMR 2.4.5, without hardware bounds checks.

**Effect.** `wasm_runtime_call_wasm()` sets the thread and the native
stack bound of the execution environment at each call
(`wasm_exec_env_set_thread_info()`). `wasm_runtime_call_indirect()` does
not. One execution environment that many threads use, one at a time,
then checks the stack of another thread.

**Workaround in BEAM.com.** `c_src/wasm/nif_wasm.c` calls
`wasm_exec_env_set_thread_info()` (a function of
`core/iwasm/common/wasm_exec_env.h`, not of `wasm_export.h`) before each
call.

**Possible upstream fix.** The same call in `call_indirect()`, or a
public function for it.

### W9. AOT code for aarch64 uses x28 and x18

**Status:** WAMR 2.4.5 (`wamrc`, LLVM 18), in a Cosmopolitan build.

**Symptom.** The AOT code of a module uses x28 and x18 as normal
registers: 42 and 201 times in the code of `nif_check`, 11,231 and 4,548
times in the code of SQLite. Cosmopolitan keeps its thread pointer in
x28 (C22), so a call from that code into the runtime (an `enif_*`
import, for example) uses a wrong thread pointer. macOS can change x18
at any time.

**Workaround in BEAM.com.** [`NIFS.md`](NIFS.md) tells to compile the
aarch64 AOT files with `--cpu-features=+reserve-x18,+reserve-x28`. Then
the code does not use them.

**Possible upstream fix.** In WAMR: a check of the target features of an
AOT file against the platform, or a default of `wamrc` for a
`cosmopolitan` target. In Cosmopolitan: document that code from another
compiler must reserve x28.

### W10. Each growth of a linear memory copies all the memory

**Status:** WAMR 2.4.5 (`wasm_enlarge_memory_internal()`), without
hardware bounds checks.

**Symptom.** The concurrent test of lazy_html as a NIF library in
WebAssembly (16 processes, 50 rounds each) took 15.9 s with the AOT
file; the native NIF takes 110 ms. All the samples of gdb were in
`memory.grow`, in `os_mremap()`, in `memcpy()`.

**Cause.** Without hardware bounds checks, WAMR maps only the current
size of a linear memory. A growth maps new memory and copies all the
memory (`os_mremap()`; with `WASM_HAVE_MREMAP=0`, as in a Cosmopolitan
build, always). The `malloc` of Zig grows the memory by 64 KiB at a
time, so the copies grow with the square of the size. In a NIF library,
they run in the lock of the library, and the other processes wait.

**Workaround in BEAM.com.**
[`patches/wamr/0002-reserve-linear-memory.patch`](../patches/wamr/0002-reserve-linear-memory.patch):
with `BEAM_COM_RESERVE_LINEAR_MEMORY`, a linear memory of wasm32 has its
maximum size in virtual memory from the start (with no access after its
pages), and a growth makes the next pages accessible, as with hardware
bounds checks. The test then takes 0.5 s. Only on Linux, macOS, FreeBSD
and NetBSD: on Windows a mapping takes its whole size from the commit
limit, and on OpenBSD from the data size limit. On Windows and OpenBSD,
the mapping has the page count rounded up to a power of two: a growth
inside it copies nothing, and a growth past it maps twice the pages and
copies once. The test then takes 0.6 s.

**Possible upstream fix.** An option of WAMR to reserve the maximum size
without hardware bounds checks, and a capacity that doubles at each
copy.

### W11. `wasm_runtime_call_indirect()` checks no type

**Status:** WAMR 2.4.5.

**Effect.** `wasm_runtime_call_indirect(exec_env, element, argc, argv)`
calls the function of an element of table 0 with no check of its type.
The interpreter checks only that `argc` has the cells of the
parameters, and writes all the results into `argv`: a function with
four `i32` results writes past an `argv` of three cells. AOT code reads
all its parameters from `argv`, also past `argc`. In a NIF library in
WebAssembly, a module gives the table index of each callback (a NIF, a
destructor, the function of `enif_schedule_nif`), so a module of an
other type wrote the stack of the VM (the test showed "stack smashing
detected"). `wasm_table_get_func_inst()` and `wasm_func_get_*()` give
the type of an element, but only for a table with an export, and the
table of a module of wasm-ld has none.

**Workaround in BEAM.com.**
[`patches/wamr/0003-indirect-func-type.patch`](../patches/wamr/0003-indirect-func-type.patch):
`wasm_runtime_get_indirect_func_type()` gives the type of the function
of an element of table 0, for the interpreter and AOT code.
`c_src/wasm/nif_wasm.c` calls only a function with `i32` parameters, one
for each argument of the call, and at most one `i32` result. Else the
call traps with "indirect call type mismatch". The exports that it calls
(`nif_init`, the allocator, `chdir`) have their types checked with
`wasm_func_get_*()`.

**Possible upstream fix.** A public function for the type of a table
element without an export, or a `wasm_runtime_call_indirect()` that
takes the expected type, as the `call_indirect` instruction does.

## Erlang/OTP

These are small, general changes. They help any unusual libc or
toolchain, not only Cosmopolitan.

### O1. `FP16_FROM_FP64` depends on a compiler helper

`erts/emulator/beam/erl_bits.c` casts a signed integer directly to
`_Float16`. On x86_64 GCC does this through `long double` and calls
`__truncxfhf2`, which some runtime libraries do not have.
`((_Float16) (double) (x))` gives the same result for these values.

### O2. `zstd.mk` always compiles the x86_64 assembly file

`erts/emulator/zstd/zstd.mk` adds `huf_decompress_amd64.S` on all
targets except win32. zstd already supports `-DZSTD_DISABLE_ASM`, but
the makefile ignores it. Fix: do not add the file when `CFLAGS` has
`ZSTD_DISABLE_ASM`, or add a configure option.

### O3. `ERTS_LOW_WRITE` should be optional

`ERTS_WRITE_UNLIKELY()` in `sys.h` puts variables in a custom section.
Some linkers and linker scripts do not handle custom sections (see C1).
A configure option or a `#ifndef ERTS_NO_LOW_WRITE_SECTION` guard would
help.

### O4. Configure selects clock ids that only compile

`make/autoconf/otp.m4` tests clock ids (`CLOCK_HIGHRES CLOCK_UPTIME
CLOCK_MONOTONIC`...) with a compile/link test. When not cross
compiling, an `AC_RUN_IFELSE` test that calls `clock_gettime()` would
not select an id that fails at run time (see C4).

### O5. Kernel poll: kqueue is selected when only the header is there

With Cosmopolitan, `sys/event.h` exists, so configure selects kqueue.
It works only on BSD and macOS. A run test (when not cross compiling)
would select the correct back-end.

### O6. `inet_drv.c` stops with `#error` for an unknown `sendfile()`

When configure finds `sendfile()` but the OS macros are not Linux, BSD
or Solaris, `inet_drv.c` stops with `#error "Unsupported sendfile
syscall"`. It could use the fallback without `sendfile()` (the same as
when `HAVE_SENDFILE` is not defined).

### O7. `ei_resolve.c` selects the `gethostbyname_r` variant by OS macros

`lib/erl_interface/src/connect/ei_resolve.c` uses `__GLIBC__`,
`__linux__` and FreeBSD macros to select the glibc-style
`gethostbyname_r` (6 arguments). A configure test of the signature
would work with musl, Cosmopolitan and other libcs.

### O8. A sub-configure failure does not stop the top-level configure

With `--disable-parallel-configure`, `erts/configure` failed (`exit 1`
in `erts/config.log`), but the top-level `./configure` exited with 0
and printed only the "APPLICATIONS DISABLED" table. The next `make`
then used an old `config.status`. [`scripts/steps.sh`](../scripts/steps.sh) checks
`erts/config.log` for this reason. The top-level configure should stop
when the ERTS configure fails.

### O9. Link the helper programs into one binary (idea)

BEAM.com links `erl_child_setup` and `inet_gethost` into the emulator
and selects the program by `argv[0]`. A small ERTS hook for "the path
of the helper programs" (instead of `BINDIR/name`) would make
single-file runtimes possible without patches to `sys_drivers.c` and
`erl_child_setup.c`. The same hook could start a port program whose file
is in an archive of the runtime: BEAM.com starts each other program of
`/zip` from a memfd or from a copy in the cache
(`beam_com_exec_helper()`, "priv files as real files" in `PROGRAMS.md`).

### O10. `inet_db` discards added name servers when `/etc/resolv.conf` is missing

**Status:** OTP 29.1.1, `lib/kernel/src/inet_db.erl` and
`inet_config.erl`. Seen in BEAM.com on Windows (`os:type()` is
`{unix, windows}` and there is no `/etc/resolv.conf`), but the code is
the same on any Unix without that file.

**Reproducer** (any Unix, as root: `mv /etc/resolv.conf /tmp/`):

```erlang
inet_db:set_lookup([dns]),
inet_db:add_ns({8,8,8,8}),
inet_db:res_option(nameservers),            % [{{8,8,8,8},53}]
inet_res:resolve("www.erlang.org", in, a),  % {error,nxdomain}, nothing is sent
inet_db:res_option(nameservers).            % []
```

**Cause.** `inet_config:init/0` sets `resolv_conf_name` to
`/etc/resolv.conf` for every `{unix, _}`. `inet_res` calls
`inet_db:res_update_conf/0` before each lookup (in `make_options/1`,
before it reads `nameservers`). In `inet_db:handle_update_file/7`, when
`erl_prim_loader:read_file_info(File)` fails, the code takes the
"No file - clear content" branch and parses an empty binary, which
sends `{replace_ns, []}` and `{replace_search, []}`: the servers added
with `inet_db:add_ns/1` (or `{nameserver, IP}` in an inetrc) are gone,
and `inet_res:res_query/5` answers `{error, nxdomain}` for an empty
`nameservers` list without a query. This repeats every
`?RES_FILE_UPDATE_TM` (5 s).

**Workaround in BEAM.com.** `{resolv_conf, ""}.` in the inetrc, before
the `{nameserver, _}` entries. An empty file name deletes the monitor
(`handle_set_file/7`), and `inet_config` then does not set the default
name because `inet_db:res_option(resolv_conf)` is no longer `undefined`.

**Possible upstream fix.** In `handle_update_file/7`, when the file
does not exist and never existed (`Finfo =:= undefined`), keep the
current content instead of replacing it with the parse of `<<>>`; or
only clear when a file that was read earlier disappears. Documenting
`{resolv_conf, ""}` as the way to turn the monitor off would also help.

### O11. The static NIF libraries are made two times at the same time with `make -j`

**Status:** OTP 29.1.1, `erts/emulator/Makefile.in`. Seen in CI with
`--enable-static-nifs` (crypto and asn1) and `make -j4`. It does not
occur on each build.

**Symptom.**

```
 CC	../priv/obj/x86_64-pc-linux-gnu/aead_static.o
 CC	../priv/obj/x86_64-pc-linux-gnu/aead_static.o
...
../priv/obj/x86_64-pc-linux-gnu/algorithms_static.o: open failed with No such file or directory
make[8]: *** [x86_64-pc-linux-gnu/Makefile:235: ...algorithms_static.o] Error 1
```

**Cause.** The rule `$(STATIC_NIF_LIBS) $(STATIC_DRIVER_LIBS):` has
more than one target and no prerequisites. For make, this is one rule
for each target, so with `-j` it runs the recipe (`make -C lib
static_lib`, which makes all the libraries) once for each library at
the same time. The two runs write the same object files.

**Fix in BEAM.com.** A grouped target (`&:`, GNU make 4.3 and later):
the recipe runs once and makes all the targets.

**Possible upstream fix.** The same grouped target, or one stamp file
as the target of the recipe, with the libraries depending on it (this
also works with older make).

### O12. The `erl_child_setup` child keeps the socket end of the emulator

**Status:** OTP 29.1.1, `erts/emulator/sys/unix/sys_drivers.c`
(`forker_start()`). Seen with BEAM.com on macOS (arm64 and x86_64).

**Symptom.** After each program run, `erl_child_setup` stayed, with
PPID 1 (50 processes after one test run on the CI runner). Linux and
the BSDs did not show this.

**Cause.** `forker_start()` makes a socket pair, forks, and in the
child moves `fds[1]` to fd 3 and executes `erl_child_setup`. The child
does not close `fds[0]`, the end of the emulator. `erl_child_setup`
exits when it reads EOF on fd 3, which comes only when all copies of
`fds[0]` are closed. Upstream, `erl_child_setup` calls `closefrom(4)`
first, which closes the copy. On macOS under Cosmopolitan the copy
stayed open anyway. (The cause is not known: Cosmopolitan's `closefrom()`
closes each fd up to `RLIMIT_NOFILE` on XNU, and the `execve()` of an
APE file on XNU goes through the APE loader.)

**Fix in BEAM.com.** The child closes `fds[0]` (and the original
`fds[1]`) before it executes `erl_child_setup`. After this, no process
stays on any platform. `tests/run.sh` fails when a process of the tests
is still running at the end.

**Possible upstream fix.** The same two `close()` calls. They do not
depend on `closefrom()` or on the `/dev/fd` loop, and they cost
nothing.

### O13. The JIT selects its backend and the macOS code at compile time

**Status:** OTP 29.1.1 (`erts/configure.ac`, `emulator/Makefile.in`,
`beam/jit/beam_jit_main.cpp`, asmjit `core/virtmem.cpp`).

**Symptom.** One file cannot have both JIT backends, and on macOS arm64
the JIT would use code for Linux: no `MAP_JIT`, no per-thread write
permission, no `sys_icache_invalidate()`.

**Cause.** configure picks one `JIT_ARCH` from the host CPU, and the
generated tables and the backend files are made for that one. The macOS
code is under `#if defined(__APPLE__)`, which cosmocc does not define
(the OS is known only at run time).

**Fix in BEAM.com** (`patches/otp/0002-jit.patch`):

- `JIT_ARCH=fat` (when `BEAM_COM_FAT_JIT=yes`): the Makefile makes the
  opcode tables and `beam_asm_global.hpp` once for each backend
  (`$(TTF_DIR)/jit-x86`, `jit-arm`), with small wrapper files that
  include the backend of the compiler pass (`beam/jit/fat`). asmjit is
  compiled with both backends; `ASMJIT_NO_FOREIGN` makes the files of
  the other CPU empty.
- Run-time checks (`IsXnuSilicon()`) where upstream checks `__APPLE__`:
  single-mapped memory with `MAP_JIT`, Cosmopolitan's `__jit_begin()` and
  `__jit_end()` for the write permission, and `__clear_cache()` (which
  calls `sys_icache_invalidate()` on macOS).

**Possible upstream fix.** A configure option for more than one backend
is not likely to be useful upstream. The run-time checks could be
upstream as "if the OS is not known at compile time" hooks.

### O14. The ARM cache checks run only on an ARM host

**Status:** OTP 29.1.1 (`make/autoconf/otp.m4`, `ETHR_CHK_GCC_ATOMIC_OPS`).

**Symptom.** In a fat build, configured on x86_64, the aarch64 half
has `ETHR_HAVE_GCC_ASM_ARM_{ISB_SY,DC_CVAU,IC_IVAU}_INSTRUCTION` set to
0, and the ARM JIT cannot clear the instruction cache.

**Cause.** The checks run only when `host_cpu` is ARM, and cache
variables cannot turn them on.

**Fix in BEAM.com.** With `BEAM_COM_FAT_JIT=yes`, the three values are 1.
They are used only in code for ARM, so the x86_64 half does not change.

### O15. ERTS tries to open /dev/null forever

**Status:** OTP 29.1.1 (`erts/emulator/sys/unix/sys.c`, `erts_sys_pre_init()`).

**Symptom.** In a sandbox that forbids `/dev/null` (a pledge without
`rpath`, or unveil rules without `/dev/null`), the emulator uses 100% of
one CPU and never starts.

**Cause.** `while (fd < 3) fd = open("/dev/null", O_WRONLY);` has no exit
when `open()` fails.

**Fix in BEAM.com.** The loop stops when `open()` fails.

**Possible upstream fix.** The same.

### O16. ERTS does not check fork() when it starts erl_child_setup

**Status:** OTP 29.1.1 (`erts/emulator/sys/unix/sys_drivers.c`,
`forker_start()`).

**Symptom.** When `fork()` is not allowed (a pledge without `proc`), the
emulator stops at start: "Failed to write to erl_child_setup" and a crash
dump.

**Cause.** `forker_start()` does not check the result of `fork()`. The
emulator keeps the socket to a helper that was never started, and the
first write fails.

The same happens when `socketpair(AF_UNIX)` fails (an emulator without
sockets, such as Blink in WebAssembly): "Could not open unix domain
socket in spawn_init" and an abort.

**Fix in BEAM.com.** When `socketpair()` or `fork()` fails, the emulator
runs without `erl_child_setup` (as on Windows): `open_port/2` for a program returns
the error of `fork()`. The launcher also makes kernel use its own DNS
client then, because the native resolver is a port program and kernel
halts when it cannot start it.

**Possible upstream fix.** Check the result of `fork()`, and let the
emulator run without port programs.

### O17. asn1ct: the file names and the include name do not match

**Status:** OTP 29.1.1 (`lib/asn1`, `asn1ct:compile/2`).

**Symptom.** `pair.asn1` with the ASN.1 module `Pair` gives `pair.erl`
and `pair.hrl`, but `pair.erl` has `-module('Pair')` and
`-include("Pair.hrl")`. On a file system that is case-sensitive (Linux,
the BSDs), the include is not found, and the compiler rejects the module
name, which is not the file name.

**Cause.** The output files are named after the input file, and the
code after the ASN.1 module.

**Workaround in BEAM.com.** `beam.com INPUT -o OUTPUT` renames the `.erl` and
`.hrl` files after the module.

**Possible upstream fix.** Name the output files after the ASN.1 module,
or write the include with the name of the file.

### O18. asn1ct hangs when the output directory does not exist

**Status:** OTP 29.1.1 (`lib/asn1/src/asn1_db.erl`).

**Symptom.** `asn1ct:compile(File, [{outdir, "out"}])` without a
directory `out` does not return. An error report shows
`{badmatch,{error,{file_error,"out/pair.asn1db...#temp",enoent}}}` in the
`asn1_db` process, and the caller waits for it forever.

**Workaround in BEAM.com.** The builder makes the directory first.

**Possible upstream fix.** Return an error to the caller when the
database process fails.

### O19. code:del_path/1 does not remove a path with ".."

**Status:** OTP 29.1.1 (`code_server`), with Elixir 1.20.4.

**Symptom.** After `code:add_patha("/zip/bin/../lib/eex-1.20.4/ebin")`,
`code:del_path("/zip/bin/../lib/eex-1.20.4/ebin")` removes
`/zip/lib/eex-1.20.4/ebin` (when it is in the path too), and the path
with ".." stays.

**Cause.** `del_path/1` normalizes the name that it gets, but the path
keeps the name as it was added.

**Effect.** Mix removes the paths of the applications that a project
does not need before it compiles (`Code.delete_paths/1`). The scripts of
Elixir add the Elixir applications with ".." (`-elixir_root
"$SCRIPT_PATH"/../lib`), so Mix never removes them, and some tasks
depend on this: `mix ecto.migrate` starts `ecto_sql` (which needs `eex`)
after Mix has compiled a dependency, and before it runs `app.config`.
With clean paths (as in beam.com) the start fails:
`{error, {eex, {"no such file or directory", "eex.app"}}}`.

**Workaround in BEAM.com.** The tools add `eex`, `ex_unit`, `logger` and
`mix` once more with ".." (`elixir_paths()` in `c_src/cosmo/beam_com.c`).

**Possible upstream fix.** In OTP, compare the normalized names in
`del_path/1`. In ecto_sql, run `app.config` (or `loadpaths`) before the
start of `ecto_sql` in `ecto.migrate`.

### O20. A driver's start function is called with the wrong type

**Status:** OTP 29.1.1 (`erts/emulator/beam/io.c`, `erts_open_driver()`).

**Symptom.** ERTS compiled to WebAssembly stops at the first
`open_port/2` of a normal driver: "function signature mismatch".

**Cause.** `erts_driver_t` has one type for `start`, with 3 arguments
(`SysDriverOpts *`), and `erts_open_driver()` calls every driver so. The
start function of a normal driver (`ErlDrvEntry`, `inet_drv` and the
others) has 2 arguments. This is undefined behavior in C; native code
accepts it, but WebAssembly checks the type of each indirect call.

**Fix in the WebAssembly spike.** Call the start of a driver that is not
a system driver (`fd`, `spawn`, `forker`) with 2 arguments.

**Possible upstream fix.** Keep a flag or a second pointer for the
system drivers, and call each kind with its own type.

### O21. The signal dispatcher thread needs a blocking `read()`

**Status:** OTP 29.1.1 (`erts/emulator/sys/unix/sys.c`,
`signal_dispatcher_thread_func()`).

**Symptom.** With Emscripten: "signal-dispatcher thread got unexpected
error: eagain".

**Cause.** The thread reads the signal pipe with a blocking `read()`,
and stops ERTS on any error but `EINTR`. The pipes of Emscripten do not
block.

**Fix in the WebAssembly spike.** On `EAGAIN`, wait with `poll()` (which
suspends the green thread), then read again.

**Possible upstream fix.** Accept `EAGAIN` and wait with `poll()`; or no
signal dispatcher on a platform without signals.

### O22. `process_main` never returns, so V8 keeps it in baseline code

**Status:** OTP 29.1.1 (`erts/emulator/beam/emu/beam_emu.c`,
`erts/emulator/beam/erl_process.c`).

**Symptom.** ERTS compiled to WebAssembly runs Erlang code 3 to 5 times
slower than the native interpreter, and the speed does not become
better after a long run.

**Cause.** The interpreter loop (`process_main()`) is called one time
and then runs for the full life of the scheduler. V8 compiles each
WebAssembly function first with its baseline compiler (Liftoff), and
uses the optimized code (TurboFan) only at the next call of the
function. V8 has no on-stack replacement for WebAssembly. Thus the
interpreter stays in baseline code.

**Fix in the WebAssembly spike.** `process_main()` returns at the end of
each time slice (at `do_schedule1`), and keeps the current process in
two new fields at the end of `ErtsSchedulerData`. The scheduler thread
calls it again in a loop, and it continues at a new label. A fold test
went from 4.8 s to 1.2 s (the native interpreter: 0.85 s).

**Possible upstream fix.** An option for the emulator loop to return to
its caller at each schedule. It can help other engines that compile
functions in tiers.

### O23. `--disable-security-hardening-flags` also removes the safety flags

**Status:** OTP 29.1.1 (`erts/configure.ac`).

**Symptom.** ERTS compiled with Emscripten and
`--disable-security-hardening-flags` fails at random with "memory access
out of bounds" (for example, in Elixir code evaluation).

**Cause.** The same configure block adds `-fno-strict-aliasing`,
`-fno-strict-overflow` and `-fno-delete-null-pointer-checks`. ERTS needs
these flags to be correct, not to be hard to attack. When the option
removes the block, clang optimizes code that breaks the aliasing rules.

**Workaround.** Put the three flags in `CFLAGS` again.

**Possible upstream fix.** Keep the three flags out of the hardening
block, so that the option removes only the hardening flags.

### O24. `load_nif/2` can only open dynamic libraries

**Status:** OTP 29.1.1 (`erts/emulator/beam/erl_nif.c`, `erts_load_nif()`).

**Effect.** A program with no `dlopen()` (one static file, as BEAM.com)
can load only the static NIFs that it links. There is no way to give
ERTS a NIF entry from another loader.

**Workaround in BEAM.com.** `patches/otp/0003-wasm-nif.patch`:
`erts_load_nif()` calls the hook `erts_wasm_nif_open` before it opens a
dynamic library. `c_src/wasm/nif_wasm.c` sets it, and gives the entry of
a NIF library in WebAssembly ([`NIFS.md`](NIFS.md)). The same patch
gives `erl_nif.h` a branch for `__wasm__`: each `enif_*` function is an
import of `env`, and `ERL_NIF_INIT` exports `nif_init`, an allocator and
`chdir`. That branch is not for Emscripten (`__EMSCRIPTEN__`): ERTS
itself is in WebAssembly there, and defines the `enif_*` functions.
`wasm/erts/build.sh` applies the same patch to the WebAssembly runtime of
`--target wasm32`.

ERTS can refuse the entry after the hook, before the `load` callback: an
upgrade (new code while the old code has the library), or a bad library
(a version, a module name or a function that does not match). Nothing
then freed the library: each such `load_nif/2` kept a WebAssembly module
and its linear memory (4 GiB of address space on Linux; 20 refused loads
added 80 GiB). The same patch adds the hook `erts_wasm_nif_close`, which
`erts_load_nif()` calls with the entry of `erts_wasm_nif_open` on its
error path. `nif_wasm.c` frees the library when its `load` callback did
not run (when it ran and failed, `nif_load()` freed it).

**Possible upstream fix.** Not likely as it is. A general form could be
a documented hook for "a NIF entry from another loader", used by
embedded or single-file runtimes, with a close of an entry that ERTS
refuses.

### O25. httpc does not limit a body with no length

**Status:** OTP 29.1.1 (`lib/inets/src/http_client/httpc_handler.erl`,
`handle_http_body/2`).

**Symptom.** With the request option `{max_body_size, Max}`, httpc
refuses a body whose `Content-Length` is more than `Max`, and a chunk
that is larger than `Max`. A body with no `Content-Length` and no chunks
(it ends when the server closes the connection) has no limit. httpc
streams only the body of a 200 or a 206, so the client cannot stop the
body of another status either.

**Cause.** `handle_http_body/2` takes the length from `Content-Length`,
and a body with no `Content-Length` has the length -1. The check
`Length =< MaxBodySize` is true for -1, so httpc reads to the close.

**Reproducer.** In the Erlang shell: a server that sends an endless body
with the status 500. On Linux x86_64, the request gives
`{error, timeout}` after 5 s, and the memory of the VM grows by about
1 GB.

```erlang
{ok, L} = gen_tcp:listen(0, [binary, {active, false}, {ip, {127,0,0,1}}]),
{ok, Port} = inet:port(L),
spawn(fun() ->
          {ok, S} = gen_tcp:accept(L),
          {ok, _} = gen_tcp:recv(S, 0),
          ok = gen_tcp:send(S, "HTTP/1.1 500 Error\r\nConnection: close\r\n\r\n"),
          Part = binary:copy(<<0>>, 65536),
          Send = fun F() -> case gen_tcp:send(S, Part) of ok -> F(); _ -> ok end end,
          Send()
      end),
ok = inets:start(),
httpc:request(get, {"http://127.0.0.1:" ++ integer_to_list(Port) ++ "/", []},
              [{timeout, 5000}], [{max_body_size, 1024}]).
```

**Workaround in BEAM.com.** Only a part. `beam_com_hex:http_get/2` (the
Hex API and the tarballs) gets the body of a 200 in parts
(`{stream, {self, once}}`), and stops after its limit. `max_body_size`
stops the other bodies that have a length. A body with no length and
another status stops at the timeout of the request (60 s).

**Possible upstream fix.** Count the bytes of a body with no length when
they come, and stop at `max_body_size` with `{error, body_too_big}`.

### O26. `enif_port_command` on a dirty scheduler to a closed port stops the VM

**Status:** OTP 29.1.1 (`erts/emulator/beam/erl_nif.c`,
`enif_port_command()`).

**Symptom.** A dirty NIF that calls `enif_port_command()` with a port
that closed stops the VM with SIGSEGV. Reproducer, as a native NIF:

```c
static ERL_NIF_TERM cmd(ErlNifEnv *env, int argc, const ERL_NIF_TERM argv[])
{
    ErlNifPort port;
    enif_get_local_port(env, argv[0], &port);
    return enif_make_int(env, enif_port_command(env, &port, NULL, argv[1]));
}
static ErlNifFunc funcs[] = { { "cmd", 2, cmd, ERL_NIF_DIRTY_JOB_CPU_BOUND } };
```

```erlang
P = open_port({spawn, "cat"}, []), port_close(P), pc:cmd(P, <<"x">>).
```

**Cause.** On a dirty scheduler (`scheduler <= 0`), the function calls
`erts_port_dec_refc(prt)` also when `erts_thr_port_lookup()` found no
port (`prt` is NULL).

**Workaround in BEAM.com.** For a NIF library in WebAssembly,
`c_src/wasm/nif_wasm.c` gives 0 on a dirty scheduler when
`enif_is_port_alive()` gives false. The port can still close between the
two lookups.

**Possible upstream fix.** `if (prt) erts_port_dec_refc(prt);`, as in
`enif_is_port_alive()`.

### O27. inet_config has no setting for one name server that stays

**Status:** OTP 29.1.1 (`lib/kernel/src/inet_config.erl`). Not a bug:
BEAM.com needs it for the sandbox with a host list.

**Symptom.** With `--allow-net=HOST,...`, kernel must ask only the
resolver of beam.com, on `127.0.0.1` and a port that changes at each
start. An inetrc file can give `{nameserver, IP, Port}`, but it is a
file, and the sandbox cannot write one. `inet_db` also reads
`/etc/resolv.conf` again before each lookup, and puts its name servers
in place of the list (see the text of `windows_setup()` in
`c_src/cosmo/beam_com.c`).

**Workaround in BEAM.com.** `patches/otp/0004-sandbox-resolver.patch`:
when `BEAM_COM_DNS` is `127.0.0.1:PORT`, `inet_config:init/0` sets the
lookup `[file, dns]`, `{resolv_conf, ""}`, and the name servers
`[{{127,0,0,1}, PORT}]`. `c_src/cosmo/beam_com_net.c` sets the variable.
The setting is not a part of the sandbox: the wraps of the network check
each address, also when Erlang code changes the name servers.

**Possible upstream fix.** None needed. An environment variable for the
name servers, as `ERL_INETRC` is for the file, would do the same.

### O28. system_architecture is the text of configure

**Status:** OTP 29.1.1 (`erts/emulator/beam/erl_bif_info.c`). Not a bug
of OTP: an APE file runs on two CPUs and on six systems.

**Symptom.** `erlang:system_info(system_architecture)` gives
`ERLANG_ARCHITECTURE`, the text of `configure`. BEAM.com runs
`configure` one time, for x86_64 Linux, and cosmocc compiles each file
again for the aarch64 half. Thus the text is `x86_64-pc-linux-gnu` on
each CPU and each system. Packages read it to choose a native program.
On Linux aarch64, the `tailwind` and `esbuild` packages of Phoenix
download the x86_64 programs, and they do not start:

```
ape error: _build/tailwind-linux-x64-4.3.3: couldn't find ELF header with AARCH64 machine type
```

On macOS arm64, the x86_64 programs run with Rosetta 2.

**Workaround in BEAM.com.** `patches/otp/0005-architecture.patch`: with
Cosmopolitan, the text comes from the CPU half (`__aarch64__`) and from
the system at run time (`IsXnu()`, `IsFreebsd()`, `IsOpenbsd()`,
`IsNetbsd()`): `aarch64-unknown-linux-gnu`, `aarch64-apple-darwin`,
`x86_64-apple-darwin`, `x86_64-unknown-freebsd`,
`x86_64-unknown-openbsd`, `x86_64-unknown-netbsd`. Linux x86_64 and
Windows keep the text of `configure`. The native half on Windows on
ARM64 (C58) gives `aarch64-unknown-linux-gnu`.

**Possible upstream fix.** None needed for a native build.

### O29. The close of a socket with a linger holds the poll thread

**Status:** OTP 29.1.2 (`erts/emulator/drivers/common/inet_drv.c`,
`erts/emulator/sys/common/erl_check_io.c`), with the `select()`
back-end of BEAM.com (C3). Not tested with epoll or kqueue, the default
back-ends of native builds.

**Symptom.** On Linux, after `gen_tcp:close/1` of a socket with
`{linger, {true, 10}}` and data that the peer did not take yet, no
socket or port of the VM got an event for 10 s. The peer got 8 to 24 KB
and then nothing, so `tests/programs/close_check.erl` failed in about
one run of four (CI run 747). `strace` showed `close()` for 10.1 s in
the thread `erts_poll_0`.

**Cause.** `inet_stop_select()`, the `stop_select` callback of the inet
driver, closes the fd. With a back-end that has no concurrent updates,
the poll thread removes an fd that is in its set, and then calls this
callback. With `SO_LINGER` on and a time above 0, the `close()` of
Linux waits until the peer takes the data, also for a non-blocking
socket. The peer is a socket of the same VM (or a peer that waits for
an answer of the VM), and its events come from the poll thread that
waits. When ERTS calls the callback in a scheduler, the `close()` can
hold that scheduler for up to the linger time. `prim_inet:close/1` already
waits for the queue of the driver, as its comment tells, and ERTS does
not read the result of `close()`.

**Workaround in BEAM.com.** `patches/otp/0008-linger-close.patch`:
before the close, `inet_stop_select()` turns the linger off when it is
on with a time above 0. Then `close()` returns at once, and the system
sends the data and the end of the stream after the close. A linger with
the time 0 (a reset) does not change. Under `pledge()` with no
promise `inet`, `getsockopt()` gives `EPERM`, and the close stays as
before. `tests/programs/close_check.erl` closes a socket in the mode
`{active, true}` 20 times while the peer does not read, and each round
must end in less than 5 s; without the fix, a round took 10 s in 8 runs
of 8. With the fix, CI run 748 passed 10 such rounds on Linux, macOS,
FreeBSD, OpenBSD and Windows (Linux x86_64: 19 ms in all).

**Possible upstream fix.** The same in `inet_stop_select()`, or a
`close()` of a lingering socket in an async thread.

### O30. inet_drv.c on Windows: bsd_compat has no start value

**Status:** OTP 29.1.2 (`erts/emulator/drivers/common/inet_drv.c`),
Windows. Found by a read of the code; not tested with Erlang/OTP for
Windows.

**Cause.** The inet driver of Windows keeps the options `reuseaddr` and
`reuseport` in the field `bsd_compat` of the descriptor (C66).
`inet_start()` takes the descriptor from `ALLOC()`, which does not clear
the memory, and no code sets the field before its first use. A socket
can thus start with a random state of the two options. Also,
`inet:getopts/2` in the form of a map gives the tag `reuseaddr` for the
option `reuseport` on Windows.

**Workaround in BEAM.com.** `patches/otp/0009-windows-reuse.patch` sets
the field to 0 in `inet_start()`. The code of BEAM.com for Windows gives
the tag `reuseport`.

**Possible upstream fix.** The same, and the tag `am_reuseport`.

### O31. unix_socket_syncio.c: the `#else` branch of `SIOCATMARK`

**Status:** OTP 29.1.2
(`erts/emulator/nifs/unix/unix_socket_syncio.c`). Seen with
Cosmopolitan, which has no `SIOCATMARK`.

**Cause.** When `SIOCATMARK` is not defined, the `#else` branch defines
`IOCTL_FIONSPACE_FUNC2_DECL` in place of `IOCTL_SIOCATMARK_FUNC2_DECL`.
The name `IOCTL_SIOCATMARK_FUNC2_DECL` then stays in the source, and the
compile fails with "expected ';' before 'static'". The compile then
gives one warning: `encode_ioctl_bvalue` is not used.

**Workaround in BEAM.com.** `patches/otp/0010-socket-nif.patch` corrects
the name.

**Possible upstream fix.** The same.

### O32. `init` waits for itself when a program stops the system in its start

**Status:** OTP 29.1.2 (`lib/kernel/src/error_handler.erl` and
`erts/preloaded/src/init.erl`). Seen on Linux with beam.com, and
a test of CI stopped in the same way on NetBSD and macOS. Not tested with
a usual build of Erlang/OTP.

**Cause.** In interactive mode, the VM can wait for ever after
`init:stop/0`. An application that calls `init:stop/0` (`System.stop/0` of
Elixir) in its start shows it. Approximately 45 % of the runs of a small
Mix release with `RELEASE_MODE=interactive` do not end.

1. `init` gets `{stop, Reason}` while the boot process runs, and stops
   the kernel processes.
2. The boot process sends `{BootPid, progress, started}` to `init`. The
   loop of the stop does not know this message, so `init` writes "init
   got unexpected" to the log.
3. The log needs a module that is not loaded: `io_lib_pretty`, or a
   module of the Logger of Elixir. The code server has already stopped.
4. `error_handler` then calls `init:ensure_loaded/1`, in the process
   `init`. `init` sends itself a message and waits for its own reply.

`SIGTERM` does not end the VM in this state. In the embedded mode
of a usual release, all modules are loaded, so step 4 does not occur.

**Workaround in BEAM.com.** `patches/otp/0012-init-stop-in-boot.patch`:
in the process `init`, `error_handler` gives the error `undef`. The logger
catches it, and the stop goes on. The test is
`tests/programs/stop_check.erl`.

**Possible upstream fix.** The same, and a clause for
`{BootPid, progress, _}` in `shutdown_loop/4` of `init`.

### O33. The family options win over the TCP module of `inet_db`

**Status:** OTP 29.0.6 to 29.2.1 (`lib/kernel/src/inet.erl`).

**Symptom.** `inet_db:set_tcp_module/1` names the module of the sockets of
`gen_tcp`. In the WebAssembly runtime it is `wasm_tcp` (the sockets of the
host). `gen_tcp:connect({127,0,0,1}, 80, [inet])` gave
`{error, eafnosupport}` there, and `[inet]` with a name gave
`{error, nxdomain}`. The same calls with no family work. Mint 1.12 gives
the family of an IP address, and `httpc` gives a family for each request.
`gen_tcp:listen(Port, [inet6])` also failed.

**Cause.** `inet:tcp_module/1,2` looks at the options first. `inet` gives
`inet_tcp` and `inet6` gives `inet6_tcp`, the modules of `inet_drv`. Only
with no family does it take the module of `inet_db`.

**Workaround in BEAM.com.** `patches/otp/0013-tcp-module-family.patch`:
when the module of `inet_db` is not `inet_tcp` or `inet6_tcp`, the two
families give that module too. The option `{tcp_module, Module}` still
wins. The test is `tests/programs/tcp_family_check.erl`.

**Possible upstream fix.** The same.

## Emscripten

Seen with Emscripten 6.0.10, in the WebAssembly spike (docs/history/WASM-LOG.md,
phase B).

### EM1. `mallopt()` links but is not declared

**Symptom.** The configure of ERTS finds `mallopt()` (a link test), and
`utils.c` then fails: "call to undeclared function 'mallopt'".

**Workaround.** `HAVE_MALLOPT` off in the generated `config.h`.

### EM2. The pthread stubs of libc cannot be replaced one by one

**Symptom.** A pthread library of its own (the green threads) gives
"duplicate symbol: pthread_mutex_init" and others at link time.

**Cause.** Without `-pthread`, the stubs are in one object of libc
(`library_pthread_stub.o`), which the link takes for other symbols.

**Workaround.** `-Wl,--allow-multiple-definition`, with the objects of BEAM.com
before libc.

### EM3. `MAP_FIXED` and `MAP_NORESERVE` are defined, but mmap cannot reserve

**Symptom.** A wasm64 ERTS stops at start: "Failed to reserve physical
memory for descriptors".

**Cause.** `erl_mmap.h` sets `ERTS_HAVE_OS_PHYSICAL_MEMORY_RESERVATION`
when the two flags are defined. The mmap of Emscripten cannot reserve
address space without memory.

**Workaround.** Do not set the macro for `__EMSCRIPTEN__`.

### EM4. An import called under `setjmp` cannot suspend (JSPI)

**Status:** Emscripten with `-sJSPI` and the default
`SUPPORT_LONGJMP=emscripten` (the runtime of docs/history/WASM-LOG.md, 2026-09-28).

**Symptom.** The import `__syscall_openat` as `WebAssembly.Suspending`
(to fetch a file at its first open): "SuspendError: trying to suspend JS
frames" in `invoke_iiii`, and the boot stopped ("cannot get bootfile"),
also for opens that did not suspend.

**Cause.** A call from a function with `setjmp` goes through a
JavaScript trampoline (`invoke_*`), and JSPI cannot suspend a stack with
JavaScript frames. ERTS opens files under `setjmp`.

**Workaround.** None for a file open: the modules that the boot does not
load stay in `release.bin`, compressed.

**Possible upstream change.** `-sSUPPORT_LONGJMP=wasm` (the WebAssembly
exception handling of the engine, with no JavaScript frames) with JSPI,
for all the code of the runtime.

### EM5. Profile-guided optimization writes no profile

**Seen with emsdk 6.0.10.**

**Symptom.** A program built with `-fprofile-generate` (or
`-fprofile-instr-generate`) writes no `.profraw` file at exit, and prints
this error:

```
LLVM Profile Error: Runtime and instrumentation version mismatch : expected 10, but get 11
```

**Reproducer.**

```sh
cat > t.c <<'C'
#include <stdio.h>
#include <stdlib.h>
int f(int x) { return x * 3 + 1; }
int main(void) { int s = 0; for (int i = 0; i < 1000; i++) s += f(i); printf("%d\n", s); exit(0); }
C
emcc -O2 -fprofile-generate=$PWD -mllvm -disable-vp -sNODERAWFS -sEXIT_RUNTIME t.c -o t.js
node t.js
```

**Cause.** The profile runtime of Emscripten
(`system/lib/compiler-rt/lib/profile`) has the raw format version 10, and
its clang writes version 11.

**Also.** Without `-mllvm -disable-vp`, a large program (ERTS) stops with
"memory access out of bounds" in `__llvm_profile_instrument_target`, the
value profile of indirect calls.

**Fix upstream.** Update the profile runtime of Emscripten to the
compiler-rt of its LLVM.

### EM6. `fsync()` and `select()` of libc suspend under JSPI

**Seen with emsdk 6.0.10.**

**Symptom.** The WebAssembly runtime stopped sometimes, often at the
start of an app with SQLite:

```
../include/internal/ethr_mutex.h:667: Fatal error in ethr_mutex_unlock(): Operation not permitted (63)
```

Or `scheduler_wait(): Internal error: Executing aux work on a dirty
scheduler.` In CI, about 1 boot of phoenix_demo in 10 stopped.

**Cause.** With `-sJSPI`, the imports `fd_sync` (for `fsync()`) and
`__syscall_poll` (for `select()`, in `musl/src/select/select.c`)
suspend. Their JS gives a promise each time, also when the result is
ready. A pthread library of its own (EM2) must put its state back after
each suspend: the shadow stack pointer (`__stack_pointer`) and the
current thread. The libc of Emscripten does not know this state. After
the wait, the thread continued with the stack pointer and the identity
of the thread that ran last. Then a mutex had an owner that was not the
current thread, and a dirty scheduler read the data of a normal
scheduler.

SQLite calls `fsync()` at each commit, in the memory files of
Emscripten (a host with no files). ERTS calls `select()` in
`erts_milli_sleep()`.

**Workaround.** `c_src/erts_wasm/jspi_pthread.c` has its own `fsync()`,
and a `select()` on its `poll()`. Both put the state back.
`wasm/erts/build.sh` stops when the JS of Emscripten has another import
that suspends. `tests/wasm_diff/diff_waits.erl` failed in each run
before the change.

**Possible upstream change.** A hook of the libc around each import
that suspends, or a list of these imports in the documentation of JSPI.

### EM7. A call in a C function with `setjmp()` suspends under JSPI

**Seen with emsdk 6.0.10.**

**Symptom.** Each crash dump stopped the WebAssembly runtime:

```
Crash dump is being written to: erl_crash.dump...Failed to killing thread: Invalid argument (28)
Aborted()
```

The exit status was 2, not 1, and `erl_crash.dump` had no bytes. A
crash dump comes from `erlang:halt/1` with a string, from a boot that
fails, and from "Kernel pid terminated".

**Cause.** Two causes in `erl_crash_dump_v()` of ERTS:

- The dump stops each other scheduler with `pthread_kill()`
  (`sys_thr_suspend()`). The green threads (EM2) have no
  `pthread_kill()`, so the stub of Emscripten runs. It gives `EINVAL`
  for each thread that is not the caller, and `erts_thr_kill()` then
  calls `abort()`.
- The function calls `setjmp()` (`ERTS_SYS_TRY_CATCH`). So Emscripten
  sends each call in the function through a JS import `invoke_*`. With
  `-sJSPI`, Emscripten wraps each `invoke_*` import in
  `WebAssembly.Suspending` (its `importPattern`), and V8 suspends at each
  call, also when the import gives a value that is not a promise. Then
  another green thread runs, and nothing puts the current thread and the
  shadow stack pointer back after the call. With one scheduler, the dump
  continued as the aux thread, and it tried to stop its own scheduler.

The check of EM6 did not see these imports, because they have no
`isAsync`.

**Workaround.** `wasm/erts/otp.patch` gives `erl_crash_dump.c` the path
of OTP for the platforms with no signal to stop a thread and no
try/catch, as macOS: under `__EMSCRIPTEN__`, it removes
`ERTS_SYS_SUSPEND_SIGNAL` and `ERTS_HAVE_TRY_CATCH`. The dump then waits
for the other threads to block (`erts_thr_progress_fatal_error_wait()`),
and the runtime has no `invoke_*` import. `wasm/erts/build.sh` stops when
the JS of Emscripten has an `invoke_*` import. The dump has no sections
of the dirty schedulers, as on macOS. `tests/wasm_diff/diff_halt.erl`
failed before the change.

**Possible upstream change.** Emscripten: say in the documentation of
JSPI that an `invoke_*` import suspends. ERTS: a flag of the build that
turns off the stop of the threads in a crash dump.

### EM8. The read of a pipe at its end gives `EAGAIN`, not 0

**Seen with emsdk 6.0.10.**

**Symptom.** A port whose program stopped did not close. Its exit status
did not come.

**Cause.** `PIPEFS.stream_ops.read` (`src/lib/libpipefs.js`) throws
`EAGAIN` when the pipe has no data, also when no write end is open. Its
`poll` gives `POLLHUP` there, but the read never gives 0. The spawn
driver of ERTS reads until a read gives 0, and only then it reports the
end of the port.

**Workaround.** `wasm/erts/jspi_lib.js` puts a read in front of the read
of PIPEFS: with no data and no write end, it gives 0.
`tests/wasm_diff/diff_peer.erl` stops two peers, and their ports close.

**Possible upstream change.** Give 0 in `read` when `pipe.writeClosed`
is true and the pipe has no data, as POSIX does.

### EM9. `munmap()` frees only a whole mapping

**Seen with emsdk 6.0.10.**

**Symptom.** The memory of the VM grew with each process that made a big
heap and then ended, and it never stopped growing. `erlang:memory(total)`
stayed the same. With `-Mea min` (no carriers), the memory stayed flat.
See the issue 141 of BEAM.com.

**Cause.** An anonymous `mmap()` of Emscripten is `memalign()` of 64 KiB
(`system/lib/libc/emscripten_mmap.c`). Its `munmap()` frees a mapping only
with the start and the length of the whole mapping, and gives `EINVAL`
for another unmap. ERTS aligns a carrier to 256 KiB with a larger
mapping and the unmap of its head and its tail (`os_mmap_aligned()` of
`erl_mmap.c`), and a shrink of `erts_mremap()` unmaps a tail. These
unmaps failed, and ERTS does not check the result. The later unmap of
the carrier failed too. So most carriers never went back to `malloc()`.

**Workaround.** `wasm/erts/otp.patch` gives `erl_mmap.c` its own
`os_mmap()`, `os_mmap_aligned()` and `os_munmap()` for `__EMSCRIPTEN__`:
a mapping is a block of `posix_memalign()` with the alignment that ERTS
asks for. An unmap can be any part of a block, so each block counts its
mapped bytes, and it goes back to `malloc()` only when no byte of it is
mapped.

Caution: an unmap at the start of a block does not mean the end of the
block. The cache of `erl_mseg.c` splits a cached segment in two segments
(the best fit of `cache_get_segment()`), and it unmaps the head and the
tail at different times. An earlier version of the patch freed the whole
block at the unmap of its start, while ERTS used the tail. Then a write
into the tail broke the memory that `malloc()` gave to another part of
the VM: `memory access out of bounds` or a wrong size of a heap, in
about 5 of 6 runs of `mem_check` in CI. A comparison that poisons each
unmapped block and scans it at the exit found the writes: 30 blocks of
8,323,072 bytes, each written from the offset 4,063,232 (the size of the
head).

The cache of segments of `erl_mseg.c` (`+MMmcs`, 10 segments by default)
also kept memory from `malloc()`. A segment is a block of `malloc()` here,
and `malloc()` has its own lists of free memory, so the cache had no use.
With the cache, the case `heap_shrink` of `mem_check` grew the size of
the memory by 16 MB here and by up to 32 MB in CI, in steps of 8 MB, and
the memory that `malloc()` gave out (`wasm_host:memory(used)`) grew by 14
MB. With `+MMmcs 0`, each case was flat, and the peak of the run was 74
MB in place of 162 MB. So `wasm/erts/otp.patch` makes 0 the default of
`mcs` for `__EMSCRIPTEN__` (`erl_mseg.h`). An app can still give
`+MMmcs`.

`tests/wasm_diff/mem_check.erl` checks the memory of
the VM over renders in new processes, binaries of 16 MB, a heap that
shrinks, a binary that grows, and 16 processes at one time, also after
a snapshot and with `-Mea min`, and that 8 MB of data that a process
keeps do not change. It checks the size of the memory and the memory that
`malloc()` gives out.

**Possible upstream change.** A partial `munmap()` of an anonymous
mapping in Emscripten, or an `EINVAL` that ERTS checks.

## workerd (Cloudflare Workers)

Seen with workerd from the `workerd` npm package, and on Cloudflare
(see docs/WORKERS.md and docs/history/WASM-LOG.md).

### CF1. `setImmediate()` and `setTimeout(0)` wait about 1 ms

**Symptom.** An emulator that yields to the event loop after each JSPI
suspend starts in 3.2 s in workerd, and in 0.5 s in Node.

**Cause.** In workerd, `setImmediate()` is a timer with the minimum
time. Each yield waits about 1 ms.

**Workaround.** Yield with a `MessageChannel` message outside Node.

### CF2. A plain Worker cannot keep one program for all its requests

**Symptom.** One WebAssembly VM for each isolate (a module global),
used by all requests: the second request hangs, then "Cannot perform
I/O on behalf of a different request", then requests cancelled as hung.

**Cause.** Three rules of the runtime (documented for Workers): a
continuation of a promise that a later request resolves is cancelled
when its request is done; an I/O object and a timer belong to the
request that made them; a request that waits only for a promise that
another request resolves is taken as hung.

**Workaround.** The compatibility flag
`no_handle_cross_request_promise_resolution`; each request handler runs
the timers, wake-ups and I/O calls of the VM (`jspiSchedule`) and keeps
a timer of its own. Not a bug: a Durable Object has one context and
needs none of this.

**Possible upstream change.** An API to run a long-lived task in the
isolate (its own I/O context, as a Durable Object has), for runtimes
that serve many requests.

### CF3. The clock of a Worker moves only by the delay of a timer

**Status:** seen on Cloudflare (2026-09-28), not in workerd on this
computer. Documented as a Spectre mitigation.

**Symptom.** The VM in a Durable Object used the CPU all the time: 32.5
s of CPU in 34.4 s while it had no requests, then the isolate went over
its memory limit. `:timer.tc` in the app gave 0 ms for a bcrypt hash of
0.6 s.

**Cause.** `Date.now()` and `performance.now()` do not move during work,
at a `MessageChannel` message, or at `setTimeout(0)`. `setTimeout(5)`
moves them by exactly 5 ms. `pthread_cond_timedwait()` of
`jspi_pthread.c` rounds a wait of less than 1 ms down to 0 ms, and the
timer of 0 ms does not move the clock: the thread waits again and again
for the same time.

**Workaround.** A timer waits 1 ms at least (`jspiTimer` in
`jspi_lib.js`, and `jspiSchedule.timer` in `worker.js`). Not a bug of
the runtime.

### CF4. The global scope has no random values

**Status:** seen in workerd and on Cloudflare (2026-09-28). Documented.

**Symptom.** A restore in the global scope (`global.js`) that also
reseeds OpenSSL stops with "Disallowed operation called within global
scope" in `random_get` (`getentropy()` of Emscripten), and the VM does
not answer.

**Cause.** The global scope refuses `crypto.getRandomValues()`, timers
and I/O. `WebAssembly.instantiate()` and top-level `await` work.

**Workaround.** The first request reseeds OpenSSL. The warm-up in the
global scope gives zero bytes to the VM, and puts
`crypto.getRandomValues` back after it.

**Possible upstream change.** Random values in the global scope (a
snapshot or a prepared isolate needs a reseed at its first request in
any case).

### CF5. The memory of a WebAssembly instance does not shrink

**Status:** WebAssembly 2.0; the memory control proposal is not in V8.

**Symptom.** `/hash?cost=default` of `examples/notes` (argon2 with 64
MiB) in a Durable Object: "Durable Object's isolate exceeded its memory
limit and was reset". A later try passed, but the object was reset
again soon after.

**Cause.** The VM has 58 MB. `memory.grow` adds 64 MiB for argon2, and
the memory stays at that size after the hash, in the 128 MB of an
isolate.

**Workaround.** Lower argon2 costs (`m_cost`), or bcrypt. The host also
replaces a VM after a peak, when most of its memory is free in
`malloc()` (BEAM_SWAP, "The swap of a VM" in [`WORKERS.md`](WORKERS.md)).
The swap does not help a VM that uses its memory: it helps only after the
peak.

### CF6. A `MessagePort` that only its handler holds stops getting messages

**Status:** seen on Cloudflare in a Durable Object (2026-09-29), not in
workerd on this computer.

**Symptom.** The boot of a Phoenix release in a Durable Object stopped
before `init` (no output of `-init_debug`), with little CPU, in most
tries. A small release booted.

**Cause.** `jspiLater` (jspi_lib.js) kept only `port2` of its
`MessageChannel`, and set `port1.onmessage`. The first message came;
the message for the next thread did not. So the runtime collected
`port1` (it depends on when the garbage collector runs), and the
messages to it were lost. In a browser, a port with a message handler
stays alive while its other port lives.

**Workaround.** Keep a reference to `port1` too.

**Possible upstream change.** Keep a `MessagePort` alive while it has a
message handler and its other port is alive, as the HTML standard does.

### CF7. WebAssembly memory accesses have explicit bounds checks

**Seen with workerd 2026-09-26 (V8 15.4), the local runtime of wrangler.**

**Symptom.** The same `beam.wasm` runs 25 to 30% slower in workerd than
in Node.js 26 (V8 14.6), and the difference does not go away over time.

**Cause.** Node.js with `--wasm-enforce-bounds-checks` gives the same
times as workerd. So workerd does not use the trap handler of V8 (guard
pages around the memory), and V8 checks the bounds of each load and store
in code. A host of many isolates can have a reason for this: each memory
with guard pages reserves a large virtual address range.

**Fix upstream.** None for an application. The test did not measure the
Workers of Cloudflare itself.

### CF8. A chain of `MessageChannel` tasks gives no turn to the network

**Seen with workerd of wrangler 4.142.0 and Deno 2.9.6, 2026-10-05.**

**Symptom.** A scheduler of ERTS that computes (one process, 300 million
reductions) holds the host: a new request waits 17 s, until the work
stops. A yield to a `MessageChannel` task after each 20000 reductions
does not help in workerd, and helps little in Deno (5 s).

**Cause.** The host runs the next message of the channel before it polls
the network, so a new connection waits. A timer does let the I/O run, but
a nested timer costs about 2 ms in Deno and about 3 ms in workerd. In a
plain Worker, the timer also resumes the thread in the context of the
request that fired it, and the thread then stops when that request ends.

**Workaround.** A scheduler gives the host a turn after each 20000
reductions (`jspi_host_turn` in `wasm/erts/jspi_lib.js`, `Vm.turn` in
`worker.js`). Deno takes `setImmediate()`, which runs after the poll and
costs little. A Durable Object takes a timer for one turn of each
`BEAM_YIELD_REDS` reductions (1000000), and a task for the others: a new
request then waits about 150 ms, and long work is about 6% slower. A
plain Worker takes only tasks, so a process that computes still holds its
isolate.

### CF9. A body stream that fails ends its chunks normally

**Seen with workerd 2026-09-26 (wrangler 4.142.0), and on Cloudflare
with HTTP/1.1 and HTTP/2, 2026-10-10.**

**Symptom.** A response body that fails after some bytes goes to an
HTTP/1.1 client with a last chunk (`0\r\n\r\n`). curl exits with 0, so
a part of a body looks like a whole body. This occurs for `abort()` of a
`TransformStream` or an `IdentityTransformStream`, and for `error()` of a
`ReadableStream`. A `content-length` header does not help: workerd
ignores it for the body of a `TransformStream`, and sends chunks.

**Cause.** workerd writes the end of the chunks also when the body fails,
and then closes the connection. Deno gives no last chunk in this case
(curl exits with 18).

**Workaround.** `worker.js` puts the body of a response with a
`content-length` in a `FixedLengthStream` of that length. Then workerd
sends the `content-length`, and a body with fewer bytes is an error for
the client, also through the front Worker of a Durable Object. On
Cloudflare, curl exits with 18 for HTTP/1.1 and with 92 for HTTP/2
(`INTERNAL_ERROR`). When Cloudflare compresses the body for the client
(`Accept-Encoding: gzip`), the body goes in chunks, and a short body is
still an error: the last chunk does not come. For a body in chunks,
`worker.js` aborts the stream: this helps a client of Deno, but not a
client of workerd or of Cloudflare.

**Possible upstream fix.** When the body of a response fails, workerd
closes the connection with no last chunk, as Deno does.

## V8

### V1. A suspended stack of JSPI is a root of the garbage collector

**Status:** the design of JSPI in V8 (Node.js 26, workerd 2026-09-26 and
2026-11-13).

**Symptom.** A VM that stopped stays in memory with all of its memory,
also after the host dropped each reference to it. In `wrangler dev`,
four VMs of 120 MB that stopped one after the other grew workerd from
216 MB to 653 MB. In Node.js, a forced garbage collection did not free
them either.

**Cause.** V8 visits each suspended stack of JSPI as a root. The other
threads of the VM wait in imports that suspend (`jspi_suspend`,
`jspi_poll_wait`), and their promises never settle after the stop. A
heap snapshot showed the path: `(Stack roots)`, `WasmImportData` of
`jspi_poll_wait`, the closure of `printErr`, and the `Vm`. The
`MessageChannel` of `jspiLater` was a second root: an open port with a
handler.

**Workaround.** The runtime ends each wait at the stop (`jspiHalt` of
`wasm/erts/jspi_lib.js`): the promise of each wait rejects, and the
stack of its thread unwinds. The swap first makes the threads return
(`erts_wasm_hibernate`). The host gives the runtime its own scheduler
(`jspiSchedule`) in each host, so the runtime makes no channel of its
own. With both, the memory of a stopped VM goes back at the next
garbage collection. V8 does not count the memory of WebAssembly as
external memory, so a collection can come late: in Node.js, 8 to 20 s
later. In workerd, the memory went back before the next swap.

## websock_adapter

Seen with websock_adapter 0.6.0.

### WS1. The adapter list is closed

**Status: obsolete.** Bandit now runs unchanged over `wasm_tcp`, so the
Worker needs no Plug adapter of its own.

**Symptom.** A Phoenix server with a new Plug adapter
(`WasmHost.Conn`) fails at the first WebSocket upgrade: "Unknown
adapter".

**Cause.** `WebSockAdapter.upgrade/4` knows only Bandit and Cowboy, by
a fixed list of clauses.

**Workaround.** Add a clause for the new adapter in the dependency, and
compile it again.

**Possible upstream fix.** Ask the `Plug.Conn` adapter module for its
WebSock handler, with a callback or a protocol.

## Livebook

Seen with Livebook 0.19.10, in a Worker with its embedded runtime
(`wasm/livebook`, `livebook.patch` holds the workarounds).

### L1. The boot always starts the distribution

**Symptom.** Livebook stops at start in a VM with no distribution: it
cannot start `:net_kernel`.

**Cause.** `Livebook.Application.start/2` always sets the EPMD module,
starts the distribution and sets the cookie. The embedded runtime does
not need them.

**Workaround.** Skip these three steps when `WASM_HOST` is set.

**Possible upstream fix.** An option (`LIVEBOOK_DISTRIBUTION=none`)
for a Livebook that uses only the embedded runtime.

### L2. `:erlang.memory/0` must work

**Symptom.** With `+Mea min` (no allocators of ERTS: 20 MB less memory
at start), the evaluation of a cell stops with an `ErlangError`
(`notsup`), and the memory of the sidebar crashes.

**Cause.** `Livebook.Runtime.Evaluator` and `Livebook.SystemResources`
call `:erlang.memory/0`, which is not supported without the allocators
of ERTS. `SystemResources` also calls `:memsup`, which is absent when
`os_mon` has no port programs.

**Workaround.** An estimate from `Process.info/2`, `:ets.info/2` and
`:erlang.system_info(:allocated_areas)` when `:erlang.memory/0` raises,
and the memory of the isolate (128 MB) when `:memsup` has no data.

**Possible upstream fix.** Rescue `notsup` and the exit of `:memsup`,
and show no memory data in place of a crash.

### L3. A cell with a module needs ExUnit

**Symptom.** In the embedded runtime of a release, each cell that
defines a module fails: "module ExUnit.Case is not loaded and could
not be found".

**Cause.** The evaluator runs the doctests of each new module
(`Livebook.Runtime.Evaluator.Doctests`) with `ExUnit.Case`, and the
release of Livebook does not have `ex_unit`. The standalone runtime has
the full Elixir, so the fault shows only with the embedded runtime.

**Workaround.** Add `ex_unit: :load` to the applications of the
release.

**Possible upstream fix.** Skip the doctests when
`Code.ensure_loaded?(ExUnit.Case)` is false, or add `ex_unit` to the
release.

### L4. The public iframe page of the version is absent

**Symptom.** On HTTPS, the JS outputs of Kino (the diagrams of
`Kino.Process`, `Kino.DataTable`) do not show. Only the value of the
cell shows.

**Cause.** With no `LIVEBOOK_IFRAME_URL`, Livebook 0.19.10 on HTTPS
loads `https://livebookusercontent.com/iframe/v6.html`, and that host
answers 404 for `v6` (it has `v1` to `v5`, checked 2026-09-28).

**Workaround.** Serve the iframe pages of the release (`priv/static/
iframe`) from a Worker on another site, with
`Access-Control-Allow-Origin: *`, and set `LIVEBOOK_IFRAME_URL` to it
(`wasm/livebook/setup.sh` makes the Worker `livebook-iframe`).

**Possible upstream fix.** Publish each new iframe page on
`livebookusercontent.com` before a release uses it.

## Elixir

Seen with Elixir 1.20.4. The fixes are in `patches/elixir/`, and the
step `elixir` of the build applies them.

### EX1. The build lock of Mix can wait for its own process

**Symptom.** In CI (Linux aarch64), `mix.com phx.gen.auth` on a new
Phoenix app printed "Waiting for lock on the build directory (held by
process 6126)", and 6126 was its own OS process. It waited until the
watchdog stopped it after 600 s. This occurs rarely.

**Cause.** `Mix.Sync.Lock` (`lib/mix/lib/mix/sync/lock.ex`) keeps a
lock as the TCP port of its owner, in the file `lock_0`. A process
listens on a free port P, writes the file `port_P`, and makes `lock_0`
as a hard link of `port_P`. In a new lock directory, the first lock gets
`lock_0` this way, and `port_P` stays. Then:

1. The unlock writes the port 0 into `lock_0`, so `port_P` holds port 0
   too (it is the same file).
2. A later lock that gets the same port P writes `port_P` in place. This
   also writes `lock_0`, which now holds the live port P and the PID of
   the process.
3. The probe of `lock_0` connects to port P, which is the accept loop of
   the same process. That loop answers "mixlock", so the lock looks
   taken, and the process waits for itself.

A new Phoenix app has a new build directory, so its first lock gets
`lock_0` directly. The deps and the app compile one after the other,
with two locks, so the second lock can get the same ephemeral port.
The kernel picks the port, so the failure is rare. The cause is not in
BEAM.com: plain Elixir 1.20.4 on Linux x86_64 does the same.

**Reproduction.** Two locks, one after the other, in a user and
network namespace with two ephemeral ports (40000 and 40001), so that
the second lock often gets the port of the first:

```sh
unshare -rn sh -c 'python3 loopback_up.py &&
  echo "40000 40001" > /proc/sys/net/ipv4/ip_local_port_range &&
  elixir locks.exs'
```

`tests/elixir_patches_test.exs` has `locks.exs` and `loopback_up.py`.
Without the fix, 3 runs of 3 waited for themselves; with the fix, each
run passed.

**Workaround in BEAM.com.**
`patches/elixir/0001-mix-lock-port-file.patch`: `try_lock/4` removes
`port_P` before it writes it, so the write makes a new file and does not
change `lock_N`. The port P belongs to this process at that time, so no
live process uses the old file. The environment variable
`MIX_OS_CONCURRENCY_LOCK=0` turns the lock off, as another workaround.

**Possible upstream fix.** The same change in `try_lock/4`, or a write
of the port file to a new name and a rename.

**Status upstream.** Elixir 1.21.0-rc.0 has the fix: `try_lock/4`
removes the port file before the write (`file_rm_if_exists!/1`). The
patch has the line `Until: 1.20`, so the build applies it only to
Elixir 1.20 and earlier.

### EX2. Mix does not consolidate the protocols of Elixir in the lib directory of OTP

**Symptom.** A project of `mix.com` gets `:missing_chunk` errors, or its
protocols of Elixir (`String.Chars`, `Enumerable`, `Inspect`) are not
consolidated.

**Cause.** `consolidation_paths/0` of `Mix.Compilers.Protocol` skips
each code path in `:code.lib_dir()`, the lib directory of OTP. In one
file with OTP and Elixir, the applications of Elixir are in that
directory too. Also, the consolidation reads the `Dbgi` chunk of each
protocol, and the bundle of BEAM.com strips the debug information.

**Workaround in BEAM.com.**
`patches/elixir/0002-mix-consolidate-elixir-protocols-in-otp-lib.patch`
keeps the code paths of the applications of Elixir. `step_bundle` keeps
the `Dbgi` chunk of the protocols (modules with `__protocol__/1`).
`tests/run.sh` checks a project with a protocol and an implementation.

**Possible upstream fix.** The same change: skip the paths of OTP, but
not the paths of the applications of Elixir.

### EX3. Mix removes the code path of Elixir in a project with `language: :erlang`

**Symptom.** In a Mix project with `language: :erlang`, `mix.com
compile` and `mix.com run` stopped at the start with `undef` for
`Path.Wildcard.list_dir/1`, from the first `Path.wildcard/2` of the
compile. The error report itself then gave `undef` for
`Exception.blame/3`. An Elixir project with such a project as a dep
stopped in the same way (`Inspect.Opts.new/1`).

Each Phoenix app has this case when it takes `telemetry` from GitHub,
for example when Hex is not available: the repository of `telemetry`
has a `mix.exs` with `language: :erlang`, and a git dep uses it (the
Hex package builds with rebar3). In the larger compile of such an app,
the compile of `telemetry` failed, and then the VM used more than one
CPU and printed nothing more. A report tells of 12 minutes in this
state.

**Cause.** Before a compile, `Mix.Tasks.Compile.All` removes each code
path that is not of an application of the project
(`prune_code_paths`, true by default). For `language: :erlang`, the
applications of Elixir are not in that list (`Mix.AppLoader`), so Mix
removes them. A module that is loaded stays, but each other module of
Elixir gives `undef`.

In a usual install, `bin/elixir` adds `-pa ELIXIR/bin/../lib/elixir/ebin`,
and the code server keeps the `..`. `Code.delete_paths/1` expands each
path, so it does not find these paths, and they stay. In `beam.com`, the
code path of Elixir is `/zip/lib/elixir-VSN/ebin`, in the lib directory
of OTP, with no `..`. The paths of the other applications of Elixir
have the form `/zip/bin/../lib/...` and stay.

**Reproduction.** A project with only `mix.exs` (`language: :erlang`)
and one `.erl` file in `src/`:

```sh
beam.com mix run -e 'IO.puts(length(Path.wildcard("src/*")))'
```

`mix compile --no-prune-code-paths` works.

**Workaround in BEAM.com.**
`patches/elixir/0003-mix-keep-elixir-code-paths.patch`: `Compile.All`
does not remove the code paths of the applications of Elixir (`elixir`,
`eex`, `ex_unit`, `iex`, `logger` and `mix`). `tests/run.sh` checks a
project with `language: :erlang`, and an Elixir project with it as a
dep. With the patch, a Phoenix app with `telemetry` from GitHub
compiles in 13 s.

**Possible upstream fix.** The same change. Mix itself runs from these
paths, so a project of each language needs them. Today the usual
install keeps them only because of the form of the path.

## Elixir packages with NIFs (exqlite, elixir_make)

Seen with exqlite 0.41.0, bcrypt_elixir 3.3.2, elixir_make 0.10.0 and
cc_precompiler 0.1.11, when their NIFs are linked into the emulator as
static NIFs (`step_nifs` in `scripts/steps.sh`).

### E1. exqlite: global functions with common names

**Symptom.** The emulator does not link: `update_callback` is defined
two times (in the NIFs of exqlite and esqlite).

**Cause.** `c_src/sqlite3_nif.c` defines `update_callback()`,
`on_load()`, `log_callback()` and other functions, and the variables
`log_hook_pid` and `log_hook_mutex`, without `static`. In a shared
library this does not matter; in a static NIF, all the objects are in
one program.

**Workaround in BEAM.com.** `-Dupdate_callback=exqlite_update_callback
-Don_load=exqlite_on_load` when the NIF is compiled.

**Possible upstream fix.** Make all the functions and variables of the
NIF `static`, except the init function (`ERL_NIF_INIT`).

### E2. exqlite: `-DSTATIC_ERLANG_NIF=1` gives a warning

**Symptom.** `warning: "STATIC_ERLANG_NIF" redefined` when the Makefile
of exqlite is used with `STATIC_ERLANG_NIF=1`.

**Cause.** The Makefile gives `-DSTATIC_ERLANG_NIF=1`, the C file then
defines `STATIC_ERLANG_NIF_LIBNAME`, and `erl_nif.h` defines
`STATIC_ERLANG_NIF` again (empty) when `STATIC_ERLANG_NIF_LIBNAME` is
defined.

**Workaround in BEAM.com.** `-DSTATIC_ERLANG_NIF_LIBNAME=sqlite3_nif`
only.

**Possible upstream fix.** `-DSTATIC_ERLANG_NIF` (without a value) in
the Makefile, or `#ifndef STATIC_ERLANG_NIF_LIBNAME` in the C file.

### E3. exqlite: a shared SQLite must initialize by itself

**Symptom.** With the SQLite options of esqlite (`SQLITE_OMIT_AUTOINIT`,
`SQLITE_OMIT_PROGRESS_CALLBACK`), the NIF of exqlite does not link
(`sqlite3_progress_handler` is missing), and without a call to
`sqlite3_initialize()` it would crash at the first `sqlite3_open_v2()`.

**Cause.** exqlite expects its own SQLite, compiled with its own
options. It does not call `sqlite3_initialize()`. It calls
`sqlite3_config(SQLITE_CONFIG_MALLOC)` in its load function and does not
check the result: when another user of the same SQLite (esqlite) has
initialized SQLite before, the call fails, and SQLite keeps its
allocator (this is not a problem).

**Workaround in BEAM.com.** One SQLite for both NIFs, compiled without
these two options, and with the options of exqlite that esqlite did not
have (`SQLITE_ENABLE_RBU`, `SQLITE_ENABLE_DBSTAT_VTAB`, `HAVE_USLEEP`).

**Possible upstream fix.** Call `sqlite3_initialize()` in the load
function, after `sqlite3_config()`, and ignore `SQLITE_MISUSE` from
`sqlite3_config()` explicitly.

### E4. elixir_make: no way to skip the build of a NIF that is present

**Symptom.** On a computer without a C compiler, `mix deps.compile`
stops in exqlite and bcrypt_elixir, although the emulator has their NIFs
(static NIFs). exqlite first downloads a compiled NIF for the platform
(cc_precompiler), which the emulator does not use.

**Cause.** elixir_make always runs `make` (the `MAKE` variable, else
`make`), unless a precompiled file is already in `priv`. Only exqlite
has a switch (`EXQLITE_USE_SYSTEM`), and it only stops the download.

**Workaround in BEAM.com.** The tools set `MAKE` to a `make` of the file
(`beam_com_make`), which does nothing for the packages whose NIFs are
linked, and runs the real `make` for the other ones. They also set
`EXQLITE_USE_SYSTEM=1`.

**Possible upstream fix.** An option of elixir_make (for example an
application or environment setting with a list of applications) that
skips the native build, for runtimes that have the NIFs built in
(static NIFs).

### E5. vix: global functions with common names, and a precompiled libvips

**Status:** vix 0.44.0.

**Symptom.** The emulator does not link with the NIF of vix:
`raise_exception` is defined two times (in the NIFs of vix and crypto).
Without `force_build`, `mix deps.compile` downloads a precompiled NIF
and a shared libvips, which beam.com cannot load.

**Cause.** The C files of vix give their helper functions global names.
vix uses `cc_precompiler`, and elixir_make runs `make` for it only when
the package is in its env `force_build`.

**Workaround in BEAM.com.** `build_vix_nif` in `scripts/steps.sh` joins
the objects of the NIF with `ld -r`, and keeps one global name,
`vix_nif_init` (`objcopy --keep-global-symbol`). `beam_com_make:
force_build/0` names each package with a linked NIF.

**Possible upstream fix.** `static` helper functions in vix, or one
prefix for their names.

### E6. libvips: -DHAVE_CONFIG_H in vips.pc

**Status:** libvips 8.18.7.

**Symptom.** The NIF of vix does not compile with the flags of
`pkg-config --cflags vips`: `erl_nif.h` reads a `config.h` that does not
exist.

**Cause.** `vips.pc` gives `-DHAVE_CONFIG_H`, a flag for the build of
libvips itself. `erl_nif.h` includes `config.h` when that macro is
defined.

**Workaround in BEAM.com.** `build_vix_nif` removes the flag.

**Possible upstream fix.** No `-DHAVE_CONFIG_H` in the `Cflags` of
`vips.pc`.

## glib

Seen with glib 2.90.0 and cosmocc 4.0.2, for the NIF of vix
(`scripts/libvips.sh`).

### G1. g_unix_fd_query_path() has no implementation for Cosmopolitan

**Symptom.** glib does not compile: `#error "g_unix_fd_query_path() not
supported on this platform"` in `glib/glib-unix.c`.

**Cause.** The function has a branch for each OS, and Cosmopolitan
defines none of their macros (`__linux__` and others).

**Workaround in BEAM.com.** `patches/libvips/glib-cosmopolitan.patch`:
with Cosmopolitan, the function gives `G_FILE_ERROR_NOSYS`, as on Hurd.
libvips does not call it.

**Possible upstream fix.** A branch for `__COSMOPOLITAN__` that reads
`/proc/self/fd` on Linux and uses `F_GETPATH` on the BSDs and macOS.

## aom (the AV1 codec of libheif)

Seen with aom 3.15.3 and cosmocc 4.0.2, for the AVIF of vix
(`scripts/libvips.sh`).

### A1. The CPU check of aarch64 does not know Cosmopolitan

**Symptom.** aom does not compile for aarch64:
`#error "Runtime CPU detection selected, but no CPU detection method
available for your platform"` in `aom_ports/aarch64_cpudetect.c`.

**Cause.** The headers of Cosmopolitan remove `__linux__`
(`libc/integral/normalize.inc`), because a program also runs on other
systems. The file has a branch for each OS, and none of them matches.

**Workaround in BEAM.com.** `patches/libvips/aom-cosmopolitan.patch`: the
branch of Linux (`getauxval(AT_HWCAP)` and `AT_HWCAP2`) also applies to
`__COSMOPOLITAN__`. `getauxval()` gives 0 on the other systems, and aom
then uses Neon only. x86_64 uses `cpuid`, which needs no change.

**Possible upstream fix.** A branch for `__COSMOPOLITAN__`, or a check
for `getauxval()` in place of the check for `__linux__`.

## Blink (the x86-64 emulator)

Seen with Blink at commit `f006a4f` (github.com/jart/blink), in the
WebAssembly spike (docs/history/WASM-LOG.md). The patch
`wasm/blink/blink.patch` had the fixes of B1 to B3.

**Status: obsolete** for BEAM.com: the Blink spike ended, and its
directory is not in the repository now (the commit `f2333d9` has it).
The items stay for the Blink project.

### B1. Blink does not take the command line of the APE loader

**Symptom.** Under Blink, `beam.com` fails to start itself again (for
example for `erl_child_setup`): "blink: command not found: -".

**Cause.** Under Blink, `/proc/self/exe` is Blink, so `beam.com` thinks
an APE loader runs it, and starts `blink - PROGRAM ARGV0 ARGS...`, the
command line of the APE loader. Blink takes `-` as the program.

**Fix in the spike.** Blink takes `- PROGRAM ARGV0 ARGS...` as `-0`
(`argv[0]` given).

**Possible upstream fix.** The same in Blink; or Blink gives the guest
path for `/proc/self/exe`.

### B2. The Emscripten build of Blink calls `emscripten_sleep()`

**Symptom.** With pthreads, the WebAssembly build stops at the first
`poll()` without an event: "Please compile your program with async
support".

**Cause.** For the browser, Blink gives the event loop back in `poll()`
and `read()` with `emscripten_sleep()`, which needs Asyncify. Also, the
`poll()` of Emscripten does not wait for its timeout.

**Fix in the spike.** With pthreads (and `PROXY_TO_PTHREAD`), Blink does
not run on the main thread and can block: `poll()` waits for its timeout
in short `usleep()` steps.

### B3. Blink does not exit with guest threads in WebAssembly

**Symptom.** After `exit_group()`, Node.js does not exit, and the output
that Emscripten holds is lost. Native Blink also stops for some time at
the exit of `beam.com` ("kill9'd thread after 10 tries").

**Cause.** Blink stops the other threads with `pthread_kill()`, and the
Workers of Emscripten get no signals.

**Fix in the spike.** In the Emscripten build, `exit_group()` calls
`emscripten_force_exit()`.

### B4. A static glibc program crashes in `exit()`

**Symptom.** A static program of glibc 2.39 (Ubuntu 24.04, `gcc
-static`) jumps to an address on the stack in `exit()` and gets SIGSEGV,
under native Blink and in WebAssembly. Programs of Cosmopolitan are not
affected.

**Not fixed.** Not needed for BEAM.com.

## rustler

Seen with rustler 0.38.0, for a NIF library in WebAssembly
([`NIFS.md`](NIFS.md)), and for a static NIF of beam.com
(`build_rust_nif` in `scripts/steps.sh`).

### R1. rustler cannot build for `wasm32-wasip1`

**Status:** rustler 0.38.0 and 0.39.0.

**Symptom.** `cargo build --target wasm32-wasip1` of a rustler NIF stops.
With 0.38.0: `unresolved imports libc::RTLD_GLOBAL` and `cannot find type
ErlNifEvent`. With 0.39.0: `rustler only supports unix and windows targets`
and `Rustler relies on unwinding`.

**Cause.**

- 0.38.0 fills its table of `enif_*` functions with `dlsym()` at run time on
  each system but Windows. WebAssembly has no `dlsym()`.
- 0.39.0 links the functions directly, but not for this target. Since Rust
  1.96, the linker refuses a function with no definition and no name of its
  module.
- `ErlNifEvent` has a type only for `unix` and `windows`.
- 0.39.0 refuses `panic = "abort"`. The std of this target has no unwinding.
- The host of a module needs its allocator, and Cargo exports none.

**Workaround in BEAM.com.** A patch for each version
([`patches/rustler/`](../patches/rustler), not used by the build of
BEAM.com). Each `enif_*` function is an import of the module `env`,
`ErlNifEvent` is a `c_int`, and rustler exports `erl_nif_wasm_malloc` and
`erl_nif_wasm_free`. CI builds `tests/programs/lol_html_check` with the patch
of 0.39.0, and runs it natively and at the edge.

**Possible upstream fix.** The same change. It does not change the other
targets.

### R2. rustler finds the NIF functions with dlsym()

**Status:** rustler 0.39.0, as a static NIF of beam.com (rusty_csv 0.5.0).

**Symptom.** A NIF of rustler links into the emulator as a static NIF
(it exports `CRATE_nif_init`), but its init function calls `dlopen()`
and `dlsym()`. A static beam.com has no dynamic loader.

**Cause.** The same as R1: rustler fills its table of `enif_*`
functions at run time (`src/sys/nif_filler.rs`).

**Workaround in BEAM.com.** `c_src/rust/enif_table.c` has a table of
the functions of `erl_nif_api_funcs.h` (the build makes `enif_names.h`),
and `beam_rs_dlopen()` and `beam_rs_dlsym()` find them in it.
`build_rust_nif` redirects the calls of the crate to these functions.

**Possible upstream fix.** An option of rustler for a static NIF: direct
calls to the `enif_*` functions, as a NIF in C makes.

### R3. rustler_precompiled downloads a native library, or needs rustler

**Status:** rustler_precompiled 0.10.1, rusty_csv 0.5.0.

**Symptom.** Mix downloads the precompiled NIF of a package, which
beam.com cannot load. With `force_build`, the compilation stops:
"Rustler dependency is needed to force the build". rustler is an
optional dependency of these packages.

**Cause.** rustler_precompiled downloads a NIF, or calls `use Rustler`
when the module `Rustler` is loaded. Without `skip_compilation?`,
rustler runs `cargo`.

**Workaround in BEAM.com.** `beam_com_rustler:force_build/1` sets the
environment variable `RUSTLER_PRECOMPILED_FORCE_BUILD_ALL`, and
`skip_compilation?` for each linked crate. beam.com has a module
`Rustler` with only `__using__/1` (`src/beam_com/Elixir.Rustler.erl`): it
gives the module of the NIF an `on_load` function that loads the static
NIF, and stops the compilation for a crate that is not linked (or, with
`BEAM_COM_UNLINKED_NIFS=stub`, compiles the module with no NIF). The
package rustler, when a project has it, comes first in the code path.

Caution: `use RustlerPrecompiled` reads `force_build_all` with
`Application.compile_env/3`. When `force_build/1` set it in the
application env, Elixir recorded the value, and a release whose
`sys.config` does not set it stopped at boot (issue 147). A value from the
environment variable, the default of `compile_env/3`, is not recorded.
`use Rustler` of the package rustler reads `skip_compilation?` in the
same way, so a project with that package must also set it in its config.

**Possible upstream fix.** An option of rustler_precompiled (or an env)
for runtimes that have the NIFs built in, as for E4.

### R4. rusty_csv reads Mix.Project.config() when it compiles

**Status:** rusty_csv 0.5.0.

**Symptom.** `beam.com DIR -o OUT` cannot compile rusty_csv:
`Mix.ProjectStack` is not alive.

**Cause.** `RustyCSV.Native` reads its version from
`Mix.Project.config()` at compile time. The builder of beam.com compiled
a dependency with no Mix project on the stack.

**Workaround in BEAM.com.** The builder compiles each Mix dependency
with its project on the stack of Mix (`beam_com_elixir:in_project/2`),
as Mix does.

**Possible upstream fix.** None needed: Mix compiles a package in this
way.

## PDFium (the NIF of ex_pdfium)

Seen with PDFium `chromium/7881` (the version of pdfium-render 0.9.3),
built by `scripts/pdfium.sh` with GCC of cosmocc 4.0.2 and the settings
of the musl builds of bblanchon/pdfium-binaries. The patches are in
`patches/pdfium`.

### P1. `build/build_config.h` finds no platform

**Symptom.** 390 of 1121 steps of the first build stopped in
`build/build_config.h`: "Please add support for your platform".

**Cause.** The compiler of cosmocc defines `__COSMOPOLITAN__`, and not
`__linux__`.

**Workaround in BEAM.com.** `build-cosmopolitan.patch` gives `OS_LINUX`
for `__COSMOPOLITAN__`, before the check of `__linux__`.

### P2. Abseil puts the signal numbers in a `constinit` table

**Symptom.** `absl/debugging/failure_signal_handler.cc` does not compile.

**Cause.** The signal numbers of Cosmopolitan are variables (as the
`POLL*` values of C3), and `ABSL_CONST_INIT` needs constants.

**Workaround in BEAM.com.** `abseil-cosmopolitan.patch` takes out
`ABSL_CONST_INIT` of this table for `__COSMOPOLITAN__`.

### P3. The zlib of Chromium includes `asm/hwcap.h` on aarch64

**Symptom.** `cpu_features.c` does not compile for arm64: cosmocc has no
`asm/hwcap.h`.

**Workaround in BEAM.com.** `zlib-cosmopolitan.patch` gives the bits
`HWCAP_CRC32` and `HWCAP_PMULL` of Linux aarch64. On another system,
`getauxval()` gives 0, and zlib uses its plain code.

### P4. The stack protector

See C8 (aarch64: no `__stack_chk_guard`) and C44 (x86_64: a crash on
macOS and Windows).

## fine (C++ NIFs)

### F1. A C++ NIF with exceptions does not build for wasm32-wasi

**Status:** fine 0.2.0 and lazy_html 0.1.17, Zig 0.17.1. (fine 0.1.6
and lazy_html 0.1.13 with Zig 0.17 and wasi-sdk 27 before.)

**Symptom.** The link of a NIF library that throws (fine throws for
each argument error, and for `fine::raise`) fails for `wasm32-wasi`:
`__cxa_throw` is undefined. WAMR 2.4.5 has the opcodes of exceptions
only in its classic interpreter, not in the fast interpreter or the AOT
code that BEAM.com uses.

**Workaround in BEAM.com.** [`patches/fine/0001-no-exceptions.patch`](../patches/fine/0001-no-exceptions.patch)
and [`patches/lazy_html/0.1.17/0001-no-exceptions.patch`](../patches/lazy_html/0.1.17/0001-no-exceptions.patch):
with `-fno-exceptions -DFINE_NO_EXCEPTIONS`, an error is pending, the
NIF function returns, and the wrapper of fine raises it
([`NIFS.md`](NIFS.md), "C++").

**Possible upstream fix.** A mode of fine with no exceptions, as in the
patch.

### F2. A variant formats the whole term for each type that it tries

**Status:** fixed in fine 0.2.0. Seen with fine 0.1.6
(`Decoder<std::variant<...>>`), with and without exceptions.

**Symptom.** `LazyHTML.from_tree/1` of a tree with a depth of 20,000
takes 14.7 s with the native NIF of the hex package (96 s with the AOT
file of a NIF library in WebAssembly). The time grows with the square of
the depth. All the samples of gdb were in `fine::format_term()`, in
`enif_snprintf()`.

**Cause.** lazy_html decodes each node of the tree as
`std::variant<binary, tuple, comment>`. For an element, the decoder of
the binary fails first, and its error message holds
`format_term(term)`. `enif_snprintf("%T")` formats the whole term (the
subtree) before it cuts the text at 100 characters. The variant then
drops the error and tries the next type. So each level formats all the
levels below it.

**Fix in fine 0.2.0.** A decoder gives a `DecodeError` that holds the
term, and only `DecodeError::message/1` formats it. A variant drops the
error of a type that fails, with no text. BEAM.com had
`patches/fine/0002-quiet-variant.patch` for fine 0.1.6: while a variant
tried a type that was not its last one, `format_term()` gave an empty
text. `from_tree` then took 51 ms with the AOT file.

## wasi-libc

Seen with the wasi-libc of Zig 0.17.0, for a NIF library in WebAssembly
([`NIFS.md`](NIFS.md)).

### WL1. The preopened directories `/` and `.` get the same prefix

**Symptom.** A module with the WASI directories `/` and `.` opens an
absolute path, such as `/tmp/x.db`, in the work directory, or it does
not find it (`ENOENT`).

**Cause.** wasi-libc removes the leading `/` and `./` of each prefix
(`libc-bottom-half/sources/preopens.c`), so both prefixes are empty, and
the last directory wins for every path. The work directory of wasi-libc
starts as `/`, so a relative path and an absolute path look the same.

**Workaround in BEAM.com.** WASI gets only `/`, and the headers of
`beam.com --nif-include` export `chdir()`: `c_src/wasm/nif_wasm.c` calls
it with the work directory of the VM. A module without that export
(for example a rustler NIF) also gets `.`, so only its relative paths
work.

**Possible upstream fix.** Keep `/` as a prefix that matches only
absolute paths, or start the work directory of wasi-libc from the
environment (for example `PWD`).

## TinyCC

The C compiler of the C code of NIFs (`scripts/tcc.sh`): the branch mob,
commit 3d75aa8 (2026-12-18), built with `cosmocc`, for Linux on x86_64
and arm64.

### T1. `wchar_t` of Linux for arm64 has a sign

`include/tccdefs.h` gives `int` for `__WCHAR_TYPE__` on Linux for each
CPU. The ABI of arm64 has an unsigned `wchar_t`, and `bits/alltypes.h` of
musl for aarch64 has `unsigned`. A file that includes `stddef.h` (of
TinyCC) and then `wchar.h` stops:

```
error: incompatible types for redefinition of 'wchar_t'
```

Workaround: `patches/tinycc/0001-wchar-arm64.patch`. The same change is
the fix upstream.

### T2. The assembler of arm64 does not know `prfm`

brotli has `__asm__ __volatile__("prfm pldl1keep, %0" ...)` for a compiler
that is not GCC on arm64. TinyCC gives an error. The instruction only
reads memory into the cache early.

Workaround: `patches/tinycc/0002-prfm-arm64.patch` reads the line and
writes a `nop`. A fix upstream would write the instruction.

### T3. `abs()` is a call

`include/tccdefs.h` has no `abs`, `labs` or `llabs`, and a compiler such
as GCC writes their code itself. Thus a shared object of TinyCC names
them, and the precompiled libraries of GCC do not, so the loader of
`beam.com` did not have them. `c_src/tcc/small.c` puts them into
`libtcc1.a`.

### T4. `__sync_add_and_fetch` and `__atomic_exchange_n` are not there

GCC and Clang have the functions `__sync_*` and `__atomic_*_n` with no
header. TinyCC has the functions without `_n`, which take pointers, and
three of the others in `stdatomic.h`. The package cache_tab calls
`__sync_add_and_fetch`.

Workaround: `patches/tinycc/0003-sync-builtins.patch` defines them in
`include/tccdefs.h`.

### T5. A `__thread` variable of a shared object for arm64 is in the program

With `-shared`, the code of arm64 reads a `__thread` variable at a fixed
offset from the thread pointer (the local exec model). That offset is
right only in the program. So a NIF library read and wrote the first
bytes of the thread-local data of `beam.com`, with no error, and on macOS
it stopped with a SIGSEGV at 0x10.

Workaround: `patches/tinycc/0004-thread-local.patch` gets the offset from
the GOT (the initial exec model), as x86_64 does. The same change is a
fix upstream.

The patch also changes the code of x86_64, which is correct: `%fs` is
only in the instruction that reads the thread pointer, so the loader
needs no stub on Windows and macOS ("Thread-local data on Windows and
macOS" in [`NIFS.md`](NIFS.md)).

### T6. The code is slow

This is no fault. TinyCC reads the source one time and writes the code of
each expression at once. It does not know the next uses of a variable, so
each variable is in memory. Thus the code of a hash or a compression took
up to 15 times as long as the code of `gcc -O2`, and 0.9 to 2 times as
long as the code of `gcc -O0`.

`patches/tinycc/0005-division-and-copies.patch` to
`0008-arm64-registers.patch` make the code 1.1 to 3.7 times as fast
([`NIFS.md`](NIFS.md), "C code of a project"):

- The parser reads the tokens of a function two times. The first time
  makes no code and no data. It counts the uses of each variable, with
  more for a use in a loop, and finds the variables that must be in
  memory: a use of the address, `volatile`, or a type that is not an
  integer or a pointer. The second time makes the code. The variables with
  the most uses are in registers that a call keeps, and two variables can
  have the same register when their scopes are apart.
- A function with `asm`, `setjmp()` or `getcontext()` has all its
  variables in memory. So has each function with `-O0` and `-g`.
- A small `static` or `inline` function has no call. The parser reads its
  tokens at the place of the call, in a scope of its own. An argument that
  is a constant, or a variable that the function does not change, needs no
  copy. Such functions use the same places in the frame one after the
  other, except when a `goto` of the caller goes back.
- A division by a constant, a rotation, a small copy, a comparison with a
  jump and an address with an index are one or a few instructions.
- `.eh_frame` has the places of the old values of the registers, so an
  exception of C++ can go through the C code.

SQLite (9.6 MB of C) compiles in 0.2 seconds in place of 0.1, and its code
has about the same size. When the two passes do not see the same
variables, which would be a fault of the patches, the compiler reads the
file again with all variables in memory and says so.

The checks, for x86_64 and arm64:

- `tests2` of TinyCC, and the 2,296 programs of `gcc.c-torture` and
  `gcc.dg/torture` of GCC 16 that TinyCC passes with no such patches,
  give the same result, also with `-g` and `-O0`. One of them, `pr71132`,
  reads variables with no value, so its result is not fixed.
- 1,440 random programs of csmith and of expressions, with small functions,
  and programs with divisions and rotations give the same result as with
  GCC or Clang.
- The compiler itself, built with the address and undefined behavior
  sanitizers of GCC, reports nothing on these files and on SQLite.
- An exception of C++ goes through a function with variables in registers,
  and the caller has the values of its registers.

### T7. A constant of the type `double` can have a wrong last bit

`gen_opif()` computes a constant expression such as `0.1 + 0.2` with the
`long double` of the computer that compiles, and then rounds the result
to a `double`. A `long double` of x86_64 has 64 bits, which is too few: 1
of 3,000 random operations had another last bit than the same operation at
run time. On arm64 it has 113 bits, and the result is right. So the same
source gave two results.

Workaround: `patches/tinycc/0009-constant-doubles.patch` computes with a
`double`. The same change is a fix upstream.

### T8. An attribute that changes a type has no effect, with no message

TinyCC ignores an attribute that it does not know, and tells it only with
`-Wunsupported`. For most attributes, this is right. These change a type
or a call, so the code was wrong:

- `__attribute__((mode(NAME)))`. Only the form `__mode__(__QI__)` before
  the name of the variable or of the type worked. `typedef unsigned t
  __attribute__((mode(QI)))` had 4 bytes in place of 1. `mode(TI)` is an
  integer of 128 bits, which code for elliptic curves uses, and it had 32
  bits. `__word__` had 32 bits on a CPU of 64 bits.
- `vector_size(N)` and `ext_vector_type(N)`: the type was one element.
- `scalar_storage_order("big-endian")`, `ms_struct` and `ms_abi`.

The type `__int128` is not there either. Its error was `';' expected`,
which does not name it.

Workaround: `patches/tinycc/0010-type-attributes.patch`. The modes for
integers of 8 to 64 bits work in each form and place, as in GCC, and the
others are errors. Six more programs of `gcc.c-torture` pass (`memclr`,
`memcpy-a1` to `memcpy-a8`, `misalign`). In a survey of 44 packages of
Hex, no C file uses such an attribute. The compiler for the edge had an
error for them before.

### T9. An exception of C++ finds no handler

TinyCC links the objects of other compilers, and writes the search table of
the unwinder (`.eh_frame_hdr`). The table had only the records with the
augmentation `zR`. A function of C++ with a destructor or a `catch` has
`zPLR`: a personality function (P) and a table of its handlers (L). The
unwinder did not find it, and `throw` called `std::terminate()`. On arm64,
clang writes the addresses of these tables with 64 bits
(`R_AARCH64_PREL64`), which the linker did not know.

Workaround: `patches/tinycc/0011-unwind-table-of-cxx.patch` reads each
augmentation of GCC and clang.

### T10. The linker does not know what a C++ compiler needs

- `SHT_GROUP`: each object has a copy of each inline function that it uses.
  The linker kept all of them.
- `.init_array.N`: a constructor with a priority did not run, because the
  section stayed next to `.init_array`.
- `STV_HIDDEN`: a shared object showed its hidden names.
- `NAME@plt`: the linker cut the name at 200 bytes, so two templates with
  long names gave "defined twice".

Workaround: `patches/tinycc/0012-objects-of-cxx.patch`. It also has
`-Wl,--gc-sections`, because a program uses a small part of libc++. A NIF
with exceptions, `std::string` and `std::map` has 198 KB with it and 320 KB
without it.

### T11. `cmpq $0, name@GOTPCREL(%rip)` reads the wrong bytes

The linker used the distance -4 for each relocation of the GOT on x86_64,
and not the addend of the relocation. GCC and clang test a weak function
with this instruction, which has a constant of one byte after the address,
so the addend is -5. The test read seven bytes of the entry and one byte of
the next entry. When that byte was not 0, the code called the address 0.

```c
extern void maybe(void) __attribute__((weak));
void f(void) { if (maybe) maybe(); }   /* gcc -O2 -fPIC -c, tcc -shared */
```

Workaround: `patches/tinycc/0013-got-addend.patch`.

### T12. x86_64: a `long double` argument after another one is wrong

The conversion of a `double` or a `float` to a `long double` calls
`save_reg(RC_ST0)`. The function takes a register, and `RC_ST0` is a class
of registers, so nothing is saved. With two such arguments, both values are
on the stack of the FPU, and the code for an argument takes two values from
it: `fstpt` one, and `vpop()` one more.

```c
long double f(long double, long double);
volatile double x = 3, y = 2;
long double g(void) { return f(x, y); }   /* f gets a NaN and 2 */
```

Workaround: `patches/tinycc/0014-long-double-arguments.patch`.

### T13. An `unsigned` result of a function has garbage in its upper half

The ABI of x86_64 and of arm64 leaves the upper 32 bits of the register of a
32-bit result undefined. TinyCC takes them as 0: an `unsigned` result as an
index, or as a value of 64 bits, uses the whole register. GCC compiles
`unsigned f(unsigned long x) { return x; }` to one `mov` of 64 bits.

```c
unsigned f(unsigned long);              /* from GCC */
int g(int *a) { return a[f(0x100000001)]; }   /* must be a[1] */
```

Workaround: `patches/tinycc/0015-32-bit-results.patch`.

## LLVM

The C++ compiler that `beam.com` downloads (`scripts/cxx.sh`): clang 19.1.0
of `cosmocc`, with libc++, libc++abi and compiler-rt 19.1.0.

### LL1. The memory of a `thread_local` object is free before its destructor

With `-femulated-tls`, a `thread_local` variable is in memory that the
destructor of a pthread key frees. libc++abi calls the destructors of these
objects from another key, or from `__cxa_thread_atexit_impl()`. The order of
two keys has no rule, and the `__cxa_thread_atexit_impl()` of Cosmopolitan
runs after the destructors of all keys (glibc: before them). compiler-rt
keeps the memory for one more round of the destructors, but only on Android.

Workaround: `patches/llvm/compiler-rt.patch` does it here too, and libc++abi
always uses its own key (`-D__cxa_thread_atexit_impl=beam_com_none`).

## xcc

The C compiler that makes WebAssembly for the edge (`scripts/xcc.sh`):
`wcc` of [xcc](https://github.com/tyfkda/xcc), commit f4f2af4
(2026-12-21), built with `cosmocc`. Random programs found most of these
items: expressions, structures and csmith programs, each compared with
clang for wasm32. The workarounds are in `patches/xcc`.

### XC1. A value of a small type leaves its range

`++` of an `unsigned char` in memory, `u8 x = a + b` and a shift of a
`short` kept bits above the type, so the next comparison was wrong.
SQLite reported "database disk image is malformed" for this reason.

Workaround: `0003-wasm-code.patch` brings the value into its range after
each operation, and `0001-front-end.patch` does the same for constants.

### XC2. The types of the arithmetic

The usual arithmetic conversions of C were not complete: an `unsigned`
and a `long long`, a comparison of a signed with an unsigned value, the
result of `? :`, and `x * 0.0`, which is not 0 for each `x`.

Workaround: `0001-front-end.patch` has one function for the conversions.

### XC3. The layout of bit fields

A bit field did not share the bytes of a field of another type, `#pragma
pack` had no effect, and `aligned` worked only for a structure. Thus a
structure was not the same as in the other objects.

Workaround: `0001-front-end.patch` follows the ABI of clang. A bit field
of more than 57 bits that starts in a byte of a packed structure is an
error.

### XC4. `-NEG` with `#define NEG -1` is `--1`

The preprocessor writes text, and it put no space between two tokens.

Workaround: `0002-preprocessor.patch` writes a space where two tokens
would be another token.

### XC5. `goto`

`wcc` had only a `goto` out of blocks, and a `case` in the loop of its
`switch` was an error (Duff's device).

Workaround: `0003-wasm-code.patch` gives a function with another `goto` a
loop with a `br_table` over its labels.

### XC6. The linker takes only its own objects

The linker stopped at the sections, the alignments and the element
segments of an object of LLVM. It also gave a module that the engine
refuses when a call and a function have different types.

Workaround: `0004-linker.patch`. Now the C library comes from `wcc` too.

### XC7. `longjmp` after `if (setjmp(env)) return -1;`

`wcc` put a `try` around one branch of the `if` only, so a `longjmp` from
the code after the `if`, the usual form, was an exception that nothing
caught. A `setjmp` in another statement was an error.

Workaround: `c_src/wcc/traverse_setjmp.c`. A function with `setjmp` has the
loop of XC5 with a `try` in it, and `longjmp` jumps to a label.

### XC8. The code after `do { if (x) break; abort(); } while (0)`

`wcc` took the end of this loop for code that cannot run, and the same for
a `continue`. When the function had a `return` after it, the function
ended with `unreachable`, so each call stopped with a trap. Only a warning
"unreachable" showed it. The `ABORTIF` of picosat has this form.

Workaround: `0001-front-end.patch` counts the `break` and the `continue`
of a loop, and `0003-wasm-code.patch` makes each `return` a real one when
the function ends with `unreachable`.

### XC9. One function that does not exist stops the link

A library that calls a function that wasi-libc does not have, such as
`sqlite3_load_extension()` in the NIF of esqlite, gave the error
"undefined symbol", and no library. `--allow-undefined` makes an import of
it, and then the engine refuses the module.

Workaround: with `-shared`, `0004-linker.patch` makes a function with
`unreachable` in its place, with a warning. A program (`-o` without
`-shared`), a weak function and an import with its own name stay as they
were.

### XC10. A value of 64 bits in a `long` has no warning

A `long` has 32 bits. `(unsigned long)x` of an `unsigned long long` loses
half of the value, and neither `wcc` nor clang with `-Wall` tells it. The
code of siphash 3.2.0 for Hex does this, and its hash was wrong at the
edge without a message.

Workaround: `0001-front-end.patch` has a warning for each conversion to
the type `long` of the source, not to `size_t`, `ssize_t`, `ptrdiff_t`,
`intptr_t` and `uintptr_t`. `-w` does not hide it, and `-Wno-long-bits`
does. In 12 packages of Hex that compile for the edge, only siphash gets
it (XC16).

### XC11. A header that includes itself stops `wcc` with a signal

There was no limit for `#include`, so the stack of the compiler ended.

Workaround: `0002-preprocessor.patch` stops with an error after 200
levels, the limit of GCC.

### XC12. A `memcpy()` of 4 bytes is a call

Portable C code reads a number at any address with `memcpy()` of a
constant size, and expects a load. `wcc` called the function of the C
library: the compression of lz4 took 8 times the time of clang.

Workaround: `0003-wasm-code.patch` makes loads and stores of `memcpy()`,
`memmove()` and `memset()` with a constant size of 32 bytes or fewer. All
loads come first, because the areas can overlap. Not with `-fno-builtin`,
and not when the file has its own function of this name. The compression
now takes 2.3 times the time of clang.

### XC13. The address of a member is an addition

A load and a store of WebAssembly have an offset, which `wcc` did not
use. A variable in memory was below the base pointer, so its offset was
negative.

Workaround: `0003-wasm-code.patch` puts the base pointer at the low end of
the frame, and gives the offset of a variable, a member and a constant
index to the instruction. This follows clang: the engine adds the offset
with no overflow, so a pointer must be in its object, as C asks.

### XC14. The linker keeps unused functions

An object of the C library went into the output as a whole, with the
functions and the imports of WASI that nothing uses.

Workaround: `0004-linker.patch` marks what the exports and the
constructors reach, over the relocations, and leaves out the other
functions and data. A symbol of LLVM with the flag "exported" or "no
strip" stays. The libraries of 12 packages of Hex are 6 to 43 % smaller.
`-Wl,--no-gc-sections` turns it off.

### XC15. A weak function that no object defines

`if (hook) hook();` with a weak `hook` calls the function only when an
object defines it. `wcc` took each function for one that exists, so the
code called it, and the linker stopped at such a symbol of an object of
LLVM. `!hook` was an error.

Workaround: `0001-front-end.patch` compares the address of a weak symbol
with 0, and `0004-linker.patch` gives it the address 0 when no object
defines it.

### XC16. No `long` of 64 bits

Code for Linux and macOS can need a `long` of 64 bits (XC10). GCC has
`-mlong64` for such a case on MIPS, and no compiler has it for wasm32.

Addition: `0001-front-end.patch`, `0003-wasm-code.patch` and
`0005-driver.patch` have `-mlong64`. The word `long` and a literal with
`L` have 64 bits in the files of the user, in a type of its own. They
have 32 bits in the headers of `wcc`, of wasi-libc and of Erlang, so the C
library is the same one. With the option:

- A call of a function of a header with a `long` in its type, such as
  `strtoul()` or `enif_make_long()`, is a call of the one for 64 bits.
- A `long` for `...` has 32 bits, because `printf()` reads it so.
- It is an error to use a pointer to such a `long` as a pointer to a
  `size_t`, to a `long` of a header, or to a pointer. They have the same
  size on a computer with 64 bits, and not here.

The macro `__WCC_LONG64__` is there, and `__ILP32__` is not. The tests
compare random programs of csmith with clang for x86_64, and SQLite with
its result for wasm32.

### XC17. `\u00e9` in a text, and escapes in a wide text

`"\u00e9"` gave the text `u00e9`, with no message. A wide text went through
bytes: `L"\x1a1"` lost its high bits, `L"a\0b"` ended at the 0, and the
lexer read the escapes of `L"\\n"` two times, so it gave a new line.

Workaround: `0001-front-end.patch` reads `\u` and `\U`, keeps the characters
of a wide text in UTF-8 until the end, and reads each escape one time.

## OpenSSL

Seen with OpenSSL 4.0.3, built with its assembly code by `step_openssl`
of `scripts/steps.sh` (`docs/INTERNALS.md`, "Crypto and TLS").

### SSL1. aarch64: SM4-XTS and the SVE code of ChaCha20 write x18

**Problem.** These functions of OpenSSL 4.0.3 keep a value in x18:

- `vpsm4_xts_encrypt` and `vpsm4_ex_xts_encrypt`
  (`crypto/sm4/asm/vpsm4-armv8.pl`, `vpsm4_ex-armv8.pl`).
- `ChaCha20_ctr32_sve` (`crypto/chacha/asm/chacha-armv8-sve.pl`).
  `ChaCha20_ctr32` of `chacha-armv8.pl` calls it on a CPU with SVE.

On macOS and on Windows on ARM64, x18 is the platform register, and the
system can change it at any time. The other aarch64 assembly code of
OpenSSL does not write x18.

**Workaround in BEAM.com.** `patches/openssl/0002-aarch64-registers.patch`
keeps only `sm4-armv8.S` (the SM4 instructions) and builds the C code of
vpsm4. It builds no SVE code of ChaCha20, and `ChaCha20_ctr32` goes to
the NEON or scalar code. `check_openssl_asm` of `scripts/steps.sh` stops the build when an
aarch64 instruction of `libcrypto.a` writes x18.

**Possible upstream fix.** Use another register in the XTS code of
vpsm4 and vpsm4_ex and in the SVE code of ChaCha20, as the other modules
do for Apple and Windows.

### SSL2. aarch64 on XNU: the SIGILL probes of the CPU features

**Status:** OpenSSL 4.0.3 with Cosmopolitan Libc, aarch64 half on macOS.
Seen on an Apple M5 Pro with macOS 27.2.1 (issue 225), with the build of
`8e264be`. The runners of CI (Apple M1, virtual, macOS 26.7.2 and 27.0.1)
do not show it.

**Symptom.** The first load of the crypto NIF does not end:
`beam.com elixir -e ':code.ensure_loaded(:crypto)'` hangs, and thus each
hash, each TLS call and `mix local.hex`. In a sample of the stopped VM,
one scheduler is at one address in each of 2,536 samples, in the load of
the NIF. With `OPENSSL_armcap=0x987d`, which skips the probes, crypto
loads in about 1 s and gives the correct SHA-256.

**Cause.** The SIGILL probes. Which probe does not end is not known: the
address is in a build that we do not have. `OPENSSL_cpuid_setup()` of
`crypto/armcap.c` has three paths: `__APPLE__` (sysctl), `getauxval()`,
and the SIGILL probes. Cosmopolitan Libc does not define `__APPLE__`, so
the aarch64 half took the probes on macOS too. Eleven probe
instructions run, and those of SM3, SM4, SVE, SVE2 and RNDR give SIGILL
when the CPU does not have the feature, and a handler leaves with
`siglongjmp()`. The probes are the one step of the load that depends on
the CPU. Before the assembly code of OpenSSL, the aarch64 half had no
`armcap.c` and ran no probe.

**Workaround in BEAM.com.** `patches/openssl/0003-xnu-cpu-features.patch`:
on XNU (`IsXnu()` at run time), the features come from sysctl, as on the
path of `__APPLE__`: NEON, AES, PMULL, SHA-1 and SHA-256 on each 64-bit
Apple CPU, and SHA-512 and SHA-3 from `hw.optional.armv8_2_sha512` and
`hw.optional.armv8_2_sha3`. Without `sysctlbyname()` (an APE loader
older than version 10), the result is the features of each Apple CPU.
The other systems keep the probes. The variable `OPENSSL_armcap` still
sets the features by hand, also on macOS: `OPENSSL_armcap=0` turns off
all the assembly code paths that need a feature.

On the Apple M5 Pro of the report, the build of `cee9069` with this patch
loads crypto in about 1 s with no `OPENSSL_armcap`. A TLS 1.3 connection
with `verify_peer` and `mix local.hex --force` also work there.

**Possible upstream fix.** In OpenSSL, select the path of sysctl at run
time when the system is XNU, for a libc that runs on more than one
system.

