# NIF libraries

`beam.com` is one static file: ERTS has no `dlopen()` in it, so the
dynamic linker of the system does not load its NIF libraries. A NIF
library of Windows (`.dll`) does not load. `beam.com` loads these kinds
of NIF itself:

- A native NIF object: the `.o` files of the NIF for x86_64 and aarch64,
  from `cosmocc`. `beam.com` links the object into the running program,
  so the NIF runs at the speed of native code. See "Native NIF objects"
  below.
- A precompiled NIF library of Linux: the `.so` file that a package on
  Hex gives for musl or glibc (rustler_precompiled, elixir_make).
  `beam.com` loads it on each x86_64 system, also on macOS and Windows,
  and on Linux and Windows on aarch64. See "Precompiled NIF libraries of Linux"
  below.
- A precompiled NIF library of macOS: the Mach-O dylib that a package on
  Hex gives for `aarch64-apple-darwin` or `x86_64-apple-darwin`, with the
  name `.so`. `beam.com` loads it on macOS. On Apple silicon, dyld loads
  a dylib that needs the frameworks of macOS. See "Precompiled NIF
  libraries of macOS" below.
- The C code of a project or a package: `beam.com` compiles it, with the
  compiler in its zip. See "C code of a project" below.
- A NIF library that is compiled to WebAssembly. One `.wasm` file then
  works on all the systems and CPUs of `beam.com`.

When `erlang:load_nif(PATH, Info)` finds no static NIF for the module,
it looks for these files, in this order:

1. `PATH.x86_64.o` or `PATH.aarch64.o` (the CPU of the computer): a
   native NIF object.
2. `PATH.x86_64.so` or `PATH.aarch64.so`: the C code of a project,
   compiled by `beam.com` ("C code of a project", below).
3. `PATH.so`, when it is a shared object of Linux for the CPU (on
   aarch64: only on Linux and Windows), or, on macOS, a dylib of macOS for the CPU. A
   `PATH.so` of another kind goes to the next step.
4. `PATH.x86_64.aot` or `PATH.aarch64.aot`: an AOT file, a WebAssembly
   module compiled to machine code. It runs at almost the speed of a
   native NIF.
5. `PATH.wasm`: the WebAssembly module. The interpreter of WAMR runs it.

The C code of the NIF does not change: the same `ERL_NIF_INIT`, the
same `enif_*` functions. `beam.com INPUT -o OUTPUT` copies the files in
`priv/` into the zip of OUTPUT, as for any `priv` file, and `load_nif`
reads them from the zip: nothing goes onto the disk.

How you make a `.wasm` file is your choice: any C compiler for
`wasm32-wasip1` works. This page shows Zig and wasi-sdk. A custom build
of `beam.com` can also link the NIF as a static NIF (see "Custom builds"
in [`BUILDING.md`](BUILDING.md)).

## A Mix project with NIF packages

`beam.com DIR` runs the Mix project of `DIR`, and
`beam.com DIR -o OUTPUT` makes a program of it. Each package with a NIF
gets its NIF in one of these ways, with no custom build of `beam.com`:

- A NIF that is linked into `beam.com`: ERTS finds the static NIF.
  `beam.com --version` gives them after "Linked NIFs" (esqlite, exqlite,
  bcrypt_elixir and argon2_elixir in a release). The version of the
  package must be a version that the line gives.
- The NIF files of `beam.com`: native NIF objects of the package in the
  zip of `beam.com` (below). `beam.com --version` gives them after "NIF
  files" (none in a release).
- A precompiled NIF library of the package: `beam.com` gets the file of
  the computer, as the package gets it with the usual Mix, and loads it
  (see "Precompiled NIF libraries of Linux" and "Precompiled NIF
  libraries of macOS" below):
  - rustler_precompiled (rusty_csv, ex_pdfium): the module `Rustler` of
    `beam.com` calls `RustlerPrecompiled` again with `force_build`
    false. The URL, the version and the targets come from the metadata
    file that rustler_precompiled writes in its cache
    (`beam_com_rustler:precompiled/2`).
  - elixir_make with a precompiler (vix, with the cc_precompiler): the
    builder of a plain Mix project runs no compiler of Mix, so it calls
    the public functions of `ElixirMake.Artefact`
    (`beam_com_elixir:precompiled_nif/2`).

  Each file comes from the release of the package, with the checksum
  file of the package, and goes into the cache of that package. On
  FreeBSD, OpenBSD and NetBSD, the packages have no build for the
  system. On an Intel Mac, the builds of some packages for macOS need
  frameworks of macOS (below). On these systems, `beam.com` sets
  `TARGET_ARCH`, `TARGET_OS=linux` and `TARGET_ABI=gnu`, and the
  packages get the shared object of Linux for x86_64. A value that you
  give to one of these variables stays.
- The C code of the package, with `port_specs` in `rebar.config` (jiffy,
  b64fast) or with a `Makefile` (brotli, lz4, cmark): `beam.com` compiles
  it ("C code of a project", below).

`tests/programs/nif_deps_check` is a Mix project with eight such
packages. CI runs it on each system:

| System | Packages that work |
| --- | --- |
| Linux, x86_64 and aarch64 | all 8 |
| Windows, x86_64 and ARM64 | all 8 |
| FreeBSD, OpenBSD, NetBSD (x86_64) | all 8 |
| macOS on Apple silicon | all 8 |
| macOS on Intel | all 8, with the builds of Linux for x86_64 |

The builds of vix and ex_pdfium for macOS need frameworks of macOS
(AppKit, CoreFoundation, CoreGraphics) and `libc++`. Only dyld, the
dynamic linker of macOS, loads them. On Apple silicon, `beam.com` starts
through a native loader of macOS, so dyld is in the process ("dyld on
Apple silicon", below). On an Intel Mac, `beam.com` runs as a static
program with no dyld, and the loader of dylibs gives a dylib only
`libSystem` and `libiconv`. So on an Intel Mac, `beam.com` gets the
builds of Linux for x86_64, and loads them as on the other systems on
x86_64.

### One program for each platform

A program of `beam.com DIR -o OUTPUT` runs on each system, wherever you
make it. It has three builds of each precompiled NIF library:

| Build | Systems that load it |
| --- | --- |
| Linux, x86_64 (glibc) | Linux, Windows, the BSDs and macOS on x86_64 |
| Linux, aarch64 (glibc) | Linux and Windows on aarch64 |
| macOS, aarch64 | macOS on Apple silicon |

The builder gets the build of the computer as above. It then gets the
builds of the other two platforms from the same release, with the same
checksum file of the package and the same cache:

- rustler_precompiled: the targets of the metadata file
  (`beam_com_rustler:other_builds/3`).
- elixir_make: `ElixirMake.Artefact.available_target_urls/2`
  (`beam_com_elixir:other_builds/5`).

Each build goes into a folder `beam_com-PLATFORM` beside the NIF of the
computer (`priv/native/beam_com-aarch64-darwin/` for a crate of Rust,
`priv/beam_com-aarch64-darwin/` for vix), with the name of that NIF. The
loader of `beam.com` opens `DIR/beam_com-PLATFORM/NAME.so` before
`DIR/NAME.so` (`bcn_platform_file()` of `c_src/cosmo/beam_com_nif.c`).
`PLATFORM` is `x86_64-linux`, `aarch64-linux` or `aarch64-darwin`. When
a program copies a priv directory to the cache at its start, it copies
only the folder of its platform (`beam_com_script:platform/0`).

The Mix release of a project (with `config/runtime.exs`, or with
`--tool mix-release`) gets the builds too: a crate of
rustler_precompiled while it compiles, and a package of elixir_make
after the compile of Mix (`beam_com_mix:platform_builds/0`). The
program copies the priv directory of each such package at its start,
also with no `--extract-priv`: dyld loads only a real file. The run of
such a project (`beam.com DIR`) has only the build of the computer, and
copies the priv directory of each package with a dylib of macOS.

A package with no build for a platform gives a warning, and the program
then cannot load that NIF on that platform. The three builds make a
program larger: about 13 MB for each platform of vix, rusty_csv and
ex_pdfium together. `beam.com DIR` gets only the build of the computer.

CI makes the program of `tests/programs/nif_deps_check` one time, on
Linux for x86_64, and runs it on each system: all 8 packages work.

### Popular packages

`tests/programs/nif_top_check` is a Mix project with 17 popular Hex
packages that have a precompiled NIF library: adbc, autumn, duckdbex,
ex_keccak, ex_ratatui, ex_secp256k1, explorer, html5ever, lazy_html,
mdex, mjml, resvg, tiktoken, tokenizers, typst, vix and wasmex. Its
program calls the NIF of each one. `beam.com DIR` and the program of `-o` (about
530 MB with the builds of three platforms) both give 17 of 17 on Linux
for x86_64 and for aarch64. CI runs both on each system, and the log
gives the line of each package. The results:

- Linux on x86_64 and on aarch64: 17 of 17.
- macOS on Apple silicon, with the builds for macOS: 17 of 17. dyld
  loads the builds of Rust that need names of libSystem that the
  loader of beam.com does not have ("dyld on Apple silicon", below).
- An Intel Mac, FreeBSD, NetBSD and OpenBSD, with the builds of Linux
  for x86_64: 17 of 17.
- Windows on x64, with the builds of Linux for x86_64: 17 of 17.
- Windows on arm64, with the builds of Linux for aarch64: 17 of 17.

The program also makes an HTTPS request with the library of explorer: its
own HTTP client (Tokio and rustls) reads a file of S3, with no part of
OTP. It works on each of these systems ("The network functions", below).

The step of CI needs approximately 3 GB of free disk space. With less,
for example on a small disk of a VM, it does not run. It puts its cache
and the downloads of rustler_precompiled and elixir_make
(`XDG_CACHE_HOME`) in its folder, and removes them at the end.

The project needs three overrides of its `mix.exs`, as any Mix project
with these versions does: `fine` (adbc and lazy_html), `rustler_precompiled`
(resvg and mjml) and `rustler` (tiktoken and explorer). tiktoken needs
the package `rustler` itself. Its module `Rustler` replaces the module
of `beam.com` while it compiles, and the builder loads the module of
`beam.com` again after the compile of each package
(`beam_com_rustler:own_rustler/0`). The builder also copies the priv
directory of the source of each package before it compiles, as Mix does:
the mix task `rustler.new` of rustler reads its templates then.

Mix itself builds a project with `config/runtime.exs`, and a project of
`beam.com mix`. There, three hooks in Mix do the same work:

- After the compile of each dep, Mix loads the module `Rustler` of
  `beam.com` again (`beam_com_mix:compiled/0`, `patches/elixir/0004`).
- The package esqlite uses rebar3 with the plugin `pc`, which runs a
  compiler of C. Its NIF is linked into `beam.com`, so rebar3 gets a
  config with no `pc` (`beam_com_mix:rebar_config/2`,
  `patches/elixir/0006`).
- A package such as siphash has its own compiler in `mix.exs`, which runs
  make. The make and the C compiler of `beam.com` do its work ("A
  Makefile", below; `beam_com_mix:compilers/1`, `patches/elixir/0007`).

`tests/programs/nif_release_check` is such a project, with tiktoken,
rustler, ex_ratatui and esqlite.

The linked NIF of esqlite is of the version 0.10.1, and a project can
have esqlite 0.8.8 to 0.10.1. The NIF of 0.10 has two functions that the
older versions do not have (`finalize_query_statement/1` and
`load_extension/2`), and the other 28 functions are the same.
`load_nif/2` of OTP refuses a library with a function that the module does
not have. In `beam.com`, it leaves these two functions out for an older
module (`patches/otp/0011-nif-older-module.patch`). `load_extension/2`
gives an error: `beam.com` loads no extension of SQLite.

Three packages need more than the functions of a C library:

- wasmex starts a runtime of Tokio, whose I/O driver needs `epoll` and
  `eventfd`. wasmtime also makes the system calls of Linux itself, with
  the `syscall` instruction (the backend `linux_raw` of rustix): the
  build for x86_64 has 365 of them. It writes machine code, and runs it
  on stacks of its own. Off Linux, the loader does all of this ("Raw
  system calls of Linux" and the sections after it, below).
- explorer uses the initial exec model of thread-local data, which needs
  the register `%fs` of Linux. On Windows on x64 and on an Intel Mac, a
  program cannot set `%fs`, and the loader changes the code of the
  library ("Thread-local data on Windows and macOS", below).
- ex_ratatui draws a text interface. crossterm sets the terminal to its
  raw mode and waits for keys with epoll ("The terminal", below). It
  draws and reads keys in a terminal of Linux, an Intel Mac, OpenBSD and
  Windows (x64 and arm64). CI has no terminal and draws in memory.
  ex_ratatui also calls `Rustler.Compiler.compile_crate/3` itself, and not
  through `use Rustler`. `beam.com` has this function, and it gives the
  precompiled library (`beam_com_rustler:compile_crate/3`).

The limits:

- A package of Rustler with no rustler_precompiled needs a compiler of the
  system. `beam.com` compiles C and C++ code, also with a `Makefile`, and
  not a crate of Rust ("C code of a project", below): the compilation of a crate of Rustler stops with
  an error (`BEAM_COM_UNLINKED_NIFS=stub` compiles the module with no
  NIF).

## C code of a project

A project with C code needs no compiler on the computer. `beam.com` has
one in its zip, TinyCC, with the headers of C and `erl_nif.h`, and it has
GNU Make. There is no command for them: `beam.com DIR`,
`beam.com DIR -o OUTPUT` and `beam.com mix compile` compile the C code of
the project and of its deps (`src/beam_com/beam_com_cc.erl`).

The C code is one of these:

1. `port_specs` of `rebar.config`, the option of the plugin `pc` of
   rebar3. It names the files of each library, and `port_env` gives the
   flags. `beam.com` uses the entries for Linux, and it runs
   `rebar.config.script` as rebar3 does.
2. A `Makefile` ("A Makefile", below): the compiler `elixir_make` of
   `mix.exs`, a compiler that `mix.exs` itself defines and that runs
   make, or a hook of `rebar.config` that only runs make, such as
   `{pre_hooks, [{"linux", compile, "make -C c_src"}]}`.
3. The folder `c_src/`, when the project has none of these and no build
   file (`Makefile`, `CMakeLists.txt`, `configure` and others). Each file
   `c_src/NAME.c` with `ERL_NIF_INIT` makes the library `priv/NAME`. Each
   other `.c` file of the folder is a part of each library. Files of C++
   (`.cc`, `.cpp`, `.cxx`) are the same, with C++20.

For example, this project of the third form needs nothing else:

```
mix.exs               or rebar.config
lib/point.ex          :erlang.load_nif(:filename.join(:code.priv_dir(:app), ~c"point"), 0)
c_src/point.c         ERL_NIF_INIT(Elixir.Point, funcs, NULL, NULL, NULL, NULL)
c_src/helper.c
```

The compiler makes shared objects of Linux: `priv/NAME.x86_64.so` and
`priv/NAME.aarch64.so`. The loader of `beam.com` runs them on each
system, as it runs the precompiled NIF libraries of Linux (below). A
program of `-o` has the files of both CPUs, so it runs on all the systems
of `beam.com`, wherever you make it. `beam.com DIR` and `beam.com mix`
compile only for the CPU of the computer. On Apple silicon, the aarch64
file of this compiler also loads: its code does not use `x18`, and the
library says so with the symbol `beam_com_no_x18`.

`beam.com mix` puts the files into the priv directory of the build path,
and compiles a library again when one of its files is newer. When the
project has a `priv/` directory, Mix makes a link to it in the build
path, so the files are in the `priv/` of the project, as with
`elixir_make`. Put `/priv/*.so` in `.gitignore`. The same is true for a
dep with a `priv/` directory: the files are in `deps/APP/priv`, where
the plugin `pc` puts them too.

The limits:

- C++ code needs one download ("C++ code", below). The compiler of C knows
  C11 and most extensions of GCC. It does not have `__int128`, complex
  numbers (`complex.h`) and the vector types of SSE, AVX and NEON
  (`vector_size`, `immintrin.h`). C code that needs them gets the compiler
  of C++ too, with the same download.
- The C library, `libm` and the `enif_*` functions, and no other library:
  a flag `-lNAME` of `port_env` for another library gives an error, as
  does `ei.h`. The C library has the functions of ISO C and the common ones
  of POSIX. It does not have `threads.h`, `quick_exit()`, `wprintf()` and
  `wscanf()`, and the error of `load_nif/2` names a function that is
  missing. `mkfifo()` always gives an error. `system()` runs its command and
  returns -1, because ERTS ignores `SIGCHLD`, as on each Erlang.
- The code is slower than the code of `gcc -O2`. In most of the programs
  below, it is faster than the code of `gcc -O0`. TinyCC is made to
  compile fast: it reads the source one time and writes the code at once.
  `patches/tinycc` adds a second time for each function, so that its local
  variables are in registers, and a few more improvements. The time of a
  program, with `gcc -O2` as 1, measured on x86_64:

  | Program | `gcc -O0` | TinyCC | TinyCC in `beam.com` |
  | --- | --- | --- | --- |
  | bcrypt | 1.8 | 1.6 | 1.5 |
  | SQLite: insert, query | 1.9, 1.7 | 2.2, 1.8 | 1.7, 1.4 |
  | the SAT solver of picosat_elixir | 1.5 to 2.5 | 1.7 to 2.6 | 1.3 to 1.7 |
  | Argon2 | 4.9 | 6.1 | 2.5 |
  | LZ4: compress, decompress | 7.6, 2.7 | 15, 3.7 | 3.9, 1.3 |
  | SHA-3 (the reference code) | 5.5 | 11 | 5.8 |

  The option `-O0` in the flags of a project turns the second time off.
  `beam.com` ignores `-g`. `BEAM_COM_CC=clang` gives the C code to clang
  ("C++ code", below). For the programs of the table, its code takes 0.4
  to 1.1 times the time of the code of `gcc -O2`.

An error in the C code of the project stops the build. For a dep, or when
`priv/` has the library of another build, it is a warning that names the
package, the CPU and the first error, and the NIF then does not load.
`BEAM_COM_CC=0` turns the compiler off, for example when you compile the
C code yourself.

`tests/programs/c_src_check` is a project with C code, jiffy and b64fast,
and `tests/programs/c_make_check` is one with Makefiles: its own, and the
ones of brotli, lz4, cmark, sha3, picosat_elixir and siphash. For the
edge, it also has the C code of esqlite. CI runs them on each system. CI also
makes the programs of `-o` one time, on Linux for x86_64 with no compiler
and no make in `PATH`, and runs them on each system, and at the edge in
Node.js.

The compiler is the commit of `scripts/tcc_pins.sh` with the patches of
`patches/tinycc`, built by `scripts/tcc.sh` with `cosmocc`. The make is
the one of `cosmocc`. They add about 2.4 MB to `beam.com`. A program of
`-o` does not have them. A build of `beam.com` with `TINYCC=0` leaves
them out.

### C++ code

C++ code needs a larger compiler. `beam.com` does not have it, because most
projects do not need it. The first C++ code of a project or a package gets
it, and C code with `__int128`, complex numbers or vector types:
`beam.com` downloads one file of about 20 MB, and tells it. The file stays
in the cache (about 80 MB there), so the next build needs no network. You
do not have to change the project: `port_specs`, a `Makefile` with `c++`, `g++` or
`clang++`, and the files of `c_src/` work as for C.

When the download fails, C++ code of the project stops the build, and a dep
gets a warning. `beam.com DIR` then runs the program one time with no NIF of
the dep, and the next run tries again. `beam.com mix compile` tries again
at its next call.

The download is clang 19 with libc++ and the headers, made by
`scripts/cxx.sh`. It runs on each system of `beam.com`, and it compiles for
both CPUs. Thus a program of `-o` has the C++ code of both CPUs, as for C.
`beam.com` knows the SHA-256 of the file, and takes no other file. TinyCC
links the objects of clang.

A NIF has its own copy of the parts of libc++ that it uses, for example 215
KB for snappyer. So it needs no `libstdc++` of the computer, and the code of
aarch64 does not use `x18`, so it also runs on Apple silicon.

| Variable | What it does |
| --- | --- |
| `BEAM_COM_CXX=FILE` | takes the file of the disk, not a download. For a computer with no network: the error of `beam.com` gives the URL. |
| `BEAM_COM_CXX=0` | no download: C++ code is an error, or a warning for a dep |
| `BEAM_COM_CC=clang` | clang compiles all the C code. Its code is faster. Delete `_build` after a change of this variable. |

The limits:

- C++ code has no build for the edge: a warning tells it.
- The library is libc++, as on macOS, and not libstdc++. Code that needs
  the names of libstdc++ (`__gnu_cxx`, `bits/stdc++.h`) does not compile.
- `beam.com` ignores `-Werror`, `-march=native`, `-flto` and `-fsanitize`: the
  library can run on another computer, and the download has no library for
  the sanitizers.
- `cmake` and `ninja` are not there.

`tests/programs/cxx_src_check` is a project with C++20 code, snappyer,
stringprep and simdjsone. CI runs it on each system.

### A Makefile

The Makefile of a package does not change. `beam.com` runs it with the
make in its zip, and with a folder at the start of `PATH` that has these
tools (`c_src/cosmo/beam_com_cc.c`):

| Name | What it does |
| --- | --- |
| `make`, `gmake` | GNU Make 4.4.1 |
| `cc`, `gcc`, `clang`, `c99` | the compiler in `beam.com`, with no options for a linker |
| `c++`, `g++`, `clang++` | clang, which `beam.com` downloads one time ("C++ code", above) |
| `ar`, `ranlib`, `strip` | the archives of the compiler |
| `uname` | `Linux` and the CPU of the code, so a Makefile takes its flags for Linux on each system |
| `erl` | the emulator of `beam.com` |
| `cargo`, `cmake` | an error: `beam.com` does not have them |

`CC`, `AR` and the other variables of make have these names, and the
variables of `elixir_make` (`MIX_APP_PATH`, `ERTS_INCLUDE_DIR` and
others) and `make_env` have their usual values. `sh`, `mkdir`, `cp` and
the other programs of the recipes are the ones of the system.

Windows has no such programs. There, `beam.com` also has a small shell
and small tools (`c_src/cosmo/beam_com_sh.c`): `cat`, `cp`, `mv`, `ln` (a
copy), `rm`, `rmdir`, `mkdir`, `touch`, `find`, `ls`, `echo`, `test`,
`basename`, `dirname` and `pwd`, with the options that Makefiles use. The
shell has words, quotes, variables, `$(...)`, pipes, redirections, `&&`,
`||`, `if`, `for`, `while` and `( )`. It has no `case`, no functions and
no arithmetic: it stops with an error that names the text. It does not
need Git for Windows, and it does not use its programs. A `Makefile.win`
for `nmake` does not count: `beam.com` uses the `Makefile`.

make runs in a copy of the package, one for each CPU
(`src/beam_com/beam_com_cc_make.erl`), so the source does not change. With
`beam.com mix`, the copies stay in `_build/ENV/beam_com_cc/`. make runs
again only after a change of a file, and then in a new copy, so no object
of an earlier build stays. make splits a path at a space, and most
Makefiles then fail. So the copy of a project in a folder such as `My
Projects` is in the folder for temporary files. Each shared object that the Makefile writes
into `priv/` or into `$(MIX_APP_PATH)/priv` becomes `priv/NAME.ARCH.so`.

A `mix.exs` can define a compiler of its own, a task of Mix that runs make
(siphash). `beam.com` runs the task in such a copy when `mix.exs` has the
name in `:compilers` and the package has a `Makefile` and C files in
`c_src/`, `src/` or `native/`. With `beam.com mix`, Mix runs the task as
usual when it makes no library, or when it does not work with the tools of
`beam.com` (a warning).

The limits:

- The compiler makes libraries, not programs. A package that also makes a
  program for a port gets its NIF, with a warning.
- In a dep, `beam.com DIR` does not run the aliases of `mix.exs`. A
  project with `elixir_make` in its own `mix.exs`, and each project of
  `beam.com mix`, uses Mix itself.
- For a package of `elixir_make` with a precompiled library, that library
  comes first.

When the Makefile does not work with these tools, `beam.com mix` runs the
`make` of the system, as Mix does. Its library is for this computer only.

### C code at the edge

The edge part of a program of `-o`, and `--target wasm32`, get the same C
code in WebAssembly. `beam.com` has a second compiler for it, `wcc`, and
gives it the same sources, flags and Makefiles. The library is
`priv/NAME.wasm`, beside `priv/NAME.x86_64.so` and `priv/NAME.aarch64.so`.
You do not have to change the project, and the computer needs no compiler.
"At the edge" below tells how each host gets the library: for
Cloudflare Workers, `beam.com --nif-modules` puts it into the Worker.

In a Makefile, `cc` and `ar` are then the ones of `wcc`, and `uname -m`
gives `wasm32`. The macro `__wasm32__` tells the code which CPU it has:
`long`, `size_t` and a pointer have 32 bits, as in each compiler for
WebAssembly on the edge.

Some C code works only when a `long` has 64 bits, as on Linux and macOS.
siphash 3.2.0 is such a package: it puts a value of 64 bits into a `long`.
`beam.com` finds such code, and compiles it again with a `long` of 64
bits (`wcc -mlong64`), so its results are the ones of a computer. `size_t`
and a pointer keep 32 bits, and also the `long` in the headers of the C
library and of Erlang. For `enif_get_long()`, `enif_make_ulong()`,
`strtoul()` and `labs()`, for example, the compiler takes the function for
64 bits.

Caution: a `long` that goes to `printf()`, or to another function of the C
library with a `long`, has 32 bits there. When the code does not compile
with a `long` of 64 bits, for example because it uses a `size_t *` as an
`unsigned long *`, it gets 32 bits. In both cases, a warning names the
package and the line. In your own code, use `uint64_t` and
`enif_make_uint64()`.

Erlang processes, `gen_tcp` and `ssl` work at the edge, because the
runtime of `beam.com` makes them with the functions of the host
([`WORKERS.md`](WORKERS.md)). C code does not get these functions. It asks
an operating system, and at the edge it has only WASI, which cannot start
a thread or a program and cannot open a connection:

- `fork()`, `socket()` and `connect()` do not exist, so such code does not
  compile. Then the program of `-o` has no library for the edge, with a
  warning that names the first error, and the native part stays as it is.
  For `--target wasm32`, an error in the C code of the project stops the
  build, and for a dep it is a warning.
- `pthread_create()` compiles and gives the error `ENOTSUP` when the code
  calls it. `enif_thread_create()` also fails.
- `signal()` compiles, and no signal comes from outside the library.
- A function that the code declares and that no library has at the edge
  (`sqlite3_load_extension()` in esqlite) does not stop the build. A
  warning names it, and a call of it stops with `error:{wasm_trap,
  Message}`. The other functions of the NIF work.

`beam.com` does not compile the C code for the edge when:

- `priv/` of the project has its own `NAME.wasm`.
- The runtime has the NIF: `bcrypt_elixir`, `argon2_elixir` and
  `exqlite`.
- The build has no edge part (`--no-edge`), or `beam.com` runs the project.
- A package of `elixir_make` has a precompiled library: its Makefile does
  not run. With `ELIXIR_MAKE_FORCE_BUILD=1`, it runs.

`beam.com` has a native NIF of esqlite and none for the edge. So the edge
gets the C code of the package, with the SQLite of the package: 3.50.4 in
esqlite 0.10.1, and not the version of `beam.com --version`.

The compiler knows C11 and most extensions of GCC. It has no `asm`, no
vector types, no `__int128`, no computed `goto`, and `long double` is a
`double`. The C library is wasi-libc. `setjmp()` uses the exceptions of
WebAssembly, and it does not work in the condition of a loop. A call with
other argument types than the function has is an error at the link, because
the engine would refuse the library.

The compiler does not optimize much, but the engine does. Measured in
Node.js against `clang -O2`: the same time for jiffy, b64fast and the SAT
solver of picosat_elixir, 1.4 times for brotli, 1.6 times for lz4 and 5
times for sha3, whose loops clang unrolls.

The library has only the functions and the data that `ERL_NIF_INIT` and
the constructors reach: 26 KB for cache_tab, 174 KB for jiffy and 1.2 MB
for esqlite with SQLite.

The compiler is xcc, the commit of `scripts/xcc_pins.sh` with the patches
of `patches/xcc`, built by `scripts/xcc.sh` with `cosmocc`. It adds about
1.1 MB to `beam.com`, and a program of `-o` does not have it. A build of
`beam.com` with `XCC=0` leaves it out.

## Native NIF objects

A native NIF object is the NIF as `cosmocc` compiles it, with no link:
`cosmocc -c` gives one object for x86_64 and one for aarch64
(`.aarch64/`). For a NIF with more than one file, `ld -r` joins the
objects of each CPU into one object:

```sh
include=$(beam.com --nif-include)
cosmocc -O2 -I"$include" -c c_src/my_nif.c -o my_nif.o
cosmocc -O2 -I"$include" -c c_src/util.c -o util.o
x86_64-linux-cosmo-ld -r -o priv/my_nif.x86_64.o my_nif.o util.o
aarch64-linux-cosmo-ld -r -o priv/my_nif.aarch64.o .aarch64/my_nif.o .aarch64/util.o
```

Then `erlang:load_nif("priv/my_nif", 0)` loads `priv/my_nif.x86_64.o` or
`priv/my_nif.aarch64.o`. The same object works on each system of
`beam.com` with that CPU: Linux, macOS, Windows, and the BSDs.

A NIF in C++ links the members of `libcxx.a` (libc++) that it needs into
its object, and keeps one global name. The program gives the object
libc++abi: the exceptions, `__gxx_personality_v0`, the type info, and
`operator new`. So the process has one exception runtime:

```sh
cosmoc++ -O2 -I"$include" -c c_src/my_nif.cpp -o my_nif.o
lib=$(dirname "$(command -v cosmocc)")/..
x86_64-linux-cosmo-ld -r -o nif.o my_nif.o "$lib/x86_64-linux-cosmo/lib/libcxx.a"
x86_64-linux-cosmo-objcopy --keep-global-symbol=nif_init nif.o priv/my_nif.x86_64.o
aarch64-linux-cosmo-ld -r -o nif64.o .aarch64/my_nif.o "$lib/aarch64-linux-cosmo/lib/libcxx.a"
aarch64-linux-cosmo-objcopy --keep-global-symbol=nif_init nif64.o priv/my_nif.aarch64.o
```

The loader removes the sections that no live section names, as
`ld --gc-sections` does. The roots are the sections of the global
symbols, the constructors, and the sections with C names. So a function
that the NIF never reaches can name a symbol that the program does not
have, as in a static link. With one global name (`objcopy
--keep-global-symbol`), the loader keeps only the code that the NIF
uses: the object of `ex_pdfium` (PDFium, 38 MB, 72,789 sections) takes
9.6 MB of memory. A live section of size 0 also gets an address: Rust
puts each static of size 0 (such as `log::logger::NOP`) in its own empty
section, and the code takes its address.

- The entry of the object is `LIB_nif_init`, with `LIB` the name of the
  file (`-DSTATIC_ERLANG_NIF_LIBNAME=LIB`), else `nif_init`, as for a
  dynamic library. Else it is the one global function `NAME_nif_init`
  of the object: Rustler loads `priv/native/libCRATE`, and the object of
  the store has `CRATE_nif_init`.
- The object can call each `enif_*` function, and the functions of the
  libc in
  [`c_src/cosmo/beam_com_nif_libc.h`](../c_src/cosmo/beam_com_nif_libc.h):
  the strings, the memory, `stdio`, the math functions, the threads, the
  time, the files, and `__hostos` (the system tests of Cosmopolitan, such
  as `IsWindows()`). A symbol that is not there stops the load, and the
  error of `load_nif/2` names it.
- An object needs cosmocc 5.1.0 or later. cosmocc 4 makes other code for
  thread-local data, and it reads `EINVAL`, `O_CREAT`, and `SIGTERM` from
  variables of the program. These names are constants now, so the program
  does not have them. The error of `load_nif/2` names the first one, or
  says that the thread-local data is for Cosmopolitan 4. Compile such an
  object again. Its source does not change.
- The constructors of the object run at the load. A second `load_nif/2`
  of the same file (an upgrade of the module) gives the same copy of the
  object, as `dlopen()` does: its static data stays. The program keeps
  the object until it stops.
- Thread-local data works: `_Thread_local` of C, and the TLS of Rust
  (`thread_local!`, and the threads of rayon). The program has one
  static TLS area of 64 KiB for all the objects, and each thread has its
  own copy. A thread that started before the load gets the initial values
  too. The initial values that are not zero go into the template of the
  thread data of the program: a system that refuses this change (OpenBSD
  can make the program immutable) refuses such an object.
- On aarch64, the code of Rust reads the thread pointer from
  `tpidr_el0`, and Cosmopolitan keeps it in `x28`. The loader changes
  each `mrs xN, tpidr_el0` of an object to `mov xN, x28`, as cosmocc
  does in the code of the program. On XNU, `tpidr_el0` is not `x28`.
- C++ works: static constructors, exceptions (also across the frames of
  the object), `dynamic_cast`, function-local statics, and `thread_local`
  objects with destructors.
- The module goes near the program: the code of `cosmocc` reads the
  data of the program (`__hostos`, `SOL_SOCKET`) with PC-relative
  instructions. On x86_64 that is below 2 GB. On aarch64 it is within
  the smallest range of these instructions, above the program or below
  it: 4 GB for ADRP, and 2 GB for a 32-bit offset in the data
  (`PREL32`).
- An aarch64 object with no PC-relative reference to the program goes
  where the system has free memory, also far from the program. For such
  an object, compile the C files with `-mcmodel=large`: the code then
  reads each address of the program from the object. Each call of the
  program goes through a stub of the loader. Use this when no memory
  near the program is free.
- On macOS 27 on arm64, `mmap()` takes no hint below `0x7000000000`,
  and `MAP_JIT` memory cannot go near the program. The loader then checks
  the range with `mach_vm_region_recurse()` and maps it with
  `MAP_FIXED`. The code of the module is plain memory, and `mprotect()`
  makes it executable (C57 of `docs/UPSTREAM.md`).
- When no memory near the program is free, the error of `load_nif/2`
  names the symbol of the program that keeps the object near: `no free
  memory near the program for N bytes (a PC-relative relocation of
  EINVAL needs it)`.

`BEAM_COM_NIF_DEBUG=1` writes `nif_native: FILE` for each object that
loads. `BEAM_COM_NIF_NATIVE=0` turns the loader off.

### The NIFs of the store

The store of parts (docs/BUILDING.md) has the NIF of each package of
`EXTRA_NIFS` as the static build links it: `LIB.a` and `.aarch64/LIB.a`,
with the function `LIB_nif_init` and the libraries that it needs.
`scripts/nif_object.sh` makes the native NIF objects of such a part:

```sh
sh scripts/nif_object.sh build/cosmocc vix DIR nifs/vix-0.44.0
sh scripts/nif_object.sh build/cosmocc rustycsv DIR nifs/rusty_csv-0.5.0 native/librustycsv
```

The first command writes `vix.x86_64.o` and `vix.aarch64.o`, the second
`native/librustycsv.x86_64.o` and `.aarch64.o`: the paths where the
packages load them. `ld -r -u LIB_nif_init` takes the members of the
archive that the NIF needs, and the members of `libcxx.a` that they
need. The object keeps one global name, `LIB_nif_init`.
`scripts/steps.sh nif_recipes` gives the version, the library and the
path of each package of `EXTRA_NIFS`.

| NIF | Object (x86_64) | Memory | Load |
|---|---|---|---|
| `vix` 0.42.0 (libvips 8.18, glib, AVIF, GIF, ICC, SVG) | 31 MB | 17.8 MB | 300 ms |
| `ex_pdfium` 0.6.0 (PDFium) | 26 MB | 9.6 MB | 140 ms |
| `rusty_csv` 0.4.6 | 1.8 MB | | 15 ms |

The libc of `beam_com_nif_libc.h` has each name that these objects
need: for glib, also the sockets, `posix_spawn`, `iconv` and the
resolver. These names add about 0.5 MB to `beam.com`.
`tests/cosmo/nif_needs.c` (`nif_needs.com OBJECT...`) loads each object
of its CPU with this table and with no constructors. It writes each
name that the object needs and that the table does not have, all in one
run. CI runs it on the objects of the store before a program loads
them.

A header of the libc can put a different function in place of the one
that the code calls. Example: with cosmocc 5.1.0, `fcntl(fd, F_GETFD)`
calls `__fcntl_getfd()`. `tests/cosmo/nif_names.c` uses such macros, and
`steps.sh test` checks with `nif_needs.com` that the table has the names.

### The NIF files of beam.com

The directory `lib/beam_com/priv/nifs/APP-VSN` of the zip of `beam.com`
holds files of the priv directory of the package `APP` of version
`VSN`: a NIF library in WebAssembly, or native NIF objects.
For example, `nifs/vix-0.44.0/vix.x86_64.o` and
`nifs/rusty_csv-0.5.0/native/librustycsv.x86_64.o`. A release of
`beam.com` has none: a custom build and a program assembled from parts
have them (below). `beam.com --version` names these packages ("NIF
files"). The list comes from the directory, so a `beam.com` with more
files in its zip needs no other build:

- `beam.com DIR -o OUT` (a Mix project) writes the files of each
  package into its priv directory before its code compiles (vix loads
  its NIF then), and puts them into OUT.
- A Mix project that Mix builds (a release of Mix, for example with git
  deps or `assets.deploy`): after `mix compile`, the builder writes the
  files of each dep of the source of a directory (see below) into
  `_build/ENV/lib/APP/priv`. Thus `assets.deploy` can use the NIF, and
  the release has it. This is also for a package that compiles no NIF,
  such as tailwind.com, whose module loads `priv/native/libtailwind_nif`
  of its application. A file with the same bytes stays. For a dep of
  another source or version, the builder writes no file, and one line
  names the two.
- Mix itself, with `beam.com mix` (`compile`, `test`, `run`, `release`,
  `phx.server`): after each compile of the project with no error, Mix
  writes the same files, with the same rule, into
  `_build/ENV/lib/APP/priv` (`patches/elixir/0004`). Thus dev, the tests,
  CI and `mix release` load the NIF of the `beam.com` that runs Mix, with
  no task of the project. A line names a dep only when a file is new or
  changed. `BEAM_COM_NIF_FILES=0` stops it.
  - The files go into the build path only: `mix.exs`, `mix.lock` and
    `deps/` do not change. `mix clean` removes them.
  - Caution: no write goes through a symbolic link. In dev and test, Mix
    makes the priv directory of a dep that has one a link to
    `deps/APP/priv`, and a write there changes the source of the dep.
    Such a dep gets no files, and one line tells why. tailwind.com has
    no priv directory in its source, so it gets a real directory.
  - The usual Mix and Elixir keep working on the same project:
    `erlang:load_nif/2` of the usual OTP looks for `.so` or `.dll`, not
    for the `.o` objects of beam.com, so tailwind.com runs its program.

A directory `APP-VSN` is for the Hex package `APP` of version `VSN`,
unless it has a file `SOURCE`. Its one line names the package of the
files, because two packages can have the same application and version
(the Hex package `tailwind` and tailwind.com):

| `SOURCE` | The files are for |
|---|---|
| no file, or `hex` | the Hex package `APP` of hex.pm, of the version `VSN` |
| `hex PACKAGE` | the Hex package `PACKAGE` (the option `hex:` of the dep), of the version `VSN` |
| `git URL` | the git dep of `URL`, of the version `VSN` |
| `git URL commit=SHA tag=TAG` | the git dep of `URL` at a commit that starts with `SHA` (7 to 40 hexadecimal digits), or with `tag: TAG` in `mix.exs`. `VSN` is only a name: the version is not checked |

The URL compares with no `/` or `.git` at the end, and with the scheme
and the host in lower case: `github: "sntran/tailwind.com"` in
`mix.exs` is `https://github.com/sntran/tailwind.com.git`. With
`commit=` and `tag=`, one of them must match. A directory with a commit
or a tag comes before one without. A line `#` is a comment. A file of
another form matches no dep. `SOURCE` does not go into the priv
directory. The hooks of `make` and Rustler and the builder of a plain
Mix project use only the directories of a Hex package of the name of
the directory. `beam.com --version` gives a source that is not `hex`
after the name. For example, the objects of a commit of tailwind.com:

```sh
printf 'git https://github.com/sntran/tailwind.com commit=c0be553\n' > SOURCE
beam.com scripts/assemble.erl -- beam.com beam-tailwind.com \
  lib/beam_com/priv/nifs/tailwind-c0be553/SOURCE=SOURCE \
  lib/beam_com/priv/nifs/tailwind-c0be553/native/libtailwind_nif.x86_64.o=libtailwind_nif.x86_64.o \
  lib/beam_com/priv/nifs/tailwind-c0be553/native/libtailwind_nif.aarch64.o=libtailwind_nif.aarch64.o
```

A custom build with `nifs+=tailwind` ([`BUILDING.md`](BUILDING.md),
`FILE_NIFS`) does this with the objects of a release of tailwind.com.
`scripts/file_nifs.sh` has the tag, the commit and the SHA-256 of each
object, and writes `SOURCE` with `commit=` and `tag=`. Thus the dep
`{:tailwind, github: "sntran/tailwind.com", tag: "v0.7.0"}` gets the
NIF, and the version of Tailwind CSS (4.x) stays a choice of the
project (`config :tailwind, version:`). The Hex package `tailwind` gets
no file, and it uses its own program, as before.

- `beam.com mix compile`: `make` of `elixir_make` (vix) copies them into
  `MIX_APP_PATH/priv`, and the module `Rustler` of `beam.com` (rusty_csv,
  ex_pdfium) copies them into the priv directory of the package and
  loads `code:priv_dir(APP)/native/libCRATE`. For `make`, a file with
  the same bytes stays.
  - Caution: `make` and `Rustler` write no file through a symbolic link
    in the build path. A package whose priv directory is a link to
    `deps/APP/priv` gets an error, and no file changes. The Hex packages
    vix, lazy_html, rusty_csv and ex_pdfium have no priv directory in
    their source, so Mix makes a real directory for them.

The version of the package must be a version of its directory. A
linked NIF of the same package wins: ERTS finds a static NIF first.

The NIF of vix 0.44.0 frees the object of each resource in two threads
of its own (`c_src/cleanup.c` of vix), and needs no Erlang process for
it. vix 0.42.0 sent each object to the process
`Elixir.Vix.Nif.Janitor`, as `Vix.Nif` starts it.

### Leave BEAM.com

A project that uses the NIF files of `beam.com` stays a usual Mix
project. `beam.com` does not change `mix.exs`, `mix.lock` or `deps/`. It
writes the NIF files into the build path only. To build the project with
the usual Elixir and OTP:

1. Remove the build path that `beam.com` made: `rm -rf _build`. To keep
   the other deps, rebuild each package with NIF files only, for example
   `mix deps.compile vix --force`.
2. Compile the project with the usual Mix: `mix deps.get`, then
   `mix compile`.

Do step 1 first. The build path holds the `.o` objects of `beam.com`,
and `erlang:load_nif/2` of the usual OTP loads only a `.so` or a `.dll`.
Mix can see a dep as compiled, for example with the same version of
Elixir. Then the module of the NIF fails at its load (`Vix.Nif`). A CI
job or a `mix release` that starts with no build path needs no step.

With no `beam.com`, each package gets its NIF as in any project:

- vix: `elixir_make` gets the precompiled NIF of the release of the
  package for the system, with its checksum, and libvips. `beam.com`
  adds a package with NIF files to the env `force_build` of
  `elixir_make` only in its own VM.
- rusty_csv and ex_pdfium: `rustler_precompiled` gets the precompiled
  NIF, or Rustler compiles the crate with `cargo`.
- A package with a NIF that is linked into `beam.com` (exqlite,
  bcrypt_elixir, argon2_elixir): the package gets its precompiled NIF,
  or compiles its C code with `make` and the C compiler of the system.
- tailwind.com: its module finds no NIF, and it runs the program of
  Tailwind CSS.

### A program assembled from parts

A program with native NIF objects needs no compiler and no link: it is
a program and new files in its zip. `scripts/assemble.erl` makes such a
program as a server can stream it:

```sh
beam.com scripts/assemble.erl -- BASE OUT lib/APP-VSN/priv/LIB.x86_64.o=FILE ...
beam.com scripts/assemble.erl -- BASE OUT lib/APP-VSN/priv/=DIR ...
```

A spec `PREFIX/=DIR` adds each regular file of DIR, with the path
`PREFIX/PATH`, in the sequence of the names.

The license texts of a part (`licenses-pdfium` of ex_pdfium) go into
`licenses/NAME` of OUT, as in the static build, and each program that
OUT builds keeps them. With `beam.com` as BASE and the objects of the store as NIF files of
`beam.com`, OUT is a `beam.com` that builds a project with vix,
rusty_csv or ex_pdfium from hex.pm, with no static NIF of them:

```sh
beam.com scripts/assemble.erl -- beam.com beam-vix.com \
  lib/beam_com/priv/nifs/vix-0.44.0/vix.x86_64.o=nifs/vix-0.44.0/vix.x86_64.o \
  lib/beam_com/priv/nifs/vix-0.44.0/vix.aarch64.o=nifs/vix-0.44.0/vix.aarch64.o
./beam-vix.com my_project -o my_project.com
```

OUT has these parts, in this order:

1. The bytes of BASE up to its central directory, with no change. The
   executable headers and the offsets of the entries of BASE stay
   correct.
2. A local entry for each new file, with its deflated bytes.
3. The central directory of BASE, and an entry for each new file.
4. A new end record.

The sizes of the parts give the length of OUT before the first byte. So
a server that keeps BASE and the deflated files (with their CRC-32) can
send OUT with a `Content-Length`, from the first byte, with no work for
each request but a copy. The script writes the length first, then
writes OUT with no seek, and then checks the length. The same inputs
give the same bytes. The script does not support ZIP64: OUT has fewer
than 65,535 entries and less than 4 GiB.

A local entry has no offset, so the entries of one package are the
same bytes in each program. Only the central directory changes with
the set of packages. `--parts` cuts the programs of each set into
segments, in DIR:

```sh
beam.com scripts/assemble.erl -- --parts BASE DIR KEY URL PKG:SPEC ...
```

- `beam-p.KEY.head`: the bytes of BASE up to its central directory.
- `beam-p.KEY.PKG.part`: the local entries of the files of PKG.
- `beam-p.KEY.SET.tail`: the central directory and the end record of
  the program of the packages of SET.
- `beam-p.plus.SET.txt`: the segments of SET, one on each line, after
  the text URL.

SET is each set of packages that is not empty: the names in the
sequence of `sort`, with a dot between them. The segments of a list,
one after the other, are the bytes of OUT with the specs of these
packages, in that sequence. `tests/run.sh` compares the two. The FIFO
beam.com streams them for a build URL ([`BUILDING.md`](BUILDING.md), "A
build URL").

Caution: a native NIF object runs in the VM with all of its rights, as
a native NIF does. A crash of the object stops the VM. A NIF in
WebAssembly cannot do this.

## Precompiled NIF libraries of Linux

Many packages on Hex give their NIF as a shared object of Linux for each
CPU, for musl and for glibc (rustler_precompiled, elixir_make).
`beam.com` loads such a file as it is: on x86_64 on each system (Linux,
macOS, Windows, and the BSDs), and on aarch64 on Linux and Windows. The code of the
library has the calling convention of System V (x86_64) or AAPCS64
(aarch64), as the code of `beam.com` has on each system, and each call
of the library into the C library goes to `beam.com`.

`c_src/cosmo/beam_com_nif_so.c` loads the file as a dynamic linker does:

- The segments go into one mapping, at any address. After the
  relocations, each page gets the protection of its segment, and the
  part of `PT_GNU_RELRO` becomes read-only. The initial values of the
  thread-local data come from the memory of the library after the
  relocations, so a pointer in `.tdata` is correct in each thread.
- Each name that the library needs comes from the table of the program
  (`beam_com_nif_syms.c`), through shims for the calls with the numbers
  and the structures of Linux: `errno`, the clocks, the flags of `open()`
  and `mmap()`, `struct stat`, `pthread_attr_t`, the futex of `syscall()`,
  `poll()` and `sigaltstack()`. The Rust objects of the store use the same
  shims (`c_src/rust/cosmo_rust.c`). A weak name that the program does not
  have is 0.
- The C library, `libm`, `libpthread`, `libdl`, `librt`, `libresolv`,
  `libutil`, `libanl` and `libgcc_s` are the program. A package can give its NIF with its own shared
  objects next to it: the loader finds each other library of `DT_NEEDED`
  in the folders of `DT_RUNPATH` or `DT_RPATH` that start with
  `$ORIGIN`, and in the folder of the library, and loads it before the
  library, once for each path. The libraries that it needs load in the
  same way. A name that a library does not have comes from the program,
  then from its libraries, in the order of `DT_NEEDED` and then of their
  own libraries, as the local scope of `dlopen()` on Linux. A name of the
  C++ runtime (`_Z...`, `__cxa_`, `__gxx_`) comes from the libraries
  first: on Linux, ERTS has no C++ runtime, so a C++ library uses the
  libstdc++ of its folder, or the libstdc++ of beam.com. A library that
  is not in these folders comes from the folder `nif/x86_64` or
  `nif/aarch64` of the zip of `beam.com`. The thread-local data of a library is
  available to the libraries that need it. A name with a hidden version
  (`DT_VERSYM`) is not a name of the library: the default version is. A
  unique name of GCC (`STB_GNU_UNIQUE`, for example a static member of a
  template) is one object: the copy of a library that the library needs
  wins over its own copy.
- A library can load another shared object of Linux with `dlopen()` and
  the path of the file, and get its names with `dlsym()`: ex_pdfium
  loads the `libpdfium.so` of its folder so. The loader loads the file as
  a library that a library needs, once for each path, and `dlclose()`
  does nothing. `dlopen()` of a name with no slash fails, and
  `dlerror()` gives the reason. `dlopen(NULL)` gives the program, whose
  `dlsym()` gives only the `enif_*` functions.
- `beam.com` has the `libstdc++.so.6` of GCC 16.2 for each CPU, in
  `nif/x86_64/` and `nif/aarch64/` of its zip: the libraries of the
  Ubuntu packages `libstdc++6-amd64-cross` and `libstdc++6-arm64-cross`
  (the build option `LIBSTDCXX`; `LIBSTDCXX=0` leaves them out). Each
  GitHub release of BEAM.com has their source as assets
  (`scripts/libstdcxx_source.sh`). Thus a
  precompiled NIF of C++ for glibc loads with no other file. The
  `libstdc++.so.6` of the folder of the NIF wins, as a package can give
  its own. All the NIFs that use the copy of `beam.com` share one C++
  runtime. A program of `beam.com INPUT -o OUTPUT` keeps `nif/` only
  when a shared object of its files needs `libstdc++.so.6` and its
  folder does not have one. The copy of `beam.com` is GCC 16.2: a NIF
  that needs a newer `GLIBCXX_` version needs its own copy. libstdc++
  uses names of glibc that Cosmopolitan does not have in the same form,
  and `c_src/cosmo/beam_com_nif_glibc.c` gives them:
  - The locales of glibc (the GNU model of libstdc++): each locale is
    the C locale. `newlocale()` gives the C locale for each name, so
    `std::locale("")` works with each value of `LANG`, and
    `nl_langinfo_l()` gives the values of the C locale of glibc. The
    codeset is UTF-8, as the multibyte functions of Cosmopolitan.
  - `gettext()` and `dgettext()` give each message as it is: the
    messages of the exceptions stay in English.
  - The checked functions of the wide characters, `fchmodat()`,
    `unlinkat()` and `statvfs()` with the numbers and the structure of
    Linux, `get_nprocs()`, `arc4random()`, and `__libc_single_threaded`
    (0: libstdc++ always uses atomic operations). The table of the
    program also has the helpers of libgcc for 128-bit integers and for
    `popcount`.
  - `__pthread_key_create()`, the old name of `pthread_key_create()`. The
    C++ headers of GCC for a glibc before 2.34 have a weak reference to
    it. When the name has no address, the library takes the program for
    one with a single thread: `std::mutex` takes no lock, and
    `std::shared_ptr` counts with no atomic operation. For example, the
    libvips of vix and the library of lazy_html have this reference.
  - On x86_64, the comparisons of `__float128`, `strtof128()` and
    `strfromf128()`. The two conversions go through `long double`: 64
    bits of precision, not 113.
  - On aarch64, `strtold()`: the `strtold()` of Cosmopolitan writes the
    format of x87 in a `long double` of aarch64, which is binary128.
  - The mutex and the condition variable
    (`c_src/cosmo/beam_com_nif_lock.c`). A library has the
    `pthread_mutex_t` of its C library, with 40 bytes (48 in glibc for
    aarch64), and that of Cosmopolitan has 64. So a library gets a mutex
    of 20 bytes, with the kind at the place of glibc, for the static
    initializers. A thread that waits uses the futex of Cosmopolitan.
  - The timed waits of pthread with a clock of Linux, which the headers
    of libstdc++ use for `std::condition_variable::wait_for()`,
    `std::timed_mutex` and `std::shared_timed_mutex`:
    `pthread_cond_clockwait()`, `pthread_mutex_clocklock()` and
    `timedlock()`, the timed locks of a read-write lock, and the clock of
    `pthread_condattr_setclock()`. Cosmopolitan has no timed lock of a
    read-write lock: such a lock tries again after a sleep that doubles,
    up to 1 ms. The futex of `syscall()` takes `FUTEX_CLOCK_REALTIME`
    too.
  A library gets these functions for the names of glibc (`__newlocale`)
  and of POSIX (`newlocale`), because libstdc++ uses both. A function of
  Cosmopolitan with a locale (`strtod_l()`) reads such a locale as the C
  locale.
- On aarch64, the GCC of Ubuntu and other systems signs the return
  addresses (`-mbranch-protection=standard`): `PACIASP` and `AUTIASP`,
  and the CFI `DW_CFA_AARCH64_negate_ra_state`. The unwinder of
  Cosmopolitan does not authenticate a return address, so an exception
  stopped at the first signed frame. The loader removes the signatures:
  each such instruction becomes `NOP` (`RETAA` becomes `RET`), and each
  `DW_CFA_AARCH64_negate_ra_state` becomes `DW_CFA_nop`. Thus the
  library has no protection of its return addresses in beam.com.
- The std of Rust for glibc names much of the C library, also in a NIF
  that never calls it: the processes (`execvp()`, `setsid()`,
  `posix_spawnattr_setpgroup()`), the network (`sendto()`,
  `socketpair()`), the files (`readdir64()`, `linkat()`, `futimens()`,
  `flock()`) and the unwinder (`_Unwind_GetCFA()`). The table and the
  shims give each name, with the numbers of Linux: the flags of
  `flock()`, of the messages and of `socketpair()`, `UTIME_NOW`, the
  resources of `getrlimit()`, and the advice of `madvise()`
  (`MADV_DONTNEED` gives zeros on each system). `__register_frame()`
  takes a section of `.eh_frame` (libgcc) or one FDE (libunwind), for the
  code of wasmtime. On Linux, `epoll_*`, `eventfd()` and `membarrier`
  (through `syscall()`) are the system calls of the kernel, and other
  systems have them as the sections below tell. A function of Linux that
  the system does not have (for example `waitid()`, `mkfifo()` and
  `inotify_*`) fails with `ENOSYS`.
- The libraries of C and C++ name more of glibc (libvips and glib,
  DuckDB, typst). The shims give:
  - The semaphores of POSIX: the `sem_t` of glibc has 32 bytes, and the
    `sem_t` of Cosmopolitan has 256, so the `sem_t` of the library holds
    the address of a semaphore of Cosmopolitan. A semaphore that
    processes share (`pshared`) fails with `ENOSYS`.
  - `statfs()` and `fstatfs()` with the structure of Linux, `setrlimit()`
    with the resources of Linux, `msync()` with its flags of Linux,
    `mkostemp()` and `posix_spawn_file_actions_addopen()` with the flags
    of `open()` of Linux, `lutimes()`, `fallocate()` (only the mode 0: a
    file that is too short gets the size), and `initstate_r()` and
    `random_r()` with the generators of glibc.
  - `dcgettext()`, `dcngettext()` and `textdomain()` give each message as
    it is. `getservbyname_r()` finds no service. `res_ninit()`,
    `res_nquery()` and `dn_expand()` fail, so glib finds no SRV or MX
    record. The extended attributes fail with `ENOTSUP`.
    `backtrace()` gives no frames. `dladdr()` finds only the libraries
    of the loader.
    `pthread_setattr_default_np()` does nothing.
- A NIF of C needs more of the C library. Shims give it `fcntl()` with
  the commands and the locks of Linux, the mutex types of Linux,
  `mremap()`, `utimes()`, the ctype tables of glibc, the `__isoc99_` and
  `__isoc23_` names, and the checked functions of `_FORTIFY_SOURCE`
  (`__memcpy_chk`, `__snprintf_chk`, and others). A buffer that is too
  small for a checked function stops the program, as in glibc.
- The signals have the numbers, the flags and the sets of Linux in
  `sigaction()`, `signal()`, `raise()`, `kill()`, `pthread_sigmask()`,
  `sigemptyset()`, `sigfillset()` and `sigaddset()`: Cosmopolitan has
  other numbers for some signals on some systems. A handler of the
  library gets the number of Linux, and the `siginfo_t` and the context
  of Cosmopolitan. `nftw()` gives its callback the `struct stat` and the
  types of Linux (`FTW_F` is 0 on Linux and 1 in Cosmopolitan).
- `setjmp()` and `longjmp()`, also with the names of glibc (`_setjmp`,
  `__sigsetjmp`, `__longjmp_chk`). On aarch64, the library gets its own
  copies, with no stub: a `longjmp()` through the trampoline (below)
  returns to a frame that the stack has used again. `sigsetjmp(env, 1)`
  saves the mask of signals, and `siglongjmp()` puts it back.
- The stack protector: on aarch64 the guard is `__stack_chk_guard`, one
  random value. On x86_64, glibc reads its guard at `%fs:0x28`, where
  Cosmopolitan has no value. The loader changes each such read to a read
  of the thread pointer of Cosmopolitan (`%gs:0x30`, or `%fs:0x30` on
  OpenBSD and NetBSD), a value that stays the same in a thread.
- The thread-local data gets a part of the static TLS area, as the data
  of a native NIF object does. The library reaches it with
  `__tls_get_addr`.
- The unwind table goes to libunwind, so a panic of Rust stops at the
  guard of Rustler. `DT_INIT` and `DT_INIT_ARRAY` run.
- On aarch64, the code of the library uses `x28` as a usual register, and
  Cosmopolitan keeps its thread pointer there. Each call of the library
  into the program goes through a stub and `bcn_so_tramp`, which keep the
  `x28` of the library and give `x28` the thread pointer of the program,
  from its copy in `tpidr_el0` (C73 of [`UPSTREAM.md`](UPSTREAM.md)). A
  call of the program into the library needs nothing, because `x28` is a
  register that a call keeps. The library reaches its thread-local data
  with TLS descriptors and `tpidr_el0`. The trampoline has the CFI of a
  usual frame, so libunwind goes through it.
- The frame of the trampoline moves the stack arguments of the caller.
  The functions of the program have 8 arguments or fewer, so a call
  gives them all in registers, except a call of a variadic function such
  as `snprintf()` or `enif_make_tuple()`. Only the stubs of these
  functions go to `bcn_so_tramp_va`, which copies 256 bytes of the stack
  arguments of the caller. A thread that the library starts
  (`pthread_create()`, `enif_thread_create()`) has 512 bytes of stack
  above its first function, so the copy stays in the stack.
- On Windows on ARM64, `x18` holds the address of the TEB of the thread,
  and each call of Windows reads it. The code of a library of Linux can
  change `x18`. So each function of the library that the program calls
  goes through an enter stub and `bcn_so_enter`: `nif_init`, the NIF
  functions of the entry, `load`, `upgrade` and `unload`, the
  constructors, and the functions that the library gives to
  `enif_open_resource_type()`, `enif_open_resource_type_x()`,
  `enif_init_resource_type()`, `enif_schedule_nif()`,
  `enif_thread_create()`, `enif_set_option()`, `enif_dlopen()`,
  `enif_dlsym()`, `pthread_create()`, `pthread_once()`,
  `pthread_key_create()`, `atexit()`, `__cxa_atexit()`,
  `__cxa_thread_atexit_impl()`, `qsort()`, `bsearch()`,
  `dl_iterate_phdr()`, `sigaction()`, `signal()`, `nftw()`,
  `_Unwind_Backtrace()` and `_Unwind_DeleteException()`. The personality
  routine of each CIE of the library (`rust_eh_personality`) gets an
  enter stub, because libunwind calls it: in its slot, or in place of its
  address when the CIE has no slot. The enter stub
  keeps `x18` in its frame, keeps the `x18` of the thread in a TLS slot,
  and puts `x28` in `tpidr_el0`, which Windows keeps for each thread.
- Cosmopolitan sends a signal to a thread only while the thread runs the
  code of the program. So the code that runs with the registers of the
  library is outside the code of the program: the stubs of the imports
  load `x18` from the slot before they go to the trampoline, a function
  of the library returns from an enter stub to a landing in a page of the
  loader, which loads `x18` again, and `setjmp()`, `longjmp()` and the
  function of the TLS descriptors are copies in that page. No
  instruction of the program runs with a value of the library in `x18`.

The limits:

- On aarch64, Linux and Windows only. The code of aarch64 for Linux uses
  `x18` as a usual register (the aarch64 build of rusty_csv 0.5.0 writes
  it 253 times), and macOS can change `x18` at any time. On macOS, use
  the dylib of macOS (below), a native NIF object, or WebAssembly.
- A library that the NIF needs and that is not in its folder or in
  `nif/CPU` of the zip stops the load, and the error names it. A name
  that the table, the shims and the libraries do not have stops the load
  too, and the error names it.
- On x86_64, the default source of `std::random_device` is the
  instruction `RDRAND` when the CPU has it. Under the x86_64 emulation of
  Windows on ARM64 (`BEAM_COM_NATIVE=0`), `RDRAND` failed, and
  `std::random_device` gave the exception "random_device: rdrand
  failed". The sources `"getentropy"` and `"arc4random"` work there.
- The relocations: on x86_64 `R_X86_64_RELATIVE`, `GLOB_DAT`,
  `JUMP_SLOT`, `64`, `DTPMOD64`, `DTPOFF64`, `TPOFF64` and `IRELATIVE`;
  on aarch64 `R_AARCH64_RELATIVE`, `GLOB_DAT`, `JUMP_SLOT`, `ABS64`,
  `TLSDESC`, `TLS_TPREL64`, `TLS_DTPMOD64`, `TLS_DTPREL64` and
  `IRELATIVE`. A name of the type `STT_GNU_IFUNC` that another library
  gives does not load.
- On x86_64, the initial exec model of thread-local data (`TPOFF64`,
  for example in mimalloc) loads on Linux, FreeBSD, NetBSD and OpenBSD.
  Its code reads the data at `%fs` plus an offset from the thread
  pointer of Cosmopolitan:
  - On Linux and FreeBSD, the `%fs` of each thread of `pthread_create()`
    is that pointer. The loader gives the main thread that value when the
    load runs there (`arch_prctl()` on Linux, `sysarch()` on FreeBSD).
  - On OpenBSD and NetBSD, Cosmopolitan keeps the pointer in `%fs` of
    each thread.
  - On Windows and macOS, a program cannot set `%fs`. The loader changes
    the instructions of the library that use it ("Thread-local data on
    Windows and macOS", below).
- `rustler_precompiled` and `elixir_make` get the file of the system of
  the computer: they read `erlang:system_info(system_architecture)` (O28
  of [`UPSTREAM.md`](UPSTREAM.md)). On Linux and on Windows, that is the
  shared object of Linux. On macOS on Apple silicon, it is the dylib of
  macOS (below). On the BSD systems, these packages have no file of the
  system, and on an Intel Mac, a dylib can need frameworks of macOS. So
  on these systems `beam.com` sets `TARGET_ARCH`, `TARGET_OS=linux` and
  `TARGET_ABI=gnu` for them ("A Mix project with NIF packages", above):
  they get the shared object of Linux for x86_64.
- On Windows on ARM64, the native aarch64 half gets the file of Linux for
  aarch64, and it loads it. With `BEAM_COM_NATIVE=0`, the x86_64 half
  runs under the emulation of Windows, and it loads the file of Linux for
  x86_64 ([`PLATFORMS.md`](PLATFORMS.md)).
- A NIF of C for Linux on Windows takes paths in the form of
  Cosmopolitan: `/C/Users/me/db.sqlite`, not `C:\Users\me\db.sqlite`.
  SQLite of Linux takes a path with no `/` at the start as a relative
  path.

`tests/programs/so_check.erl` loads the builds of rusty_csv 0.5.0 of the
CPU for musl and glibc from its release, with the checksums of the
package, and
calls the NIF: a parse, a parallel parse (the threads of Rust), the
streaming parser (a resource), and 50 processes at a time.
`tests/programs/exqlite_check.erl` loads the build of exqlite 0.44.0 (a
NIF of C with SQLite) for glibc, and uses it: a database in memory,
statements with bindings, a file with two connections and a lock, the
WAL mode, serialize, and 50 processes at a time.
`tests/programs/keccak_check.erl` loads the build of ex_keccak 0.7.8
for glibc and the CPU, a NIF of Rust that names much of the std of Rust,
and checks two hashes and 50 processes at a time.
`tests/programs/so_probe_check.erl` loads `tests/cosmo/so_probe.c`, a
small NIF library of Linux for aarch64 and x86_64. On aarch64, it puts
other values in `x18` and `x28` at each return to the program. It calls
each kind of function above: the threads, the callbacks, `setjmp()` and
`longjmp()` with the mask of signals, the signals, `nftw()`, and the
unwinder with a personality routine in a slot and one with no slot.
Its libraries (`tests/cosmo/so_probe_dep.c`, from
`tests/cosmo/so_probe.sh`) check the libraries in the folder of a NIF: a
chain of two, a constructor, calls in both directions, data,
thread-local data with a pointer in a new thread, and unique objects.
`tests/cosmo/nif_so_check.c -w` checks the same stubs on Linux, with a
value in `x18`. `tests/programs/cxx_check.erl` loads
`tests/cosmo/cxx_probe.cc`, a NIF of C++ that g++ builds with the
`libstdc++.so.6` of g++ in its folder (`tests/cosmo/cxx_probe.sh`). The
NIF uses 18 parts of libstdc++: exceptions of the NIF and of libstdc++,
threads, a condition variable, `thread_local`, regular expressions, wide
streams, `std::async`, `std::filesystem`, `std::format`,
`std::float128_t`, `std::locale("")`, timed waits, `std::latch`,
`std::barrier`, the waits of a `std::future`, and file streams.
`tests/cosmo/nif_so_check.c` loads a library with no ERTS and writes the
functions of its `nif_init`; with `-n`, it writes each name that the
library needs and that the program does not have.

### Raw system calls of Linux

Some libraries make the system calls of Linux themselves, with the
instruction `syscall` (x86_64) or `svc #0` (aarch64), and not through the
functions of the C library. The backend `linux_raw` of rustix does this,
for example in wasmtime (wasmex), async-io (baml_elixir), crossterm
(ex_ratatui), and the file locks of fs4 and fd-lock. A survey of the
builds for Linux on x86_64 of 68 popular packages found such calls in 13
of them: wasmex (365), liter_llm (41), tree_sitter_language_pack (24),
baml_elixir (21), ex_ratatui (19), explorer (17), vega_lite_convert (14),
xberg (12), typster and ash_typst (6), and typst, imprintor and
kreuzberg (3).

On Linux, these calls go to the kernel. On another system, the same
numbers are other system calls: for example, `mmap` (9) is `link()` on
FreeBSD. So off Linux, the loader changes each such instruction before
any code of the library runs (`so_raw_scan()` of
`c_src/cosmo/beam_com_nif_so.c`):

- The unwind table, with its index (`.eh_frame_hdr`), gives the start and
  the size of each function. On x86_64, the length decoder of XED (in
  libcosmo) reads each instruction of a function that has the bytes
  `0f 05`, and each `syscall` becomes `ud2`. The same bytes inside another
  instruction do not change.
- x86_64: the `SIGILL` of a changed instruction goes to
  `so_sig_entry()`. It runs the call with the functions of the program,
  puts the result of Linux (or a negative error number of Linux) in
  `rax`, and goes to the next instruction. Another `SIGILL` goes to the
  handler of the library (wasmtime uses `ud2` for its traps), or to the
  handler before.
- aarch64 (Windows on ARM64): each `svc #0` becomes a `b` to a stub of
  its own, after the image, with no signal. The stub keeps
  `x16` and `x30` and calls `so_raw_svc`, which keeps each other
  register but `x0`, the flags and the vector registers, and calls the
  emulation through `bcn_so_tramp`. The loader counts the words of
  `svc #0` in the code of the file for the room of the stubs. A call
  more than 128 MB from its stub stays as it is.
- A library that does not load gives its addresses back, so other code
  at these addresses is not changed.
- The loader runs these calls with the shims of the C library of Linux
  (above), so the numbers, the flags and the structures are of Linux:
  - Files and folders: `openat` (and `open`), `read`, `write`, `lseek`,
    `pread64`, `pwrite64`, `readv`, `writev`, `close`, `fstat`,
    `newfstatat` (and `stat`, `lstat`), `mkdirat`, `unlinkat`,
    `renameat`, `renameat2` with no flags, `faccessat`, `fcntl`, `flock`,
    `fsync`, `fdatasync`, `ftruncate` and `fallocate`.
  - Descriptors: `pipe2` (and `pipe`), `dup`, `dup3`, and `ioctl` with
    `FIONREAD`, `FIONBIO`, `FIOCLEX`, `FIONCLEX` and the requests of a
    terminal ("The terminal", below).
  - Other calls: `getrandom`, `clock_gettime`, `getpid`, `gettid`,
    `getuid`, `geteuid`, `getgid`, `getegid`, `getcwd`, `sched_yield`,
    `futex` and `membarrier` (on Linux and Windows).
  - epoll and eventfd: `epoll_create1`, `epoll_ctl`, `epoll_wait`,
    `epoll_pwait` with no mask of signals, and `eventfd2`, as the
    functions of glibc ("epoll and eventfd", below).
  - The network: `socket`, `socketpair`, `connect`, `accept4` (and
    `accept`), `bind`, `listen`, `shutdown`, `getsockname`,
    `getpeername`, `setsockopt`, `getsockopt`, `sendto`, `recvfrom`,
    `sendmsg`, `recvmsg`, `poll` and `ppoll`, as the functions of glibc
    ("The network functions", below).
  - Memory: `mmap` (the flags of Linux), `munmap`, `mprotect`, `madvise`
    and `mremap`.
  - `statx` gives `-ENOSYS` (rustix then uses `newfstatat`), the calls
    of extended attributes give `-EOPNOTSUPP`, and `renameat2` with a
    flag gives `-EINVAL`.
- Each other call gives `-ENOSYS`: the library gets an error, and never
  a wrong system call of the host. With `BEAM_COM_NIF_DEBUG`, the line
  `nif_syscall:` gives the number of each call that gets an error, for
  its first error.
- On Linux with `BEAM_COM_NIF_SYSCALL=trap`, the project of 17 packages
  gives 17 of 17: wasmex runs with each of its raw calls in the trap.
- The decoder reads only the functions with the bytes `0f 05`. The load
  of the build of wasmex (68 MB) takes approximately 0.05 s more. For
  explorer, typst and wasmex, the loader finds the same count of calls
  as `objdump`: 17, 3 and 365.

`BEAM_COM_NIF_SYSCALL=trap` changes the instructions also on Linux, for
the tests, and `BEAM_COM_NIF_SYSCALL=0` never changes them. With
`BEAM_COM_NIF_DEBUG`, the line `nif_syscall:` gives the count of each
library. `raw()` of `tests/cosmo/so_probe.c` makes raw calls of five
kinds, `raw2()` makes 19 checks of files, folders and pipes, and
`tests/programs/so_probe_check.erl` checks them on each system.
`scripts/steps.sh` runs them on Linux as they are and with
`BEAM_COM_NIF_SYSCALL=trap`, for x86_64 and aarch64.

### epoll and eventfd

Only Linux has epoll and eventfd. On each other system, the loader gives
a library of Linux its own epoll and eventfd on `poll()`
(`c_src/cosmo/beam_com_nif_epoll.c`), on x86_64 and aarch64, for the
functions of glibc and for the raw system calls:

- An epoll object keeps a list of fds. `epoll_wait()` calls `poll()` on
  them and on a wake socket: a UDP socket of 127.0.0.1 that is connected
  to itself. A change of the list and a write to an eventfd wake it.
- `poll()` tells a level, and mio uses edges (`EPOLLET`). The object
  keeps the events that it gave, and does not poll for them again until
  the library reads data, gets `EAGAIN`, writes fewer bytes than it asked
  for, or calls `EPOLL_CTL_MOD`. For this, the library gets its own
  `read()`, `write()`, `recv()`, `send()`, `accept()`, `connect()`,
  `dup()` and `close()`. An event can come one time too many, which a
  program that uses edges expects.
- The value of an eventfd is in the loader, with `EFD_SEMAPHORE`. Its fd
  is a UDP socket of the same kind, so that `poll()` of the library works
  on it.
- `poll()` of the systems differs from Linux after a close. A TCP
  socket gives `POLLHUP` on OpenBSD and macOS after the close of one
  side only. For such a socket, the loader reads with `MSG_PEEK` and
  asks `select()`, and gives `EPOLLRDHUP`, `EPOLLOUT` and `EPOLLHUP` as
  Linux does.
- A socket pair of Cosmopolitan is a pipe on Windows. The loader sets
  `O_NONBLOCK` on it with `fcntl()`, for the signal pipe of Tokio.
- `epoll_pwait()` with a mask of signals gives `ENOSYS`, and an epoll fd
  in another epoll gives `EINVAL`.

`BEAM_COM_NIF_EPOLL=poll` selects this epoll also on Linux, for the
tests. `ep()` and `ep_raw()` of `tests/cosmo/so_probe.c` use epoll and
eventfd as mio does, through glibc and with raw system calls. `ep2()`
checks 12 more parts on TCP sockets, eventfds and a socket pair. The
kernel of Linux and this epoll must give the same answers.

### The network functions

Linux, the BSD systems, macOS and Windows have the same functions for
sockets, with other numbers: `AF_INET6` is 10 on Linux, 23 on Windows and
30 on macOS. Off Linux, the loader gives a library of Linux functions
that change these numbers (`c_src/cosmo/beam_com_nif_net.c`), for the
functions of glibc and for the raw system calls:

- The families, `SOCK_NONBLOCK` and `SOCK_CLOEXEC`, the family in each
  address, the flags of messages (`MSG_NOSIGNAL`, `MSG_PEEK`), and the
  options of sockets, TCP, IPv4 and IPv6. An option that the system does
  not have gives `ENOPROTOOPT`.
- `SO_ERROR` gives an error number of Linux (C94 of
  `docs/UPSTREAM.md`). `SO_DOMAIN` and `SO_PROTOCOL` work on each system.
- `getaddrinfo()`, `getnameinfo()`, `inet_ntop()` and `inet_pton()` with
  the numbers and the errors of Linux. The names come from the resolver
  of Cosmopolitan.
- `sendmsg()` and `recvmsg()` with one or more buffers. Control data
  (for example a file descriptor, `SCM_RIGHTS`) works only on Linux.
  `sendmmsg()` and `recvmmsg()` give `ENOSYS`.
- The root certificates. A library with OpenSSL or rustls looks for them
  in files such as `/etc/ssl/cert.pem`, which Windows does not have.
  `beam.com` makes a file of the root certificates of Windows at its
  start, for `public_key:cacerts_get/0` ([`PLATFORMS.md`](PLATFORMS.md)).
  A library on Windows gets the name of this file from
  `getenv("SSL_CERT_FILE")`, when the user did not set the variable. On
  NetBSD, it gets `/etc/openssl/certs/ca-certificates.crt` in the same
  way. The environment of the program does not change.

`BEAM_COM_NIF_NET=shim` selects these functions also on Linux, for the
tests. `net()` of `tests/cosmo/so_probe.c` checks them in 12 parts, with
TCP and UDP on IPv4 and IPv6, and `certs()` checks the certificates.

### The terminal

A library of Linux has the settings of a terminal in `struct termios` of
glibc and musl (`tcgetattr()`, `tcsetattr()`), or in the structure of the
kernel (`ioctl()` with `TCGETS` or `TCGETS2`, as rustix and crossterm use
it). Cosmopolitan has its own structure. On the BSD systems and macOS, the
flags, the control characters and the speeds also have other numbers. The
loader changes them on each system (`c_src/cosmo/beam_com_nif_tty.c`):

- `tcgetattr()`, `tcsetattr()`, `cfmakeraw()`, the functions of the
  speeds, `tcflush()`, `tcflow()`, `tcdrain()`, `tcsendbreak()`, the
  process group of the terminal, and `openpty()`.
- `ioctl()` with `TCGETS`, `TCSETS`, `TCSETSW`, `TCSETSF`, the four
  requests with a 2 at the end, `TCSBRK`, `TCXONC`, `TCFLSH`,
  `TIOCGPGRP`, `TIOCSPGRP`, `TIOCGWINSZ` and `TIOCSWINSZ`.
- A flag of the system that Linux does not have keeps its value. A flag
  of Linux that the system does not have has no effect.
- Windows has no `openpty()`.

`tty()` of `tests/cosmo/so_probe.c` checks them in 7 parts with
`openpty()`. On Windows, it checks only the error for a file that is not
a terminal.

### Thread-local data on Windows and macOS

On Linux for x86_64, `%fs` has the thread pointer. A library with the
initial exec model reads its thread-local data at `%fs` plus an offset. A
program cannot set `%fs` on Windows and macOS: there, Cosmopolitan has
its thread pointer in a slot at `%gs`. The loader finds each instruction
of the library that uses `%fs`, with the decoder of the raw system calls
(above), and changes it before the code runs (`so_fs_code()` of
`c_src/cosmo/beam_com_nif_so.c`):

- A read of the thread pointer (`%fs:0`) gets the slot at `%gs`, with an
  instruction of the same size.
- A read or a write of a variable at `%fs:(REG)` becomes a jump to a stub
  after the image. The stub finds the address of the variable and does
  the same operation. It changes no other register and no flags.
- The jump has 5 bytes. For a shorter instruction, the instruction beside
  it moves into the stub too. It moves only when no branch of the
  function goes to it. When the jump has no room, the library does not
  load, and the error says so.

With `BEAM_COM_NIF_DEBUG`, the line `nif_tls:` gives the count of the
instructions and of the stubs. `BEAM_COM_NIF_FS=stub` does this also on
Linux, for the tests. `forms()` of `tests/cosmo/so_probe_ie.c` checks 12
forms of instructions.

A library of the C compiler in `beam.com` uses `%fs` only to read the
thread pointer, so it needs no stub. Its aarch64 file reads the thread
pointer from `tpidr_el0`, which has no thread pointer on macOS. That code
does not change `x28`, where the program keeps its thread pointer, so the
loader makes each of these instructions read `x28` there.
`BEAM_COM_NIF_FS=stub` does this also on Linux.

### Libraries that write code

wasmtime (wasmex) writes machine code, reserves much memory, runs the code
on its own stacks, and uses the handlers of crash signals. On Windows, the
loader gives a library of Linux these properties of Linux:

- Memory: the private anonymous mappings of a library are memory of
  `VirtualAlloc()` that the loader manages (`bcn_glibc_mmap()` of
  `c_src/cosmo/beam_com_nif_glibc.c`). A mapping of `PROT_NONE` uses no
  memory until `mprotect()` makes its pages accessible: wasmtime reserves
  4 GB for each memory of a module. `munmap()` takes a part of a
  mapping, `MAP_FIXED` gives new pages in it, and `MADV_DONTNEED` gives
  the memory back.
- The address of a `SIGSEGV`: Cosmopolitan gives the address of the
  instruction in `si_addr`. A vectored exception handler of the loader
  (`so_win_fault()` of `c_src/cosmo/beam_com_nif_so.c`) keeps the address
  that the instruction used, and wasmtime gives a trap for a load outside
  the memory of a module.
- The return from the handler of a crash signal on arm64: on a CPU with
  SVE, the context of the thread has the flag of the extended state, and
  `NtContinue()` refused the copy of Cosmopolitan. The same exception
  handler clears the flag.
- New code on arm64: Windows does not permit `mrs xN, ctr_el0` and `ic
  ivau` in a program. The loader replaces the first with a constant (lines
  of 64 bytes) and the second with a branch to a stub that calls
  `NtFlushInstructionCache()`. `mprotect()` with `PROT_EXEC` also clears
  the instruction cache.
- `membarrier()` calls `FlushProcessWriteBuffers()`, as wasmtime does in
  its build for Windows.

`vm()` and `fault()` of `tests/cosmo/so_probe.c` check these. `fault()`
runs on each system.

FreeBSD and macOS also differ from Linux for a crash signal: an access to
a page that does not permit it gives `SIGBUS` there, and `SIGSEGV` on
Linux. A handler of `SIGSEGV` of a library of Linux gets this `SIGBUS` as
a `SIGSEGV` (`so_bus_install()`).

OpenBSD permits a stack only in memory of `mmap()` with `MAP_STACK`. It
ends a program that uses other memory as a stack ("not MAP_STACK" in the
log of its kernel). wasmtime makes its stacks with no such flag. So on
OpenBSD, each private mapping of a library with a size of 64 MB or less
gets it, when the pages become readable and writable (`bcn_obs_*` of
`c_src/cosmo/beam_com_nif_glibc.c`). A larger mapping cannot be a stack
there.

## Precompiled NIF libraries of macOS

On Apple silicon, `rustler_precompiled` and `elixir_make` get the build
of the package for `aarch64-apple-darwin`: a Mach-O dylib with the name
`.so`. On an Intel Mac, they get the build of Linux for x86_64 (above),
and `load_nif/2` loads a dylib for `x86_64-apple-darwin` that a program
gives it. On Apple silicon, the code of Linux for
aarch64 cannot run (it uses `x18`), but the code of macOS can: it does
not use `x18`. The code of macOS calls the system only through its
imports. `c_src/cosmo/beam_com_nif_macho.c` loads the dylib as `dyld`
does:

- The segments go into one mapping. The rebase and bind opcodes of
  `LC_DYLD_INFO`, or the chained fixups of `LC_DYLD_CHAINED_FIXUPS`, run
  at the load: each import gets its address then, also a lazy import.
- Each import comes from shims for the structures and the numbers of
  macOS that differ from Cosmopolitan, else from the table of the
  program (`beam_com_nif_syms.c`). The shims are for `struct stat`,
  `struct dirent`, `struct statfs`, `struct flock` of `fcntl()`,
  `stack_t`, the keys of `sysconf()`, the mutex types, the static
  initializers of a mutex and of a condition variable, the semaphores of
  libdispatch, the zones of malloc, `sysctlbyname()`,
  `CCRandomGenerateBytes()`, the streams of stdio (`__stderrp`), the
  guard of the stack protector, and the checked functions of
  `_FORTIFY_SOURCE`. They also change the numbers of `errno`, the
  signals, and the flags of `open()`: Cosmopolitan has the numbers of
  Linux on each system. On macOS, the flags of `mmap()` in Cosmopolitan
  are the numbers of macOS. A suffix of a name, such as `$INODE64` or
  `$NOCANCEL` of x86_64, names the variant that macOS uses today.
- On aarch64, the code of macOS gives the variadic arguments of a call on
  the stack, and its `va_list` is the address of the next one. An entry
  of the loader gives such a call its arguments in the form of
  Cosmopolitan: for `open()`, `fcntl()`, `ioctl()`, the printf functions,
  `sscanf()`, `syslog()`, and `enif_make_tuple()`, `enif_make_list()`,
  `enif_fprintf()` and `enif_snprintf()` of ERTS. The stubs of these
  functions go to `bcn_so_tramp_va`, which copies 256 bytes of these
  arguments: 32 at most.
- On aarch64, each call into the program goes through the stubs and the
  trampoline of the shared objects of Linux on aarch64 (above). On macOS,
  the trampoline reads the thread pointer of the program from its copy
  in the TSD slot of libSystem (C73 of [`UPSTREAM.md`](UPSTREAM.md)).
- The descriptors of the thread-local variables (`__thread_vars`) get a
  function of `beam.com`, and their data gets a part of the static TLS
  area.
- The DWARF unwind table (`__eh_frame`) goes to libunwind. A function
  that has only a compact entry in `__unwind_info` gets an FDE from that
  entry: the mode FRAME on aarch64, and the modes RBP_FRAME and
  FRAMELESS on x86_64. A panic of Rust thus stops at the guard of
  Rustler. The frameless entries of aarch64 are for leaf functions.
- The initializers (`__mod_init_func` or `__init_offsets`) run: Rustler
  adds each NIF function to its list in them.

The limits:

- macOS only.
- The dylib can need only `libSystem.B.dylib` and `libiconv.2.dylib`.
  On Apple silicon, dyld loads a dylib that needs another library
  (below).
- On aarch64, a variadic function with no entry of the loader (for
  example `execl()`, `fscanf()` or `warn()`) does not load.
- On x86_64, a function of 32-bit inodes (for example `stat` with no
  `$INODE64`) does not load.
- The chained fixups load with the pointer formats `DYLD_CHAINED_PTR_64`
  and `DYLD_CHAINED_PTR_64_OFFSET`. The formats of arm64e do not load.
- A name that the table and the shims do not have stops the load, and
  the error names it. On Apple silicon, dyld then loads the dylib
  ("dyld on Apple silicon", below).
- The destructors of the thread-local variables do not run when a
  thread stops.

`tests/programs/so_check.erl` with the ABI `darwin` loads the build of
rusty_csv 0.5.0 for macOS and the CPU, on macOS, with the same checks as
for Linux. `tests/programs/exqlite_check.erl` with the OS `darwin` loads
the build of exqlite 0.44.0 for macOS and the CPU, with the same checks
as for Linux. `tests/cosmo/nif_so_check.c` also loads a dylib of macOS for
its CPU on each system: on Linux, the dylib of rusty_csv runs its
initializers and gives its 24 functions. `tests/cosmo/macho_probe.c` is
a small NIF of macOS: `ld64.lld` links it with chained fixups, and
`nif_so_check` loads it.

### dyld on Apple silicon

Many builds for macOS need more than libSystem: vix needs libvips (in
its package, through `@rpath`), AppKit and libc++, and ex_pdfium needs
CoreFoundation, and loads PDFium, which needs AppKit and CoreGraphics.
On Apple silicon, dyld, the dynamic linker of macOS, loads such a dylib,
as for the usual Erlang on a Mac (`bcm_dyld_open()` of
`c_src/cosmo/beam_com_nif_macho.c`). The dylib then uses the libraries of
macOS, with their malloc, their threads and their unwinder.

- dyld loads the dylib when it names a library other than
  `libSystem.B.dylib` and `libiconv.2.dylib`. `BEAM_COM_NIF_DYLD=1`
  makes dyld load each dylib, and `BEAM_COM_NIF_DYLD=0` none.
- dyld also loads a dylib that the loader above refuses: for example, a
  build of Rust that needs a name of libSystem that the table does not
  have (`NDR_record`, `_NSGetArgc`, `_DefaultRuneLocale`,
  `__sincos_stret`, `__exp10`). The builds of autumn, ex_keccak,
  ex_secp256k1, mdex, resvg and wasmex need these names. The loader
  binds the imports before it runs the initializers, so a refused dylib
  ran no code. With `BEAM_COM_NIF_DEBUG`, the line `nif_dyld:` gives
  the error of the loader.
- beam.com calls the `dlopen()` of the APE loader (`__syslib`).
  `cosmo_dlopen()` is not for this: it changes a name that ends with
  `.so` to `.dylib`.
- A NIF dylib finds the `enif_*` functions in the process. beam.com is
  not a Mach-O program that dyld knows, so the helper dylib
  `nif/macos/libbeam_com_enif.dylib` of the zip exports them: each one
  is a jump through a table that beam.com fills with its stubs. The
  stubs give `x28` the thread pointer of the program, as for the loader
  above. `scripts/enif_dylib.sh` builds the helper from
  `c_src/cosmo/beam_com_enif_dylib.c` with clang and `ld64.lld`, which
  signs it (ad hoc). dyld loads only a file on the disk, so the helper
  goes to the folder `nif` of the cache of beam.com first
  (`BEAM_COM_CACHE`, else `XDG_CACHE_HOME/beam.com`, else
  `HOME/.cache/beam.com`).
- A thread that the dylib starts (glib, Rust) is a thread of the system,
  with no thread pointer of Cosmopolitan. Its first call of beam.com
  gives it one (`bcn_so_adopt` of `c_src/cosmo/beam_com_nif_so.c`): a
  thread block, a thread id and a `PosixThread`, as `pthread_create()`
  makes them. A key of libSystem frees them after the thread ends.
  vix sends the result of a streaming save from such a thread with
  `enif_send()`.
- `enif_fprintf()` of such a dylib writes to `stdout` and `stderr` of
  libSystem: they become the streams of the program. Another stream
  gives `EBADF`.
- A program of `beam.com INPUT -o OUTPUT` keeps `nif/macos/` (43 KB)
  when one of its files is a dylib of macOS for arm64: also a program
  made on Linux or Windows, with the builds of each platform ("One
  program for each platform", above).

The limits:

- Apple silicon only. Cosmopolitan has no `dlopen()` on x86_64 macOS, so
  on an Intel Mac such a dylib does not load. There, `beam.com` gets the
  builds of Linux for x86_64 of the packages.
- With no clang and `ld64.lld` in the build, beam.com has no helper, and
  such a dylib does not load.

`tests/programs/nif_deps_check` loads vix 0.44.0 and ex_pdfium 0.7.0
with dyld on Apple silicon. With `BEAM_COM_NIF_DYLD=1`, `so_check.erl`
and `exqlite_check.erl` pass with dyld too.

## Speed

The NIF of `bcrypt_elixir` as a native NIF object runs at the speed of
the same NIF as a static NIF: one hash with cost 12 took 241 to 243 ms
as an object, and 237 to 269 ms as a static NIF, on one x86_64
computer. The two give the same hash.

The NIF of `rusty_csv` (Rust) also loads as an object, from the object
of its static NIF: `parse_string_parallel` parses 200,000 rows in 260 ms
with the threads of rayon. The NIF of `ex_pdfium` (Rust and PDFium in
C++) loads as an object too, with libc++: it makes, opens, renders and
reads PDF documents.

The bcrypt NIF of `bcrypt_elixir`, one hash with cost 12, on x86_64:

| Mode | Time |
|---|---|
| Native NIF | 255 ms |
| AOT file (`--bounds-checks=1`, generic CPU) | 318 ms |
| Interpreter (`.wasm`) | 2,400 ms |
| The WebAssembly runtime of the edge (the engine of Node.js 26) | 339 ms |

`exqlite` (SQLite), 10,000 inserts in one transaction into a database
file: 195 ms with the AOT file, 543 ms with the interpreter.

A call into the library costs about 0.2 µs with the AOT file, and each
`enif_*` function that the module calls about 70 ns (x86_64, 2.8 GHz).
A call of a native NIF costs about 20 ns.

## Make the `.wasm` file

For a project with C code, `beam.com` makes this file itself ("C code at
the edge", above). Make it with another compiler for C++ or Rust, or for
code that needs the optimizer of that compiler. `beam.com` then uses your
file.

1. Get the headers. `beam.com --nif-include` writes `erl_nif.h` and the
   files that it includes (with the C types of wasm32) to the cache of
   `beam.com`, and prints their directory.
2. Compile the C files for `wasm32-wasip1`, as a reactor (a module with
   no `main`), with these headers.

With [Zig](https://ziglang.org/):

```sh
zig cc -target wasm32-wasi -O2 -s -mexec-model=reactor \
    -I"$(beam.com --nif-include)" -o priv/my_nif.wasm c_src/my_nif.c
```

With [wasi-sdk](https://github.com/WebAssembly/wasi-sdk) (or a clang
with a WASI sysroot):

```sh
$WASI_SDK/bin/clang --target=wasm32-wasip1 -O2 -s -mexec-model=reactor \
    -I"$(beam.com --nif-include)" -o priv/my_nif.wasm c_src/my_nif.c
```

The headers make the module a NIF library: `ERL_NIF_INIT` exports
`nif_init`, an allocator and `chdir`, and each `enif_*` function is an
import of the module `env`. So the link needs no other flag.

The file name is the name that the NIF gives to `load_nif/2`, with
`.wasm`: for `erlang:load_nif(filename:join(PrivDir, "my_nif"), 0)`,
the file is `priv/my_nif.wasm`.

A library that uses other C libraries must compile them for
`wasm32-wasip1` too. WASI preview 1 has no threads, no `dlopen()` and
no signals. For SQLite, for example, give `-DSQLITE_THREADSAFE=0
-DSQLITE_OMIT_LOAD_EXTENSION=1 -DSQLITE_OMIT_WAL=1`, and the emulated
parts of wasi-libc (`-D_WASI_EMULATED_MMAN -lwasi-emulated-mman`, and
the same for `SIGNAL` and `PROCESS_CLOCKS`).

## Make the AOT files

An AOT file holds machine code: compile it with `wamrc`, the AOT
compiler of [WAMR](https://github.com/bytecodealliance/wasm-micro-runtime),
of the WAMR version of `beam.com` (2.4.6; see `WAMR_VERSION` in
`scripts/steps.sh`). Give these options:

```sh
wamrc --target=x86_64 --cpu=x86-64 --bounds-checks=1 \
    -o priv/my_nif.x86_64.aot priv/my_nif.wasm
wamrc --target=aarch64 --cpu=generic --bounds-checks=1 \
    --cpu-features=+reserve-x18,+reserve-x28 \
    -o priv/my_nif.aarch64.aot priv/my_nif.wasm
```

> **Caution:** An AOT file is native code. It runs with all the rights
> of `beam.com`, as a native NIF does. Without `--bounds-checks=1`, an
> access outside the memory of the module can write the memory of
> `beam.com` (`beam.com` runs WebAssembly without guard pages). Without
> `--cpu`, `wamrc` uses the CPU of your computer, and the file can stop
> with an illegal instruction on another computer. On aarch64, without
> `+reserve-x28`, the code can change the register that holds the thread
> pointer of `beam.com`, and the VM crashes; macOS can change x18 at
> any time, so the code must not use it either.

The AOT files are optional: without them, the `.wasm` file runs in the
interpreter. When an AOT file does not load (another WAMR version, or a
system that refuses memory that is both writable and executable), the
`.wasm` file runs.

On macOS with Apple silicon, the AOT code runs from memory with
`MAP_JIT`, as the JIT of the VM does.

## C++ (lazy_html)

[lazy_html](https://hex.pm/packages/lazy_html) (the HTML parser of
`Phoenix.LiveViewTest`, a C++ NIF with fine and lexbor) uses its
precompiled NIF library natively, as vix does. The build of Linux needs `libstdc++.so.6`, and the loader takes the one of
`beam.com` (`nif/CPU/`). On Apple silicon, the build of macOS needs
`libc++`, so dyld loads it. `beam.com DIR -o app.com` puts the builds of
the three platforms into the program, and `mix test` with `beam.com
mix` gets the build of the computer, as elixir_make does. CI runs the
tests of `examples/phoenix_demo` (LiveViewTest) with lazy_html 0.1.16.

The runtime of the edge runs only a NIF library in WebAssembly ("At the
edge", below). `beam.com` has this library for lazy_html 0.1.16 and
0.1.17 (each 150 KB compressed), and puts the one of the version into the
edge part of a program (`beam_com_wasm:with_nifs/2`). So a project can use
one of these versions in its code, not only in its tests. Another version
gets a warning in the build, and its NIF does not load at the edge: the
functions of two versions can be different (0.1.17 changed `nodes`). A
package with its own `.wasm` file in priv keeps that file.
`tests/programs/edge_deps_check` is the test.

[`scripts/lazy_html.sh`](../scripts/lazy_html.sh) builds the libraries
(`priv/edge/nifs/lazy_html-VERSION/`), as follows. A new version needs its
checksums in this script, and its patch in `patches/lazy_html/VERSION/`.

wasm32-wasi links no C++ exceptions, so fine and lazy_html need a small
change, which a flag turns on:
[`patches/fine/0001-no-exceptions.patch`](../patches/fine/0001-no-exceptions.patch)
(in `deps/fine`) and
[`patches/lazy_html/0.1.17/0001-no-exceptions.patch`](../patches/lazy_html/0.1.17/0001-no-exceptions.patch)
(in the package). fine 0.2.0 makes the text of a decode error only when
the error leaves the decoder, so `from_tree` of a deep tree needs no
other patch (`docs/UPSTREAM.md`, F2). Then, with
lexbor at the commit of the `Makefile` of lazy_html:

```sh
# lexbor: each .c file of source/lexbor, but ports/windows_nt
zig cc -target wasm32-wasi -O2 -std=c99 -DLEXBOR_STATIC \
    -D_POSIX_C_SOURCE=199309L -I"$LEXBOR/source" -c FILE.c -o FILE.o
zig ar rcs liblexbor.a *.o
zig c++ -target wasm32-wasi -mexec-model=reactor -O3 -std=c++17 \
    -fno-exceptions -DFINE_NO_EXCEPTIONS -DLEXBOR_STATIC -fvisibility=hidden \
    -I"$(beam.com --nif-include)" -Ideps/fine/c_include -I"$LEXBOR/source" \
    c_src/lazy_html.cpp liblexbor.a -s -o priv/liblazy_html.wasm
```

A document of 553 KB, the median of 15 calls, with lazy_html 0.1.13
(the AOT file and the interpreter: the build in WebAssembly):

| Step | Native NIF | AOT file | Interpreter |
|---|---|---|---|
| `from_document` | 16.7 ms | 29.9 ms | 233 ms |
| `query` | 1.1 ms | 1.5 ms | 12.8 ms |
| `to_html` | 3.7 ms | 6.0 ms | 46.5 ms |
| `to_tree` | 11.9 ms | 40.3 ms | 122.6 ms |

16 processes that use the library at the same time (the concurrent test
of lazy_html, 21,000 calls): 0.5 s with the AOT file, 110 ms with the
native NIF. The calls into one library run one at a time.

`from_tree` of a tree with a depth of 20,000: 51 ms with the AOT file and
the two patches of fine, 14.7 s with the native NIF of the hex package
0.1.13. All the tests of lazy_html (and of the bridge) take 3.5 s with
the AOT file.

## Rust (rustler)

rustler does not compile for `wasm32-wasip1` yet. A small change to rustler
makes a rustler NIF work (R1 of [`UPSTREAM.md`](UPSTREAM.md)). There is a
patch for each of two versions:
[`patches/rustler/0.39.0`](../patches/rustler/0.39.0/0001-wasm32.patch) and
[`patches/rustler/0.38.0`](../patches/rustler/0.38.0/0001-wasm32.patch).
Apply it to a copy of the crate, and give this copy to Cargo as a `path` or
a `git` dependency. Then:

```sh
rustup target add wasm32-wasip1
cargo build --release --target wasm32-wasip1
cp target/wasm32-wasip1/release/my_nif.wasm priv/native/libmy_nif.wasm
```

The name is the name that the package gives to `load_nif/2`, with `.wasm`.

A package of `rustler_precompiled` can publish this build too. Add
`wasm32-wasip1` to the `targets` of the package, and publish the archive
with the name that `rustler_precompiled` expects
(`libNAME-vVERSION-nif-2.15-wasm32-wasip1.so.tar.gz`, with the `.wasm` file
as `libNAME-vVERSION-nif-2.15-wasm32-wasip1.so`). `beam.com DIR -o FILE` and
`--target wasm32` then get it for the edge, and check its checksum. The
native program uses the build of its platform. With `--target wasm32`, a
package with no such build gets a warning.

- **Panics.** A panic in WebAssembly is a trap: it stops the call with
  `error:{wasm_trap, Message}`. rustler cannot make an exception of it.
- **Threads.** `std::thread::spawn` fails, so a library that waits for an
  answer of Elixir in a thread does not work. Give the work to Elixir as
  the result of the call, as the example below does.

### An example: lol_html

[`tests/programs/lol_html_check`](../tests/programs/lol_html_check) has the
HTML rewriter of Cloudflare, `lol_html`, with handlers in Elixir. `lol_html`
calls a handler while it parses, and a NIF cannot wait for Elixir. So the
NIF gives its output in parts: an element that a selector finds is an event
before the bytes of its start tag, and its end is an event before the bytes
of its end tag. `LolHtmlCheck.Rewriter` runs the handlers between the parts,
and a handler can call other processes. No thread is necessary, and the same
code runs natively and at the edge.

CI builds the crate for Linux and for WebAssembly, and runs the program
natively and in the runtime of the edge. The library has 0.5 MB. For a page
of 100 KB with 2,000 links, each with a call of the handler, the program
needs about 20 ms natively and about 110 ms at the edge (Node.js).

## What a NIF library in WebAssembly can do

`beam.com` gives the module 170 `enif_*` functions: the terms (numbers,
atoms, strings, binaries, tuples, lists, maps and their iterators),
`enif_inspect_binary` and `enif_make_new_binary`, resources with
destructors and down callbacks, the monitors, `enif_alloc_env` and
`enif_send`, the pids and ports, exceptions, `enif_schedule_nif`, the
dirty NIF flags, the time functions, `enif_term_to_binary` and
`enif_binary_to_term`, `enif_snprintf` (with `%T`), the I/O queues
(`enif_ioq_*`) and `enif_inspect_iovec`.

The limits:

- **One call at a time.** The calls into one library run one after the
  other: a WebAssembly module has one stack. Two libraries run at the
  same time. A long call (for example a dirty NIF) makes the other
  calls into the same library wait, also on a normal scheduler.
- **Memory.** The memory of a module grows with no copy on Linux,
  macOS, FreeBSD and NetBSD (it has its maximum size in virtual memory,
  4 GB). On Windows and OpenBSD, the memory has room for twice its pages:
  a growth past that room copies the memory once, and the next growths
  copy nothing until the room is full again. There, the memory of a
  module takes up to twice its size.
- **No threads.** `enif_thread_create` fails. The mutexes, the
  condition variables and the read-write locks do nothing, because the
  calls run one at a time.
- **Not supported:** `enif_select` (it fails: the module has no file
  descriptors of the host), `enif_dynamic_resource_call`, and the
  options of `enif_set_option` (it fails). The module can import an
  unsupported function; a call to one of them stops the call with an
  exception.
- **Output.** `enif_fprintf` writes to the standard error of the VM,
  whatever its `FILE`. `%Lf` (a `long double`, 128 bits in wasm32)
  gives `?`.
- **Copies in I/O queues.** `enif_ioq_enq_binary`, `enif_ioq_enqv` and
  `enif_inspect_iovec` copy the bytes into the memory of the module.
- **No upgrade.** `load_nif/2` of new code, while the old code of the
  module has the library, fails with `upgrade`. `beam.com` then frees
  the module that it loaded for that call, as for any `load_nif/2` that
  ERTS refuses before the `load` callback.
- **Files.** The module can open files, as a native NIF can: WASI gets
  `/`, and the module starts in the work directory of the VM. The
  sandbox of `beam.com` ([`SANDBOX.md`](SANDBOX.md)) limits these files
  too. A later change of the work directory of the VM does not change
  the work directory of the module. When the system does not open `/`
  for WASI, the module runs with no files (`BEAM_COM_NIF_DEBUG` tells).
- **Copies.** `enif_inspect_binary` copies the binary into the memory of
  the module.
- **Errors.** A trap of the module (for example an access out of its
  memory) raises `error:{wasm_trap, Message}` in the calling process.
  The module stays loaded.
- **Checks.** ERTS checks some conditions of the `enif_*` functions only
  in a debug build. A native NIF that breaks one can give Erlang memory
  of the VM, or stop the VM. `beam.com` checks them for a module, and a
  bad call is a trap (`error:{wasm_trap, Message}`):
  - A term in a new term (a tuple, a list, a map, a sub-binary, the
    reason of an exception, a message of a message environment), and
    the result of a NIF, is of the same environment, or immediate (an
    atom, a small integer, a local pid). `enif_make_copy` copies a term
    into an other environment. The parts of a term (of `enif_get_tuple`,
    `enif_get_list_cell`, a map) are of the environment of the term.
  - The result of an exception (`enif_make_badarg`, for example of
    `enif_make_double` of a NaN) is no term. In a new term, the new term
    is the same result, so the call raises the exception, as in ERTS.
  - `enif_make_sub_binary` gets a binary or a bitstring, and a range in
    its whole bytes. An `ErlNifPid` holds a local pid or `undefined`, and
    an `ErlNifPort` a local port.
  - A resource needs a reference for `enif_keep_resource`,
    `enif_make_resource` and the monitors: a reference of the module
    (`enif_alloc_resource`, `enif_keep_resource`), or a term of the
    resource in an open environment (for example of
    `enif_get_resource`). `enif_release_resource` releases only a
    reference of the module. The destructor of a resource cannot keep
    it. `enif_alloc_resource` fails in the `load` callback, where ERTS
    has not completed the new types.
  - `enif_is_current_process_alive`, `enif_consume_timeslice` and
    `enif_schedule_nif` need the environment of a NIF call, and
    `enif_whereis_pid` and `enif_whereis_port` on a dirty scheduler too.
  - A map iterator ends with the environment of its map.
  - Each function of the module that `beam.com` calls (a NIF, `load`,
    `unload`, a destructor, a down callback, the function of
    `enif_schedule_nif`) has the type of its C declaration: `i32`
    parameters (one for each argument) and at most one `i32` result.
    For an other type, the call traps with `indirect call type
    mismatch`.

  On a dirty scheduler, `enif_port_command` to a closed port gives 0
  (ERTS 29.1.1 stops there, O26 in [`UPSTREAM.md`](UPSTREAM.md)).
- **At the edge.** See the next section.

## At the edge

The WebAssembly runtime of the edge part of `app.com` (Cloudflare
Workers, Deno, Node.js, a web page) loads the same `.wasm` file. ERTS itself runs in
WebAssembly there, and the engine of the host (V8) compiles and runs the
module, at about the speed of an AOT file (see "Speed"). The edge runs
no code of a CPU, so it leaves out the native files of each priv
directory: the AOT files, the native NIF objects, each `.so`, `.dylib`
and `.dll`, and the builds of the platforms of a precompiled NIF
(`beam_com-PLATFORM`). `native_file/1` of `beam_com_wasm` and
`native()` of `app.com.js` have the rule. A package with only a native
NIF (vix, rusty_csv, ex_pdfium) has no NIF at the edge. lazy_html has
one: `beam.com` gives it ("C++ (lazy_html)", above). A package with C
code has one too: `beam.com` compiles it ("C code at the edge", above). A
package of `rustler_precompiled` has one when it publishes a build for
`wasm32-wasip1` ("Rust (rustler)", above).

- **Workers.** A Worker cannot compile WebAssembly at run time. So
  `beam.com --nif-modules app.com .` writes each NIF library of the
  release next to the entry (`nifs/`, and `nifs.js`), and Wrangler
  compiles them. The entry gives them to `serve(app)` of the npm
  package:

  ```js
  import app from './app.com' with { type: 'bytes' };
  import nifs from './nifs.js';
  import { serve } from 'beam.com';

  const beam = serve(app, { nifs });
  ```

  Deno, Node.js and a web page compile the files at run time, and need
  no `nifs.js`.
- **Calls.** A call into the library costs about 3.5 µs, and each
  `enif_*` function that the module calls about 0.3 µs: each call runs
  on its own JSPI stack. A trap stops only that call, with
  `error:{wasm_trap, Message}`.
- **No files.** WASI has no directories there: the standard output and
  error, the clocks and random bytes work. Other functions of WASI fail
  or stop the call with an exception.
- **Snapshots.** A snapshot of a VM (`docs/WORKERS.md`) also holds the
  memory of each NIF library in WebAssembly, and the table slots of its
  functions. The restore makes each library again from its file, with
  the same memory, before the threads of ERTS start.
- The loader adds about 95 KB to `beam.wasm` (26 KB with gzip).

`tests/wasm_diff_test.exs` runs `nif_check` in the runtime, also with
the compiled module of a Worker, and after a snapshot and its restore.

## Debug

- `BEAM_COM_NIF_DEBUG=1`: `beam.com` writes the file that it loads, the
  error of an AOT file that did not load, and the `enif_*` functions
  that the module imports but `beam.com` does not give.
- `BEAM_COM_NIF_AOT=0`: `beam.com` does not use the AOT files.
- `BEAM_COM_NIF_MAP=FILE`: the loader of native NIF objects adds a line
  to FILE for each function of an object that it loads: the address,
  the size, and the name. A sampler or a debugger that does not know the
  object finds the names of its addresses in this file.

## The test

[`tests/programs/native_nif_check`](../tests/programs/native_nif_check)
is an application with a native NIF of two C files, its objects in
`priv/`, and `build.sh`, which makes them. Its checks: the terms,
binaries, maps, resources with destructors, monitors, a thread of
`enif_thread_create` that sends messages, dirty NIFs, `enif_schedule_nif`,
exceptions, the libc, a constructor, 32 processes at the same time, a
load by an other module, a broken object, an object that needs a missing
function, and an upgrade of the module. Its thread-local data
(`native_nif_check_tls.c` and `.S`) has each TLS model of C and Rust: the
first call on each scheduler, each dirty scheduler, and a new thread
checks the initial values. Its C++ part (`native_nif_check_cxx.cpp`)
checks the exceptions, `dynamic_cast`, the containers, a function-local
static, and the destructor of a `thread_local` object. `tests/run.sh` builds it and runs
it on each system. `tests/cosmo/nif_load_check.c` (in `step_test` of
`scripts/steps.sh`) checks the loader with no ERTS: the relocations of
both CPUs, the errors, and 3,000 broken objects. On aarch64, it fills
the memory near the program. It checks a module below the program, the
range of a `PREL32` to the program, and a module of the large code
model far from it.

[`tests/programs/store_nif_check`](../tests/programs/store_nif_check)
loads the NIFs of the store as native NIF objects: vix, rusty_csv and
ex_pdfium. The job Parts of CI (`custom-build-parts.yml`) builds each
part that the store does not have yet, from the commit of the run, and
`scripts/store_nifs.sh` makes their objects (`store_nifs.tar.gz`). So a
pull request that changes a part has its objects checked before the
merge. `tests/run.sh` and `tests/run.ps1` put them in `priv/` and run the
program on each system. For vix, it encodes
and decodes JPEG, PNG, WebP, AVIF and GIF, loads an SVG, resizes, and
makes a thumbnail. For ex_pdfium, it makes, saves, opens, reads and
renders a PDF document. For rusty_csv, it parses with the threads of
rayon. Each NIF also runs in eight processes at the same time. Then the
tests assemble the same program with `scripts/assemble.erl`: the program
with no objects, and the six objects as new files. That program must
give the same results. Last, they assemble a `beam.com` with the six
objects and the NIF files of tailwind.com as its NIF files, and it
builds and runs `tests/programs/vix_check`, `rusty_csv_check` and
`ex_pdfium_check` (the packages from hex.pm), and `tailwind_check` (the
git dep tailwind.com of the tag of `scripts/file_nifs.sh`, a Mix
release that builds CSS with the NIF at its start). Before, `nif_needs.com` checks the objects
of the CPU of the system.

[`tests/programs/nif_check`](../tests/programs/nif_check) is an
application with a NIF in C (`c_src/nif_check.c`, and
`c_src/nif_check_mv.c` for a function with four results), its `.wasm`
and AOT files in `priv/`, and `build.sh`, which makes them. `tests/run.sh`
builds it with `-o` and runs its checks on each system, with the AOT
file and with the interpreter. The checks also make each bad call of
"Checks" above, call functions of other types, and make 20 `load_nif/2`
calls that ERTS refuses: on Linux, the address space of the VM must not
grow by their modules.

## How it works

- `c_src/cosmo/beam_com_nif.c`: the loader of native NIF objects. It
  checks the ELF object, maps its sections near the program (the code of
  `cosmocc` uses addresses of 32 bits; on aarch64 also below the
  program, or anywhere for an object of the large code model), does
  the relocations of x86_64
  and aarch64, adds a stub for a call that is too far, gives each FDE of
  `.eh_frame` to libunwind, and runs the constructors. Thread-local
  data: the comment "Thread-local data" in the file. On macOS arm64 it
  writes the code in `MAP_JIT` memory. `beam_com_nif_hook()` (from
  `main()` of `beam_com.c`) puts it before the loader of WebAssembly in
  the hook `erts_wasm_nif_open`.
- `c_src/cosmo/beam_com_nif_syms.c`: the symbols that an object can use,
  the `enif_*` functions of `erl_nif_api_funcs.h`, the list of
  `beam_com_nif_libc.h`, and libc++abi (`beam_com_nif_cxx.h`, made by
  `scripts/nif_cxx_names.sh` for the version of cosmocc).
- `patches/otp/0003-wasm-nif.patch`: `erts_load_nif` calls the hook
  `erts_wasm_nif_open` before it opens a dynamic library, and the hook
  `erts_wasm_nif_close` with an entry of the first hook that it refuses
  before the `load` callback. The headers of `--nif-include` (`erl_nif.h`
  for `__wasm__`) are from the same patch.
- `patches/wamr/0003-indirect-func-type.patch`: the type of the function
  of an element of the table of a module, so that the bridge checks the
  type of each function that it calls through the table.
- `c_src/wasm/nif_wasm.c`: the hook loads the module in WAMR, reads the
  `ErlNifEntry` of the module, and gives ERTS an entry with a native
  function for each NIF. Each `enif_*` import changes the 32-bit
  handles of the module into terms, and back. The comment at the start
  of the file gives the rules.
- The WebAssembly runtime: `wasm/erts/build.sh` applies the same patch,
  and links the same file with `c_src/wasm/nif_wasm_host.c` in place of
  WAMR (the step `nif_edge` of `scripts/steps.sh`). That file gives the
  functions of WAMR on the engine of the host
  (`c_src/wasm/nif_wasm_host.js`): the module imports each `enif_*`
  function as an export of ERTS, the bridge reads and writes the memory
  of the module through copies, and each call into the module runs on
  its own JSPI stack. The comment at the start of
  `nif_wasm_host.c` gives the rules.
