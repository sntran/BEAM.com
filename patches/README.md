# The patches of BEAM.com

BEAM.com builds other projects with these changes. Each change has an
item in [`docs/UPSTREAM.md`](../docs/UPSTREAM.md): the problem, a
reproducer when there is one, the workaround, and a possible fix
upstream. No patch has been sent upstream yet.

When you add or change a patch:

1. Add or change its item in `docs/UPSTREAM.md`.
2. Add or change its row here, with the ids of its items.
3. Keep one purpose in each patch file, and start the file with a short
   text that tells what it does (`git apply` skips that text).
4. When a new version upstream has the change, add the line
   `Until: MAJOR.MINOR` to that text: the last minor version that needs
   the patch. `patch_applies` of `scripts/steps.sh` then skips the patch
   for later versions (`sh scripts/steps.sh applies PATCH VERSION`).

## Erlang/OTP (`patches/otp/`)

`step_otp` of `scripts/steps.sh` applies them to the clone of OTP, in
order, with `git apply`.

| Patch | File | What it does | Items |
|---|---|---|---|
| `0001-cosmopolitan.patch` | `erts/emulator/Makefile.in` | One run of the recipe makes all the static NIF libraries (`make -j`). | O11 |
| | `erts/emulator/beam/erl_bits.c` | `FP16_FROM_FP64` with no compiler helper. | O1, C9 |
| | `erts/emulator/beam/erl_errno_str.c` | The errno names of a native BEAM on each host: the names that the `#if` guards left out, and the names that Cosmopolitan does not define. | C35 |
| | `erts/emulator/beam/erl_init.c` | On Windows, the exit status itself, not a wait status. | C21 |
| | `erts/emulator/beam/sys.h` | No `ERTS_LOW_WRITE` section with Cosmopolitan. | C1, O3 |
| | `erts/emulator/sys/common/erl_mmap.h` | No `MAP_FIXED` over a reservation (Windows). | C12 |
| | `erts/emulator/sys/common/erl_poll.c` | `FD_SETSIZE` when `sysconf(_SC_OPEN_MAX)` fails. | C15 |
| | `erts/emulator/sys/unix/erl_main.c`, `erl_child_setup.c` | The helper programs are linked into the file, another program of `/zip` runs from a real file (`beam_com_exec_helper()`), and an APE file starts with the APE loader. `erl_child_setup`: the `fork()` of libSystem on macOS arm64, and the loop over `/dev/fd` when `closefrom()` fails. | O9, C11, C31, C36, C37 |
| | `erts/emulator/sys/unix/sys.c` | Stop when `/dev/null` does not open. | O15 |
| | `erts/emulator/sys/unix/sys_drivers.c` | The linked helper programs; no `erl_child_setup` on Windows or when `fork()` fails; the child closes the end of the emulator; `posix_spawn()` of libSystem for `erl_child_setup` on macOS arm64. | O9, O12, O16, C16, C32 |
| | `erts/emulator/sys/unix/sys_uds.c` | The `struct cmsghdr` of BSD and XNU. | C17 |
| | `erts/emulator/zstd/zstd.mk` | No x86_64 assembly file in the aarch64 half. | O2 |
| | `lib/erl_interface/src/connect/ei_resolve.c` | The `gethostbyname_r` of Cosmopolitan. | O7 |
| `0002-jit.patch` | `erts/configure*`, `make/autoconf/otp.m4`, `erts/emulator/Makefile.in`, `asmjit`, `beam/jit/` | A fat JIT: both backends, selected at compile time for each CPU half and at run time for macOS. | O13, O14, C22 |
| `0003-wasm-nif.patch` | `erts/emulator/beam/erl_nif.c`, `erl_nif.h` | The hooks for NIF libraries in WebAssembly (an open, and a close of an entry that ERTS refuses), and `erl_nif.h` for `__wasm__` (not Emscripten). `wasm/erts/build.sh` applies it too. | O24 |
| `0004-sandbox-resolver.patch` | `lib/kernel/src/inet_config.erl` | With `BEAM_COM_DNS`, the resolver of the sandbox with a host list is the only name server (`--allow-net=HOST,...`). | O27 |
| `0005-architecture.patch` | `erts/emulator/beam/erl_bif_info.c` | `erlang:system_info(system_architecture)` gives the CPU and the system where the file runs. | O28 |
| `0006-windows-spawn.patch` | `erts/emulator/sys/unix/sys_drivers.c` | On Windows, the spawn driver starts a port program with `posix_spawn()`, with no `erl_child_setup`, and a thread gives the exit status to the forker port. The write end of a port is non-blocking (with the wraps of `c_src/cosmo/beam_com_pipe.c`). | C16 |
| | `lib/kernel/src/os.erl` | With `{unix, windows}`, `os:find_executable/1` tries the suffixes of Windows (`.exe`, `.com`, `.cmd`, `.bat`). | C16 |
| `0007-windows-wakeup.patch` | `erts/emulator/sys/common/erl_poll.c` | On Windows, the wake-up of the poll thread is a pair of loopback TCP sockets (`beam_com_wakeup_pair()` of `c_src/cosmo/beam_com_net.c`) in place of a pipe, so a change of the set of the poll thread does not wait up to 10 ms. | C59 |
| `0008-linger-close.patch` | `erts/emulator/drivers/common/inet_drv.c` | Before the close of a socket, `inet_stop_select()` turns off a linger with a time above 0, so `close()` does not wait for the peer in the poll thread or in a scheduler. A linger with the time 0 does not change. | O29 |
| `0009-windows-reuse.patch` | `erts/emulator/drivers/common/inet_drv.c` | On Windows, `reuseaddr` and `reuseport` as in Erlang/OTP for Windows: `SO_REUSEADDR` of Winsock only for both options together, and `inet:getopts/2` from that state. The field `bsd_compat` starts at 0. | C66, O30 |
| `0010-socket-nif.patch` | `erts/emulator/nifs/common/prim_socket_nif.c` | The socket NIF uses `IOV_MAX` when `sysconf(_SC_IOV_MAX)` fails. | C79 |
| | `erts/emulator/nifs/unix/unix_socket_syncio.c` | The name of the `#else` branch of `SIOCATMARK`. `recvmsg()` and `sendmsg()` give the control messages in the layout of each system. | O31, C17, C79 |

## OpenSSL (`patches/openssl/`)

`step_openssl` of `scripts/steps.sh` applies them to the clone of
OpenSSL, in order, with `git apply`. It builds the x86_64 half and the
aarch64 half each with its assembly code, and `check_openssl_asm` checks
the assembly code of both builds.

| Patch | File | What it does | Items |
|---|---|---|---|
| `0001-cpuid-setup.patch` | `crypto/x86_64cpuid.pl`, `crypto/armcap.c` | No CPU setup before `main()`: no call from the `.init` section on x86_64, and no constructor on aarch64. `OPENSSL_init_crypto()` does the setup. | C74 |
| `0002-aarch64-registers.patch` | `crypto/sm4/build.info`, `crypto/chacha/build.info`, `crypto/chacha/asm/chacha-armv8.pl` | The aarch64 build uses no assembly code that writes x18: SM4 has only `sm4-armv8.S`, not vpsm4, and ChaCha20 has no SVE code. | SSL1 |
| `0003-xnu-cpu-features.patch` | `crypto/armcap.c` | On XNU, the aarch64 half takes the features of the CPU from sysctl, as the path of `__APPLE__` does. No SIGILL probe runs on macOS. | SSL2 |

## Elixir (`patches/elixir/`)

The step `elixir` of the build applies them.

| Patch | File | What it does | Items |
|---|---|---|---|
| `0001-mix-lock-port-file.patch` | `lib/mix/lib/mix/sync/lock.ex` | The build lock of Mix does not wait for its own process. Until 1.20: Elixir 1.21 has the fix. | EX1 |
| `0002-mix-consolidate-elixir-protocols-in-otp-lib.patch` | `lib/mix/lib/mix/compilers/protocol.ex` | Mix consolidates the protocols of Elixir when Elixir is in the lib directory of OTP. | EX2 |
| `0003-mix-keep-elixir-code-paths.patch` | `lib/mix/lib/mix/tasks/compile.all.ex` | The compile keeps the code paths of the applications of Elixir, also for a project with `language: :erlang`. | EX3 |
| `0004-mix-beam-com-hook-after-compile.patch` | `lib/mix/lib/mix/tasks/compile.all.ex` | After a compile with no error, Mix calls `:beam_com_mix.compiled/0` when `beam.com` loaded it: the NIF files of `beam.com` go into the priv directories of the deps (`docs/NIFS.md`, "The NIF files of beam.com"). A usual Elixir has no such module. | - |
| `0005-mix-beam-com-hook-at-start.patch` | `lib/mix/lib/mix.ex` | After the start of Mix, Mix calls `:beam_com_mix.started/0` when `beam.com` loaded it: with no `git` program, or with `BEAM_COM_GIT=client`, the git client of `beam.com` gets the git deps of an `https` or SSH URL (`docs/ELIXIR.md`, "Phoenix in one file"). A usual Elixir has no such module. | - |
| `0006-mix-beam-com-hook-rebar-config.patch` | `lib/mix/lib/mix/tasks/deps.compile.ex` | Before the compile of a dep of rebar3, Mix calls `:beam_com_mix.rebar_config/2` when `beam.com` loaded it: the config has no plugin `pc` and no hook with make when `beam.com` has the NIF or compiles its C code (`docs/NIFS.md`, "C code of a project"). A usual Elixir has no such module. | - |
| `0007-mix-beam-com-hook-compilers.patch` | `lib/mix/lib/mix/tasks/compile.all.ex` | Before the compilers run, Mix calls `:beam_com_mix.compilers/1` when `beam.com` loaded it: a compiler that `mix.exs` itself defines and that runs make uses the tools of `beam.com` (`docs/NIFS.md`, "A Makefile"). A usual Elixir has no such module. | - |

## rustler (`patches/rustler/`)

The build of BEAM.com does not use it. It is for users who build a
rustler NIF for WebAssembly ([`docs/NIFS.md`](../docs/NIFS.md)), and for
a report to rustler.

| Patch | File | What it does | Items |
|---|---|---|---|
| `0001-wasm32-imports.patch` | `rustler/Cargo.toml`, `rustler/build.rs`, `rustler/src/sys/` | The `enif_*` functions as imports of `env` on `target_family = "wasm"`. | R1 |

## fine and lazy_html (`patches/fine/`, `patches/lazy_html/`)

`scripts/lazy_html.sh` uses them, for the NIF libraries in WebAssembly of
lazy_html (`priv/edge/nifs/`, for the edge; [`docs/NIFS.md`](../docs/NIFS.md),
"C++"). They are also for a report to fine.

| Patch | File | What it does | Items |
|---|---|---|---|
| `fine/0001-no-exceptions.patch` | `c_include/fine.hpp` | With `FINE_NO_EXCEPTIONS`, fine raises a pending error when the NIF function returns, with no C++ exception. | F1 |
| `lazy_html/VERSION/0001-no-exceptions.patch` (0.1.16, 0.1.17) | `c_src/lazy_html.cpp` | Each `throw` returns the pending error of fine. | F1 |

## TinyCC (`patches/tinycc/`)

`scripts/tcc.sh` applies them, with `patch -p1`, for the C compiler of
the C code of NIFs ([`docs/NIFS.md`](../docs/NIFS.md), "C code of a
project").

| Patch | File | What it does | Items |
|---|---|---|---|
| `0001-wchar-arm64.patch` | `include/tccdefs.h` | `wchar_t` of Linux for arm64 is an unsigned int. | T1 |
| `0002-prfm-arm64.patch` | `arm64-asm.c`, `arm64-tok.h` | The instruction `prfm` in `__asm__` is a hint and gives a `nop`. | T2 |
| `0003-sync-builtins.patch` | `include/tccdefs.h`, `include/stdatomic.h` | The functions `__sync_*` and `__atomic_*_n` of GCC, with no header. | T4 |
| `0004-thread-local.patch` | `arm64-gen.c`, `arm64-link.c`, `tccelf.c`, `x86_64-gen.c`, `x86_64-link.c` | A `__thread` variable of a shared object for arm64 is in the library, and x86_64 uses `%fs` only to read the thread pointer. | T5 |
| `0005-division-and-copies.patch` | `tccgen.c` | A division by a constant is a multiplication, and a small `memcpy()`, `memmove()` or `memset()` is loads and stores. | T6 |
| `0006-variables-in-registers.patch` | `tccgen.c`, `tccpp.c`, `tccdbg.c`, `tcc.c`, `libtcc.c`, `tcc.h`, `tcctok.h` | The parser reads each function two times, so local variables can be in registers. The code of a small function takes the place of its call, and a loop has one jump in each round. | T6 |
| `0007-x86_64-registers.patch` | `x86_64-gen.c` | The part of 0006 for x86_64: `rbx` and `r12` to `r15`. | T6 |
| `0008-arm64-registers.patch` | `arm64-gen.c` | The part of 0006 for arm64: `x19` to `x26`. | T6 |
| `0009-constant-doubles.patch` | `tccgen.c` | A constant expression of doubles has the value of the same operation at run time. | T7 |
| `0010-type-attributes.patch` | `tccgen.c`, `tcctok.h` | `mode (QI)` to `mode (DI)` in each place, and an error for an attribute that changes a type and that TinyCC does not have, such as `vector_size`, and for `__int128`. | T8 |
| `0011-unwind-table-of-cxx.patch` | `tccdbg.c`, `arm64-link.c` | The search table of the unwinder has the functions of C++ too, so an exception finds its handler. | T9 |
| `0012-objects-of-cxx.patch` | `tccelf.c`, `libtcc.c`, `tcc.h`, `elf.h` | The linker keeps one copy of an inline function (COMDAT), runs the constructors in the order of their priorities, and removes unused functions (`--gc-sections`). | T10 |
| `0013-got-addend.patch` | `x86_64-link.c` | The addend of a relocation of the GOT. | T11 |
| `0014-long-double-arguments.patch` | `x86_64-gen.c` | A `long double` argument after another one has its own value. | T12 |
| `0015-32-bit-results.patch` | `tccgen.c`, `x86_64-gen.c` | The upper half of the register of a 32-bit result is 0. | T13 |

## LLVM (`patches/llvm/`)

`scripts/cxx.sh` applies `NAME.patch` to the source NAME of LLVM, with
`patch -p1`, for the C++ compiler that `beam.com` downloads
([`docs/NIFS.md`](../docs/NIFS.md), "C++ code").

| Patch | File | What it does | Items |
|---|---|---|---|
| `compiler-rt.patch` | `lib/builtins/emutls.c` | The `thread_local` variables of a thread live until their destructors are done. | LL1 |

## xcc (`patches/xcc/`)

`scripts/xcc.sh` applies them, with `patch -p1`, for the C compiler that
makes WebAssembly for the edge ([`docs/NIFS.md`](../docs/NIFS.md), "C code
at the edge"). Each patch has the changes of one part of the compiler, and
the parts need each other. `c_src/wcc/wcc_ar.c` is a new file, and
`c_src/wcc/traverse_setjmp.c` takes the place of the one of xcc.

| Patch | File | What it does | Items |
|---|---|---|---|
| `0001-front-end.patch` | `src/cc/frontend/` | The types of the arithmetic, the values of constants, the layout of structures and bit fields as in clang, more declarations of C11 and GCC, no output of a static function that nothing uses, which code can run after a loop, a warning for a value of 64 bits in a `long`, a `long` of 64 bits, the address of a weak symbol, and `\u` in a text. | XC1, XC2, XC3, XC8, XC10, XC15, XC16, XC17 |
| `0002-preprocessor.patch` | `src/cpp/` | A space between two tokens that are one token without it, `__COUNTER__`, `push_macro`, `#warning`, the list of the files for `-MMD`, and a limit for `#include`. | XC4, XC11 |
| `0003-wasm-code.patch` | `src/wcc/` | Each `goto` and each `case` in a loop, `setjmp` in each statement, a value of a small type in its range, the builtin functions that are one instruction, the end of a function, small copies with no call, the offsets of loads and stores, and a `long` of 64 bits. | XC1, XC5, XC7, XC8, XC12, XC13, XC16 |
| `0004-linker.patch` | `src/wcc/wasm_linker.c`, `src/wcc/wasm_obj.c`, `src/util/archive.c` | The objects of LLVM, the symbols of wasi-libc, an error for a call with other types than the function has, a function that stops its caller in place of one that does not exist, no unused functions and data, and the address 0 for a weak symbol that no object defines. | XC6, XC9, XC14, XC15 |
| `0005-driver.patch` | `src/wcc/wcc.c`, `src/util/util.c` | The options of a Makefile (`-shared`, `-MMD`, `-include`), `-ar`, the root in the zip, no file in `/tmp`, `-mlong64`, and a file for the warnings that `beam.com` reads. | XC16 |

## WAMR (`patches/wamr/`)

`step_wasm` of `scripts/steps.sh` applies them to the clone of WAMR, in
order, with `git apply`.

| Patch | File | What it does | Items |
|---|---|---|---|
| `0001-cosmopolitan-aarch64-jit.patch` | `core/shared/platform/common/posix/posix_memmap.c`, `posix_thread.c` | `MAP_JIT` and the write protection of macOS on Apple silicon at run time, and the cache flush on aarch64. | W5, W6 |
| `0002-reserve-linear-memory.patch` | `core/iwasm/common/wasm_memory.c` | A linear memory of wasm32 has its maximum size in virtual memory from the start, so a growth copies nothing. On Windows and OpenBSD, its mapping has room for twice its pages, so the copies take linear time. | W10 |
| `0003-indirect-func-type.patch` | `core/iwasm/common/wasm_runtime_common.c`, `core/iwasm/include/wasm_export.h` | `wasm_runtime_get_indirect_func_type()`: the type of the function of an element of table 0, also for a table with no export, so that a caller can check it before `wasm_runtime_call_indirect()`. | W11 |

## libvips (`patches/libvips/`)

`scripts/libvips.sh` applies them, with `patch -p1`, for the NIF of vix
(`EXTRA_NIFS=vix`).

| Patch | File | What it does | Items |
|---|---|---|---|
| `glib-cosmopolitan.patch` | `glib/glib-unix.c`, `gio/gsocket.c` of glib 2.90.1 | No static assertion on `O_NONBLOCK`, `G_FILE_ERROR_NOSYS` from `g_unix_fd_query_path()`, and no source-specific multicast for IPv6, with Cosmopolitan. | C38, C39, G1 |

## Cosmopolitan

The fixes of Cosmopolitan are in the toolchain, not in this directory:
the build uses cosmocc 4.0.2-patched.9 of
[sntran/cosmopolitan](https://github.com/sntran/cosmopolitan). Its
[`PATCHES.md`](https://github.com/sntran/cosmopolitan/blob/main/PATCHES.md)
lists one commit for each fix:

| Fix | Items |
|---|---|
| The code of the x86_64 APE loader can be read. | C49 |
| The APE loader of macOS arm64 checks that the fixed addresses of the program are free. | C51, C57 |
| `pledge()` "inet" allows the buffer options of a socket. | C47 |
| `unveil()` "c" controls the removal of files. | C50 |
| `poll()` of Windows for any count of sockets, with a wait of the wall clock. | C61, C62 |
| `select()` of Windows above 128 fds, and an error in each set that asked for it. | C61, C63 |
| `close()` of Windows does not flush a written file. | C64 |
| `rmdir()` of Windows fails at once for a directory with a real entry. | C68 |
| The Windows layer of the aarch64 libc, and the loader `bin/ape-arm64.exe`. | C58 |
| A wait of macOS with a deadline that passed ends at once. | C69 |
| A semaphore wait of nsync on NetBSD waits again after EINTR. | C71 |
| `siglongjmp()` on aarch64 keeps x19 of the caller. | C72 |
| A signal handler on aarch64 gets the thread pointer when the interrupted code holds another value in x28. | C73 |

## Changes that are not patch files

Some changes are compiler flags or small edits in `scripts/steps.sh`.
Their items are in `docs/UPSTREAM.md` too:

- WAMR: the flags of `step_wasm`, and `c_src/wasm/wamr_target.h` and
  `c_src/wasm/aot_reloc.c` (W1 to W4, W7, W8), and the options of
  `wamrc` in `docs/NIFS.md` (W7, W9).
- exqlite and elixir_make: the flags and the `sed` edit of
  `build_hex_nif` (E1 to E4).
- vix and libvips: `build_vix_nif` and `beam_com_make:force_build/0`
  (E5, E6), and the test limit of `scripts/libvips.sh` (C40).
- The builder and the tools of beam.com (`src/beam_com/`): O17 to O19.
- Emscripten and the WebAssembly runtime of `--target wasm32`:
  `wasm/erts/build.sh` (the EM items).
