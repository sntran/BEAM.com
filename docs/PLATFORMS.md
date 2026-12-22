# Platforms and limits

One file runs on all the systems below, on x86_64 and aarch64. CI tests
each row, except WSL2 (see below) and OpenBSD 7.9.

## Platform status

| Platform | How to run | beam.com, greeter | crypto | TLS | Port programs |
| --- | --- | --- | --- | --- | --- |
| Linux x86_64 | `sh ./beam.com` (or `./beam.com` with the APE loader in binfmt_misc) | ✅ | ✅ | ✅ | ✅ |
| Linux aarch64 | `sh ./beam.com` | ✅ | ✅ | ✅ | ✅ |
| WSL2 (Linux x86_64) | `sh ./beam.com` | ✅ | ✅ | ✅ | ✅ |
| macOS arm64 | `sh ./beam.com` | ✅ | ✅ | ✅ | ✅ |
| macOS 27 arm64 | `sh ./beam.com` (remove an older `~/.ape-1.10` and `$TMPDIR/.ape-1.10` once, C57 of [`UPSTREAM.md`](UPSTREAM.md)) | ✅ | ✅ | ✅ | ✅ |
| macOS x86_64 | `sh ./beam.com` | ✅ | ✅ | ✅ | ✅ |
| FreeBSD | `sh ./beam.com` | ✅ | ✅ | ✅ | ✅ |
| FreeBSD arm64 (Linux layer) | `sh ./beam.com`, after `kldload linux64` and `sysctl kern.elf64.fallback_brand=3` (see below) | ✅ | ✅ | not tested | ✅ |
| NetBSD | `ape-x86_64.elf ./beam.com` (its `sh` cannot read APE files) | ✅ | ✅ | ✅ | ✅ |
| OpenBSD 7.3 | `ape-x86_64.elf ./beam.com` | ✅ | ✅ | ✅ | ✅ |
| OpenBSD 7.9 | Not supported by Cosmopolitan (7.3 or earlier only) | ❌ | ❌ | ❌ | ❌ |
| Windows x86_64 | `beam.exe` (a copy with an `.exe` name) | ✅ | ✅ | ✅ | ❌ |
| Windows 11 ARM64 | `beam.exe` (native code: the file starts its aarch64 half, see below) | ✅ | ✅ | ✅ | ❌ |

`ape-x86_64.elf` is the APE loader from cosmocc (`bin/ape-x86_64.elf`).
On NetBSD and OpenBSD, also install it where Cosmopolitan's `execve()`
looks for it (`/usr/bin/ape` or `~/.ape-1.10`): BEAM.com starts its
helper programs by executing itself, and without a loader Cosmopolitan
falls back to `sh`.

Cosmopolitan has no FreeBSD on arm64. The Linux layer of FreeBSD
(`linux64`, FreeBSD 12.0 and later) runs the arm64 half of beam.com as a
program of Linux. `kern.elf64.fallback_brand=3` makes
FreeBSD run the APE loader of beam.com (`~/.ape-1.10`), an ELF file with
no brand, as a program of Linux. The job `test-freebsd-arm64` of
`build.yml` runs `tests/freebsd_linux.sh` in a VM of FreeBSD 15.1 for
aarch64: the version, an Erlang script with crypto, the timers, Elixir,
a port program, and a program of `-o`. NetBSD has the Linux layer for
aarch64 as a module (not in the GENERIC kernel), with no test in CI.
OpenBSD has no Linux layer since 6.0.

On WSL2, the binfmt_misc entry `WSLInterop` gives each file that starts
with `MZ` (an APE file too) to Windows. BEAM.com does not let the kernel
start its own APE file (see "One file, many programs" in
[`INTERNALS.md`](INTERNALS.md)), so you do not
have to disable `WSLInterop` (`echo -1 > /proc/sys/fs/binfmt_misc/WSLInterop`,
as the error message of Cosmopolitan says). Start the file with
`sh ./beam.com`: `./beam.com` also goes to Windows. CI does not run on
WSL2: the WSL check of `tests/run.sh` makes an entry such as
`WSLInterop` in a user namespace of Linux (Linux 6.7 or later), and
runs the checks there.

On Windows, `os:type()` is `{unix, windows}`. The spawn driver starts a
port program itself with `posix_spawn()`, because `erl_child_setup`
cannot work there (see C16 in [`UPSTREAM.md`](UPSTREAM.md)).
`os:find_executable/1` tries the suffixes of Windows (`.exe`, `.com`,
`.cmd`, `.bat`). A port program gets only the fds 0, 1 and 2 of the VM
and the ends of its pipes, not the sockets and the files of the VM. `open_port({spawn, Command})` and `os:cmd/1` run
`sh -c` with the `sh` in `PATH`, for example the `sh` of Git for
Windows, and give `enoent` with no `sh`.
The pipes of a port program are overlapped handles, as each pipe of
Cosmopolitan. Windows PowerShell 5.1 (`powershell.exe`) starts no read
on such an input with `[Console]::In` or `[Console]::OpenStandardInput()`.
It does the same with any parent that gives it an overlapped pipe. In
PowerShell 5.1, read the input with `$input`, or use PowerShell 7
(`pwsh`): both work.
At start, BEAM.com gives kernel an inetrc with the name servers
and the hosts file of Windows, so that kernel resolves names with Erlang's
own DNS client (`ERL_INETRC` points at it; set `ERL_INETRC` yourself to
use your own file), and it exports the trusted root certificates of
Windows to a PEM file that `public_key:cacerts_get/0` reads
(`-public_key cacerts_path File`; give that parameter yourself, or set
`SSL_CERT_FILE`, to use your own file). Both files are in the temp directory of the user and
are removed when the node stops.

## Windows on ARM64

On Windows 11 on ARM64, `beam.exe` runs as native ARM64 code, with the
aarch64 JIT. Windows starts the x86_64 half of the file under its x64
emulation. That half finds the ARM64 machine and starts the aarch64 half
of the same file with a small loader from its zip
(`bin/ape-arm64.exe`). The loader goes to the cache directory once
(`%LOCALAPPDATA%\beam.com\ape-arm64-HASH.exe`, or `BEAM_COM_CACHE`).
See "Windows on ARM64" in [`INTERNALS.md`](INTERNALS.md). In CI, the
native code was 2 to 12 times faster than the x64 emulation, and it
started 3 times faster (see "Windows on ARM64" in
[`BENCHMARKS.md`](BENCHMARKS.md)).

- A program that `beam.com INPUT -o OUTPUT` makes starts in the same
  way, also when you build it on another system.
- The task manager shows two processes for one start: the x86_64
  process waits, and the loader runs the VM.
- `BEAM_COM_NATIVE=0` keeps the x86_64 half under the emulation, as
  the versions before did. Use it to compare the two, or when the
  native half shows a fault.
- `erlang:system_info(system_architecture)` starts with `aarch64` in
  the native half and with `x86_64` under the emulation.
- The native half loads the `aarch64` file of a native NIF object, of a
  precompiled NIF library of Linux, and of an AOT file of WebAssembly
  ([`NIFS.md`](NIFS.md)).
- A Phoenix build uses the x64 programs of `tailwind` and `esbuild` for
  Windows. They run under the emulation.
- In the aarch64 code of a native NIF object, `IsWindows()` of
  `libc/dce.h` is always false with the headers of the official cosmocc
  4.0.2. An object that asks for the system must use the cosmocc of the
  build (4.0.2-patched.9 of sntran/cosmopolitan), or read `__hostos`.
- Windows 10 on ARM64 has no x64 emulation, and it runs no APE file.

## In a sandbox that terminates TLS (OpenShell)

Some sandboxes for agents, such as
[OpenShell](https://github.com/NVIDIA/OpenShell), send each connection
through a proxy. The proxy terminates TLS with its own CA, and it names
that CA only in `SSL_CERT_FILE`. BEAM.com gives that file to
`public_key`, so `public_key:cacerts_get/0` holds the CA. Req, Finch,
Mint, `httpc`, and the Hex download of `beam.com` then work with no
change.

The network rules of OpenShell name a program by the file of its
process (`/proc/PID/exe`). When `sh` starts an APE file, that file is
the APE loader in `$TMPDIR` or `$HOME`, which all APE programs share. To
give the rule the file of your app, build a native file with `--target`
(for example `--target x86_64-linux`), and name its path in the rule.

## Known limits

- The `socket` NIF has only the options and control messages whose
  names Cosmopolitan defines. On Windows, `socket:recvmsg/2` gives no
  control message, and `socket:sendmsg/2` with one fails (C79 of
  [`UPSTREAM.md`](UPSTREAM.md)). `gen_tcp` and `gen_udp` use
  `inet_drv` by default, as in plain OTP.
- Cosmopolitan makes no shared objects, so a driver of a package does not
  load. NIF libraries work in these forms ([`NIFS.md`](NIFS.md)): the
  static NIFs in `beam.com` (`crypto`, `asn1`, `wasm`, `esqlite`, and the
  Elixir packages `exqlite`, `bcrypt_elixir` and `argon2_elixir`), the
  precompiled NIF libraries of Linux and macOS of a package, native NIF
  objects, and WebAssembly files.
- WebAssembly: the interpreter, and AOT files of WAMR (no JIT), WASI
  preview 1 only, no SIMD, no threads, and no component model yet.
- Distributed Erlang is tested on Linux, macOS and the BSDs, not on
  Windows yet.
- Windows: SQLite (esqlite) takes a path with a drive (`C:\db\x.db`)
  as a relative path, because its Unix VFS runs there; give a relative
  path, or the form of Cosmopolitan (`/C/db/x.db`).
- Windows: kernel resolves names with Erlang's DNS client (IPv4 name
  servers only), not with `inet_gethost`. `os:cmd/1` needs a `sh` in
  `PATH`. While a port program does not read its input and its pipe is
  full, 1 byte waits in the pipe, and the VM checks the end of that
  write every 5 ms (C16). In a test with a full pipe, the VM used 16 to
  109 ms of CPU in 5 s (31 ms in 3 of 5 runs); the build before this
  check used 31 to 62 ms. Windows cancels a byte that waits at the exit
  of the VM. So the exit waits at most 2 s for these bytes, and a program
  that reads its input gets them. `erlang:halt/2` with `{flush, false}`
  does not wait.
- WSL2: start an APE file with `sh`. The kernel gives an APE file that
  it starts itself to Windows (`WSLInterop`): `./beam.com`, and an APE
  file that a shell starts (`os:cmd("other.com")`). BEAM.com starts its
  own helpers, and the APE files of `open_port({spawn_executable, ...})`,
  with the APE loader.
- `run_erl` does not work (there is no `mkfifo()`).
- A release that you add with `zip` brings the applications that it
  needs, when they are not in the zip of `beam.com` (pure Erlang ones
  only).
- A release must be for the same OTP as `beam.com` (29.2). BEAM.com
  writes a warning when `start_erl.data` names another ERTS version.
- `beam.com INPUT -o OUTPUT` takes only Hex packages (no git
  dependencies). For Elixir: no umbrella projects, no
  `config/runtime.exs`, no protocol consolidation. A release directory
  of `mix release` has none of these limits.
- For the limits of Cloudflare Workers, Deno Deploy and web pages, see
  [`WORKERS.md`](WORKERS.md).
