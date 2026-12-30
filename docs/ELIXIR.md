# Elixir, its tools, and Phoenix

`beam.com` has Elixir 1.20.5. It builds Elixir programs, and it is
also an Elixir installation in one file: `mix`, `iex`, `elixir`,
`elixirc` and `escript`.

## Elixir programs

Elixir is compiled with the Erlang/OTP 29.2.1 of `beam.com`, and its beam
files have no debug information: 2.8 MB in the zip, with the docs for
`h/1` in `iex`. So `beam.com INPUT -o OUTPUT` compiles Elixir code
without an Elixir installation:

```sh
beam.com hello.ex -o hello.com         # one file; a module exports main/1
beam.com my_project -o my_project.com  # a Mix project (mix.exs)
beam.com hello.ex -- Alice             # or run it
```

- **One file** (`.ex` or `.exs`): the modules of the file, and the one
  that exports `main/1` runs; it gets the arguments as binaries (as
  `System.argv/0`). An exception is printed in the format of Elixir, and
  the status is 127.
- **A Mix project**: `mix.exs` is read with Mix, in the `:prod`
  environment (the Mix tool is not used): `:app`, `:version`, `:deps`,
  `:elixirc_paths` (`lib`) and `:erlc_paths` (`src`) of `project/0`,
  and `:mod`, `:extra_applications`, `:applications`, `:env` and
  `:registered` of `application/0`. The Erlang files are compiled
  first, then the Elixir files. `config/config.exs` becomes the
  `sys.config` of the release (with `Config.Reader`, env `:prod`).
- **Deps** are Hex packages of hex.pm, in Erlang (rebar3, make) or in
  Elixir (Mix), as for rebar3 projects (see "Hex packages" in
  [`PROGRAMS.md`](PROGRAMS.md)), with `mix.lock` (in the
  format of Mix) in place of `rebar.lock`. Deps `only: :dev` or
  `:test` and `optional: true` are left out; `runtime: false` deps are
  compiled, but they are not in the applications of the program.
- A program gets only the Elixir applications that it uses: `elixir`,
  with `compiler` (which Elixir needs at run time), makes a program
  1.9 MB larger than the same program in Erlang, and its start about
  40 ms slower ([`BENCHMARKS.md`](BENCHMARKS.md)).
- **A Mix project that needs Mix**: for a project with
  `config/runtime.exs`, a dep that is not a Hex package (`git:`,
  `github:`, `path:`), a dep of a Hex organization or of another Hex
  repository (`organization:`, `repo:`, or such an entry in `mix.lock`),
  `:compilers` in `project/0`, or the alias `assets.deploy`, the
  builder does not compile the project itself.
  Mix gets the deps, compiles the project, runs `assets.deploy`, and
  makes a release. Then the builder makes the file from that release.
  A new Phoenix app has all four. See "Phoenix in one file" below.
- The builder of a plain Mix project does not consolidate the
  protocols. The protocols work, but their dispatch is slower. A release
  of Mix consolidates them.
- **Not supported:** umbrella projects.

[`examples/greeter_ex`](../examples/greeter_ex) is a Mix project with jason
(a Hex package in Elixir) and `config/config.exs`;
[`tests/programs/elixir_check.ex`](../tests/programs/elixir_check.ex) is a
one-file program. CI builds and runs both on each platform.

## The tools: `mix`, `iex`, `elixir`, `elixirc` and `escript`

`beam.com` is also an Elixir installation in one file. Give the file
the name of a tool, and it is that tool. The names `mix.com`, `iex.com`,
`elixir.com` and `elixirc.com` are the same file as `beam.com`:

```sh
cp beam.com mix.com                 # or a link: ln beam.com mix.com
./mix.com new hello && cd hello
../mix.com test
../iex.com -S mix                   # iex.com: another copy or link
../elixir.com -e 'IO.puts(1 + 2)'
../elixirc.com lib/hello.ex -o ebin
```

The name can also be without `.com` (`mix`), or with `.exe` on Windows
(`mix.exe`). The tool can also be the first argument of `beam.com`:
`beam.com mix test`, `beam.com iex -S mix`.

- They run as the scripts of Elixir run them (`-s elixir start_cli`,
  `+iex`, `+elixirc`), with the applications of the zip: `elixir`,
  `eex`, `ex_unit`, `iex`, `logger` and `mix`, with their docs (`h/1` in
  `iex`). `iex -S mix` and `elixir -S mix` use the `mix` script of the
  zip.
- `escript FILE` runs an escript, as the `escript` program of OTP, with
  the flags of its `%%!` line. Escripts from `mix escript.build` run
  with it.
- Packages: `mix local.hex` installs Hex, and `mix deps.get` then
  fetches from hex.pm. For Erlang packages, `mix local.rebar` installs
  rebar3, which Mix runs as an escript. When no `escript` is in `PATH`,
  the tools put the program `escript` of the cache of beam.com
  (`~/.cache/beam.com/bin/tools-HASH/path`) at the start of `PATH`. HASH
  is the hash of the path of the file: each `beam.com` has its own
  programs in the cache, so two versions can run at the same time. On NetBSD, `sh`
  stops at the first NUL byte of an APE file. There, this program is a
  script that starts `beam.com` with the APE loader (`/usr/bin/ape` or
  `~/.ape-1.10`, see [`PLATFORMS.md`](PLATFORMS.md)).
  `beam.com INPUT -o OUTPUT` does not need Hex or rebar3.
- A custom build can have Hex and rebar3 in the file, so `mix deps.get`
  needs no `mix local.hex` or `mix local.rebar`. Open an issue with the
  form
  [A custom build of beam.com](https://github.com/sntran/BEAM.com/issues/new?template=custom_build.yml),
  and CI builds the file for you (see [`BUILDING.md`](BUILDING.md)).
- `ELIXIR_ERL_OPTIONS` and `ERL_FLAGS` give flags to the VM.
- To build an Elixir project into one file, use `beam.com INPUT -o OUTPUT` (see
  "Elixir programs" above), not a Mix task.
- `mix release` works with `include_erts: false`. Give its directory to
  `beam.com DIR -o app.com`, or add it to a copy of `beam.com` (see "Add your
  release" in [`PROGRAMS.md`](PROGRAMS.md)). With `include_erts: true`
  (the default), it stops: it copies ERTS from the disk, and there is
  none.
- **Not supported:** the options of
  the Elixir scripts that change the `erl` command (`--erl`, `--sname`,
  `--name`, `--cookie`, `--pipe-to`; give the flags of `erl` in
  `ELIXIR_ERL_OPTIONS` instead, for example `-sname dev`).

### Make your own tools

You make the tool files yourself from `beam.com`, and only the tools
that you need. A tool file is `beam.com` under the name of the tool, so
a copy, a hard link or a symbolic link is enough:

```sh
# Only mix and iex, in ~/bin:
cp beam.com ~/bin/mix.com
ln ~/bin/mix.com ~/bin/iex.com      # a hard link: no second copy on disk

# All the tools, as with an installation (Linux, macOS and the BSDs):
for tool in mix iex elixir elixirc escript; do ln -s beam.com ~/bin/$tool; done
mix test
```

On Windows, copy `beam.com` to `mix.exe`, `iex.exe`, `elixir.exe` or
`elixirc.exe`, or make hard links with `mklink /H mix.exe beam.com`.

## Phoenix from source

With the tools, a Phoenix project runs from its source, as with an
Elixir installation, but without Erlang, Elixir or a C compiler on the
computer. This includes SQLite and `phx.gen.auth`:

```sh
mix.com local.hex --force
mix.com archive.install hex phx_new
mix.com phx.new hello --database sqlite3
cd hello
mix.com deps.get
mix.com phx.gen.auth Accounts User users
mix.com deps.get
mix.com ecto.migrate             # or ecto.setup
iex.com -S mix phx.server        # http://localhost:4000
```

- `beam.com` has the OTP applications that a new Phoenix app needs
  beyond Elixir: `xmerl` (for `swoosh`) and `runtime_tools`. It also
  has `tools`, for `mix test --cover`.
- The NIFs of `exqlite` 0.43.0 (for `ecto_sqlite3`), `bcrypt_elixir`
  4.0.0 (for `phx.gen.auth`) and `argon2_elixir` 5.0.0 (for
  `phx.gen.auth --hashing-lib argon2`) are linked into `beam.com`, as
  static NIFs (see "SQLite" in [`LIBRARIES.md`](LIBRARIES.md)). The packages from hex.pm work unchanged: ERTS finds a
  static NIF by the name of its module, before it opens the file in
  `priv`, so the NIF files are not needed.
- These packages compile with `elixir_make`, which runs `make`. The
  tools set `MAKE` (when you did not set it) to a program `make` in the
  cache of BEAM.com (`bin/tools-HASH`): a link to the file (on macOS, a
  script that runs it).
  This `make` does nothing for `exqlite`, `bcrypt_elixir` and
  `argon2_elixir`, and runs
  the `make` of `PATH` for other packages with C code (an error when
  there is none). The tools also set `EXQLITE_USE_SYSTEM=1`, so that
  `exqlite` uses the SQLite of `beam.com` and does not download a
  compiled NIF.
- The version of these packages must be the version of their NIF in
  `beam.com` ("Linked NIFs" in `beam.com --version`): `beam.com` always
  uses its NIF. A package with native NIF objects in the zip of
  `beam.com` ("NIF files", docs/NIFS.md) gets them in its priv directory. With another version, `mix compile` stops with an error
  that tells what to put in the deps of `mix.exs` (for example
  `{:exqlite, "0.43.0"}`). `bcrypt_elixir` 3.3.2 and `argon2_elixir`
  4.1.3 have the same NIF code as 4.0.0 and 5.0.0, so `beam.com` also
  accepts them: `phx.gen.auth` of Phoenix 1.8 asks for
  `{:bcrypt_elixir, "~> 3.0"}` and `{:argon2_elixir, "~> 4.0"}`.
- The esbuild and tailwind watchers download their programs and run
  them as ports, as they do with Elixir. CI does not test the watchers
  on Windows.
- Live reload works without `inotify-tools`: the tools set
  `FILESYSTEM_FSINOTIFY_EXECUTABLE_FILE` (read by `file_system`) to the
  file watcher of the file (see "The file watcher"), on Linux and the
  BSDs. On macOS, they set `FILESYSTEM_FSMAC_EXECUTABLE_FILE`, so that
  `file_system` does not compile its own watcher (which needs the
  command line tools of Xcode).
- PostgreSQL (`--database postgres`, the default) uses Postgrex, which
  is Elixir only. `beam.com` compiles the C code of a package itself, with
  `port_specs` (jiffy) or a `Makefile` (brotli) ("C code of a project" in
  [`NIFS.md`](NIFS.md)). A package with C++ code needs a precompiled NIF,
  or `make` and a compiler.
- These packages also compile on Windows: `beam.com` gives `elixir_make`
  its own `make`. CI does not test a database there.

CI runs these steps on Linux: `phx.new --database sqlite3`,
`phx.gen.auth`, `deps.get`, `ecto.migrate`, an account with a password
(bcrypt) through `mix run`, and `iex.com -S mix phx.server`, which must
serve the start page and make a new account (a POST of the registration
form). With the network, the check of the tools also compiles `exqlite`,
`bcrypt_elixir` and `argon2_elixir` in a small project (on each platform
but Windows), checks that no NIF file was built or downloaded, and uses
esqlite and exqlite in one VM.

## Phoenix in one file

`beam.com DIR -o FILE` makes one file from a Phoenix app. Run no Mix
task first:

```sh
mix.com phx.new hello            # or an app of your own
cd hello
beam.com . -o hello.com
PHX_SERVER=true SECRET_KEY_BASE=... DATABASE_URL=... ./hello.com
```

A project with `config/runtime.exs`, a dep that is not a Hex package,
a dep of a Hex organization or of another Hex repository, `:compilers`
in `project/0`, or the alias `assets.deploy` needs Mix itself. Mix uses
your Hex client and your keys of Hex for a private package. A new Phoenix app has all four. For such a project, the builder
writes one line with the reasons. Then a child `beam.com` runs Mix, in
the directory of the project and with your environment:

1. `loadconfig` and `deps.get`. Mix gets the git deps (for example
   `heroicons` and `daisyui`) with the `git` program, with your keys of
   SSH and your proxy, or with the git client of `beam.com` (below). It
   installs rebar3 when a dep needs it.
2. `compile`, with the compilers of `mix.exs` (the colocated hooks of
   Phoenix LiveView).
3. `assets.deploy`, when `mix.exs` has this alias: tailwind, esbuild
   and `phx.digest`. Tailwind and esbuild get their programs over the
   network, the first time.
4. `release`, with `include_erts: false` and a temporary directory.
   `mix.exs` does not change: the child adds these two options to each
   release with `Mix.Project.in_project/4`, and the other options of
   the release stay. A release consolidates the protocols and keeps
   `config/runtime.exs`, which the program reads at each start.

The builder then makes the file from the release, as for
`beam.com _build/prod/rel/NAME -o FILE`, and removes the temporary
directory.

- The environment is `MIX_ENV`, or `prod` when it is not set.
- Mix writes `deps/`, `_build/`, `mix.lock` and the digested files of
  `priv/static` in the project, as `mix release` does. A second build
  uses them again, so it is faster.
- When the project has a dep and no Hex is loaded, the child installs
  Hex, as `mix local.hex` does (in `MIX_HOME`). A git dep, a path dep,
  and a dep only for `:dev` can need Hex too, because `deps.get` gets
  the deps of each environment. A custom build with Hex in its
  zip needs no installation.
- The child reads no standard input. A question of Mix gets the answer
  "no", so the build stops and does not wait.
- The builder prints the output of Mix as it comes. A byte that is not
  UTF-8 (for example of a code page of Windows) prints as U+FFFD.
- When the build stops (an error, or the end of the builder), the child
  stops too, because its standard input ends. The builder then removes
  the temporary directory of the release.
- `--tool mix-release` makes the release with Mix for each Mix project.
  `--tool mix` keeps the builder of a plain Mix project, also for a
  project with `config/runtime.exs`.
- A release of Mix has its own applications and no `main/1`. Thus only
  the builder of a plain Mix project reads `--main`, `-a` and
  `escript: [main_module: M]`. The release reads `--extract-priv` too
  (see "priv files as real files" in [`PROGRAMS.md`](PROGRAMS.md)).
  With one of them,
  a project whose only reasons are `config/runtime.exs` and
  `:compilers` gets the builder of a plain Mix project, with a warning:
  the program runs `M.main/1`, and it does not read
  `config/runtime.exs`. With another reason, the build stops with an
  error.
- The builder checks the base file and the directory of the output
  before the Mix steps. After an error of Mix, it removes the temporary
  directory of the release.
- New code for a program that runs (see "New code in a running
  program" in [`PROGRAMS.md`](PROGRAMS.md)) works the same with a file
  of this build: `lib/hello-0.1.0/` has the code and `priv/static`.
- On Windows, the Mix steps run too: the spawn driver of `beam.com`
  starts the child `beam.com`, git and the other programs with
  `posix_spawn()` (C16 of [`UPSTREAM.md`](UPSTREAM.md)). CI builds and
  runs `tests/programs/runtime_check` and a new Phoenix app there. A script with `#!` as a
  port program (for example `rebar3`) runs with the `escript` of
  `beam.com`, or with the `sh` in `PATH`. tailwind and esbuild get their
  programs for Windows. When the config gives no target and no path, the
  builder downloads `tailwindcss-windows-x64.exe` of the version of
  `config :tailwind` from the releases of tailwindcss, as the tailwind
  package does, to `_build/tailwind-windows-x64-VERSION.exe`, and sets
  the path of tailwind. With no version, or with a version in a profile,
  it sets the target `windows-x64.exe` in place of the path. The target
  is not sufficient in the native half on Windows on ARM64: tailwind 0.5
  also asks for the target of the system there, and it refuses the
  architecture `aarch64`. The builder also sets the
  path of `esbuild.exe` of the npm package `@esbuild/win32-x64` in
  `_build`, with the version of `config :esbuild`. For esbuild before
  0.16.0, the package is `esbuild-windows-64`. The builder does this only
  when `mix.exs` has the alias `assets.deploy` and the dep is in the
  environment of Mix.
- The check of `esbuild.exe` is the check of the esbuild package: the
  metadata of npm must have a valid signature of a key of npm over the
  name, the version and the SHA-512 of the tarball, and the tarball
  must have that SHA-512. The keys of npm are in `beam_com_mix.erl`.
  Thus you trust the keys of npm, and the registry that signs. The
  tarball has at most 64 MiB, and 128 MiB without compression. The
  program of tailwind has only the checks of the tailwind package (TLS).
- The programs of tailwind and esbuild stay in `_build`, not in the
  file. An app that runs a program while it serves, for example
  tailwind, can put the program in its `priv` and run it with
  `spawn_executable` and the path of `code:priv_dir/1`: the program
  runs from the zip (a memfd on Linux, else a copy in the cache), with
  no copy by hand. See "priv files as real files" in
  [`PROGRAMS.md`](PROGRAMS.md).
- The builder does not know a step other than `assets.deploy` that runs
  esbuild or tailwind, for example a compiler of `:compilers`. Such a
  step gets the programs for Linux on Windows: give the `path` or the
  `target` in the config.
- With no `git` program in `PATH`, the git client of `beam.com`
  (`beam_com_git`) gets each git dep of an `https` URL, also `github:`.
  It speaks version 2 of the git protocol over HTTPS, with your proxy,
  and with the user and the password of the URL. It gets the commit of
  `mix.lock` (or of `ref:`, `branch:` or `tag:`), with depth 1, and it
  computes the name of each object, so the files are the files of that
  commit. It refuses an object with the mark of a SHA-1 collision attack
  (see "Git deps" in [`PROGRAMS.md`](PROGRAMS.md)). It writes only the
  objects of that commit, and `sparse:` gives
  one directory of it. `ref:` is a commit with all its 40 hex digits,
  or the name of a tag or a branch: a shorter commit does not work with
  no `git` program. The lock entries are the entries of `git`, so
  `mix.lock` stays the same. `BEAM_COM_GIT=client` uses it also when
  `git` is in `PATH`.
- With no `git` program, the same client also gets each git dep of an
  SSH URL (`git@host:path`, `ssh://`), with the keys of `~/.ssh` and of
  the SSH agent: see "Git over SSH" in [`PROGRAMS.md`](PROGRAMS.md).
- A git dep of another URL (for example `git://`), and `submodules:
  true`, need the `git` program.
- `beam.com mix` (`mix deps.get`, `mix compile`, `mix test`, also
  `Mix.install/2` in `beam.com elixir`) uses the same client with the
  same rules: with no `git` program in `PATH`, or with
  `BEAM_COM_GIT=client`. The client reads a checkout of the `git`
  program, and `git` reads a checkout of the client.
- To deploy the file to a server, from the server itself or from CI, see
  [`DEPLOY.md`](DEPLOY.md).

CI builds the app of "Phoenix from source" this way on Linux. The git
client of `beam.com` gets its git deps. On Windows, CI builds a new app
with no database (`mix phx.new hello --no-ecto`). Each file must serve
the start page and its digested CSS.
[`tests/programs/runtime_check`](../tests/programs/runtime_check) is a
small Mix project with `config/runtime.exs` and no deps. CI builds and
runs it on each platform.

## The file watcher

The file has a file watcher with the command line and the output of
`inotifywait` (of inotify-tools), for the programs that use it, such as
`file_system` and so `phoenix_live_reload`:

```sh
beam.com inotifywait -m -r -e create -e modify -e delete --format '%w %e %f' lib
```

- On Linux it uses inotify. On the BSDs it compares the files (a move is
  then `DELETE` and `CREATE`): at once when kqueue sees a change in a
  watched directory or file, and every half second. When there are too
  many files for the descriptors (half of the open file limit, at most
  4096), the directories are watched first, and the interval finds the
  other changes. When kqueue fails, only the interval is used.
- On macOS, `file_system` uses `mac_listener` (with FSEvents) in place of
  `inotifywait`. The file is also `mac_listener`, with the same command
  line and output, and it compares the files as on the BSDs (with
  kqueue, and every `--latency` seconds, at most 5):
  `beam.com mac_listener --latency=0.5 -F /absolute/dir`.
- The tools of Elixir set `FILESYSTEM_FSINOTIFY_EXECUTABLE_FILE` to a link
  named `inotifywait` to the file (on macOS,
  `FILESYSTEM_FSMAC_EXECUTABLE_FILE` to a script `mac_listener` that runs
  the file), in the cache of BEAM.com (`BEAM_COM_CACHE`, else the user
  cache), unless you set it. On Linux, when the APE loader runs the file,
  `inotifywait` is a script that runs the file with that loader (for
  WSL2, see "One file, many programs" in [`INTERNALS.md`](INTERNALS.md)).
  There is no watcher for Windows
  yet.
- The options are those that `file_system` uses: `-m`, `-r`, `-q`, `-e`
  (`modify`, `close_write`, `moved_to`, `moved_from`, `create`,
  `delete`, `attrib`) and `--format` (`%w`, `%e`, `%f`).
- Symbolic links: as `inotifywait -r`, the watcher follows a watched
  directory that is a link, but no link below it. A link below it is an
  entry of its own (`issymlink` for `mac_listener`, as FSEvents). So the
  link `_build/dev/lib/APP/priv` of Mix gives the changes of `priv/` no
  second path, and a link to a parent directory cannot make a walk that
  does not end. The watcher goes into each directory (device and inode)
  one time, also through a bind mount. When two watched directories
  have a directory, its changes come one time, with the first one.
- A comparison of n files costs O(n): an index of the paths finds the
  entry of each file. With 20,000 files (a Phoenix project with its
  `deps` and `_build`), the comparison every half second uses about 10%
  of one CPU.

## Phoenix on Cloudflare Workers

A Phoenix release also runs on Cloudflare Workers, with LiveView, Ecto
SQLite and `phx.gen.auth`: see [`WORKERS.md`](WORKERS.md) and
[`examples/phoenix_demo`](../examples/phoenix_demo).
