# BEAM.com

Erlang/OTP 29 and Elixir 1.20 in one executable file. The same file runs
on Linux, macOS, Windows, FreeBSD, NetBSD and OpenBSD, on x86_64 and
aarch64.

`beam.com` is the Erlang runtime system (ERTS, with the JIT) as one
[Actually Portable Executable](https://justine.lol/ape.html), made with
[Cosmopolitan Libc](https://github.com/jart/cosmopolitan). The file is
also a zip file: the OTP applications, Elixir and your program are in
it, and they run from there. Nothing is installed, and nothing is
extracted.

With `beam.com` you can:

- **Run and build programs** with no Erlang or Elixir on the computer: a
  `.erl` or `.ex` file, or a rebar3 or Mix project with Hex packages.
  `beam.com INPUT -o OUTPUT` makes one executable that runs on all these
  systems.
- **Use Elixir and its tools** from one file: `mix.com`, `iex.com`,
  `elixir.com`. A Phoenix app with SQLite and `phx.gen.auth` runs from
  its source, with no C compiler.
- **Use NIFs** with no compiler: precompiled NIF libraries of Hex
  packages load on each system, and `beam.com` compiles the C code of
  your project itself, also to WebAssembly for the edge. For C++ code, it
  downloads a compiler one time
  ([`docs/NIFS.md`](docs/NIFS.md)).
- **Run the same file on Cloudflare Workers, Deno Deploy or a web page**:
  the `app.com` of `beam.com INPUT -o app.com` also runs there, with a
  second runtime: ERTS compiled to WebAssembly, in the npm package
  `beam.com`.

The file has the compiler, `crypto` and `ssl` (with OpenSSL), SQLite, and
a WebAssembly runtime (WAMR). It is about 50 MB.

## Live demos

These run from the WebAssembly runtime of `beam.com`, on the free plans:

- <https://phoenix.fifo.workers.dev> (Cloudflare Workers) and
  <https://phoenix.one.deno.net> (Deno Deploy): a Phoenix LiveView
  app with `phx.gen.auth`, Ecto SQLite, PubSub and Presence, from one
  build ([`examples/phoenix_demo`](examples/phoenix_demo)).
- <https://livebook.fifo.workers.dev> (Cloudflare Workers, an instance
  for each visitor) and <https://livebook.one.deno.net> (Deno Deploy):
  Livebook, with the notebooks of beam.com
  ([`wasm/livebook`](wasm/livebook)).
- <https://phx.fifo.workers.dev> (Cloudflare Workers, an instance for
  each visitor) and <https://sntran.github.io/BEAM.com/phx/> (in the
  page): `mix phx.new` and a Phoenix app, with nothing to install
  ([`examples/studio`](examples/studio)).
- <https://beam.one.deno.net> (Deno Deploy): the Erlang shell, with the
  VM on the server and a restricted shell for all the visitors
  ([`examples/worker`](examples/worker)).

## Download

```sh
curl -fLO https://github.com/sntran/BEAM.com/releases/latest/download/beam.com
sh ./beam.com --version
```

On Windows, save the file as `beam.exe`. Each release has `beam.com`
(with the JIT), `beam-emu.com` (the interpreter: a smaller file that
starts faster) and `SHA256SUMS`. The prerelease
[`edge`](https://github.com/sntran/BEAM.com/releases/tag/edge) has the
`beam.com` of the last merge to `main`.

To check where the file comes from, use the
[GitHub CLI](https://cli.github.com/): CI signs each `beam.com` of a
release and of `edge`.

```sh
gh attestation verify beam.com --repo sntran/BEAM.com
```

On NetBSD and OpenBSD, start the file with the APE loader
(`ape-x86_64.elf ./beam.com`): see [`docs/PLATFORMS.md`](docs/PLATFORMS.md).

### A custom build

Do you need more OTP applications (for example `mnesia` or `eldap`), Hex and
rebar3 in the file, or a file without Elixir, SQLite or WebAssembly? Open
an issue with the form
[A custom build of beam.com](https://github.com/sntran/BEAM.com/issues/new?template=custom_build.yml).
CI builds and tests the file with your choices, and puts it on the issue.
Without a GitHub account, use the form of
[mkfifo.com/beam.com](https://mkfifo.com/beam.com?form): it gives the
file in the browser, or sends its link to your email address. A script
gets the same file with one request, as
`curl -fo beam.com 'https://mkfifo.com/beam.com?apps=mnesia&nifs+=vix'`,
and `curl -fo beam.com https://mkfifo.com/beam.com` gives the default
build. You need no toolchain. See "A custom build" and "A build URL" in
[`docs/BUILDING.md`](docs/BUILDING.md).

## Quick start

Run a program, and make an executable of it:

```
$ sh ./beam.com examples/hashsum.erl -- abc
ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad  abc
$ sh ./beam.com examples/hashsum.erl -o hashsum.com
beam.com: wrote hashsum.com (25304313 bytes)
  release: hashsum 0.1.0
  applications: beam_com_script kernel stdlib crypto
  edge: 13 files (62171 bytes) for the WebAssembly runtime
$ sh ./hashsum.com abc
ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad  abc
```

The same for a project: an application directory, a rebar3 project, or a
Mix project. `beam.com` alone runs the project of the directory.

```sh
beam.com examples/hexweb -o hexweb.com          # rebar3, with cowboy and jsx from hex.pm
beam.com examples/greeter_ex -o greeter_ex.com  # Mix, with jason
beam.com hello.ex -- Alice                      # one Elixir file
```

`--env NAME=VALUE` and `--env-file[=FILE]` give the program its
variables at the build, as with Deno: natively and at the edge, the
environment of the run wins. See "The variables of the program" in
[`docs/PROGRAMS.md`](docs/PROGRAMS.md).

Use it as an Elixir installation. A copy or a link of the file with the
name of a tool is that tool:

```sh
ln -s beam.com mix.com && ln -s beam.com iex.com
./mix.com local.hex --force && ./mix.com archive.install hex phx_new --force
./mix.com phx.new hello --database sqlite3
cd hello && ../mix.com deps.get && ../mix.com ecto.migrate
../iex.com -S mix phx.server                     # http://localhost:4000
```

One file runs natively and in the WebAssembly runtime. Each executable of
`-o` also has its edge part, of 40 to 180 KB (`--no-edge` leaves it out,
and `--target wasm32 -o FILE.com` writes only the edge part, with no native
program).
A release directory of `mix release` is an input too:

```sh
beam.com _build/prod/rel/my_app -o my_app.com     # a Phoenix app
PHX_SERVER=true ./my_app.com                     # natively
```

The npm package `beam.com` runs the same file on Cloudflare Workers, on
Deno Deploy, in a web page and in Node.js. See [Deploy to the
edge](#deploy-to-the-edge).

## BEAM.com, now with tailwind.com

[tailwind.com](https://github.com/sntran/tailwind.com) is Tailwind CSS 4
in one executable file, made in the way of BEAM.com. One file of about
23 MB runs on the same systems and CPUs as `beam.com`, with no Node.js.
A Phoenix app can use it in two ways: as its dep, and as a NIF in
`beam.com`. Each way is a choice. The configuration of the app does not
change, so you can go back to the stock app at any time.

### The stock Phoenix app

The app of `mix phx.new` uses the Hex package `tailwind`, and it works
with `mix.com` as it does with Elixir. The line in `mix.exs` is, for
example (as in [`examples/phoenix_demo`](examples/phoenix_demo/mix.exs)):

```elixir
{:tailwind, "~> 0.5", runtime: Mix.env() == :dev},
```

The watcher of the endpoint and `mix assets.deploy` download the
official `tailwindcss` program of the version of `config :tailwind` into
`_build`, and run it as a port. Each system and CPU has its own program.
On Windows on ARM64, the Hex package refuses the CPU (`aarch64`) of the
native half of `beam.com`: see "Phoenix in one file" in
[`docs/ELIXIR.md`](docs/ELIXIR.md).

### tailwind.com in place of the Hex package

Change the source of the dep in `mix.exs`, and run `mix.com deps.get`:

```elixir
{:tailwind, github: "sntran/tailwind.com", tag: "v0.7.0", runtime: Mix.env() == :dev},
```

tailwind.com has the same application, the same module `Tailwind` and
the same tasks as the Hex package. The configuration, the watcher and
the aliases do not change. `mix.com` gets the dep with the `git`
program, or with its own git client when `PATH` has no `git`. You get:

- One file for each system and CPU. `mix tailwind.install`, the watcher
  and `assets.deploy` download the `tailwind.com` of the tag into the
  priv directory of the application `tailwind`.
- Each version of Tailwind CSS 4 in that file. The `version` of
  `config :tailwind` can be each 4.x version, for example the `"4.3.0"`
  of a new Phoenix 1.8.9 app.
- The same output as the official program, with the same bytes, for the
  app of `mix phx.new`. The file runs the JavaScript `@plugin`s of
  heroicons and daisyUI.
- `Tailwind.Formatter` for `mix format`. It sorts the classes of the
  templates, as the Prettier plugin of Tailwind CSS does.
- `--optimize` in the arguments of a profile, for CSS functions and
  mixins.
- CSS at run time with `Tailwind.run/2`. For this, remove
  `runtime: Mix.env() == :dev` from the line, so that the release has
  the application. In a program of `beam.com -o`, `tailwind.com` runs
  from the zip.

The usual Elixir works with the same `mix.exs`. See "Phoenix" in the
[README of tailwind.com](https://github.com/sntran/tailwind.com#phoenix).

### The NIF of tailwind.com

A `beam.com` can have the NIF files of tailwind.com. Then the compiler
of Tailwind CSS runs in the VM, as a NIF: no process, no download, and a
small build takes about a third of the time of a port. Get this
`beam.com` with one request, or with the option `tailwind` of the form
of [mkfifo.com/beam.com](https://mkfifo.com/beam.com?form):

```sh
curl -fo beam.com 'https://mkfifo.com/beam.com?nifs+=tailwind'
```

This URL needs no build. The answer is at once the `beam.com` of `edge`
with the NIF files of tailwind.com 0.7.0. It is not the `edge` file, so
`gh attestation verify` does not accept it.

The project does not change: it has the dep of tailwind.com above, with
the tag `v0.7.0`. After each compile, `beam.com mix` writes the NIF
files into `_build/ENV/lib/tailwind/priv`. Thus the watcher of
`mix phx.server`, `mix assets.deploy` and `mix release` use
the NIF. `mix.exs`, `mix.lock` and `deps/` do not change.

- With another tag of tailwind.com, or with the Hex package,
  `beam.com mix` writes no file. The dep runs its program, as before.
- With `config :tailwind, nif: false`, tailwind.com runs its program.
- The usual Mix and OTP do not load the objects of `beam.com`. On the
  same project, they run the program of tailwind.com.

See "The NIF files of beam.com" in [`docs/NIFS.md`](docs/NIFS.md).

### Back to the stock Phoenix app

The configuration, the watcher and the aliases are the same in each
way. To go back:

1. Put back the line of the Hex package in `mix.exs`, or restore
   `mix.exs` and `mix.lock` with git.
2. Run `mix.com deps.get`.

The Hex package reads no NIF file, and `beam.com mix` writes no file for
it. `mix.com deps.clean tailwind --build` removes the old files of
tailwind.com from `_build`. You can keep the `beam.com` with the NIF
files: it does not change a project without tailwind.com.

## Deploy to the edge

A project deploys its `app.com` to Cloudflare Workers and to Deno Deploy
at each git push, with four small files and the npm package `beam.com`.
The files do not change from one app to another:

| File | What |
|---|---|
| `package.json` | The dev dependencies `beam.com` and `wrangler`, the script `build` (it makes `app.com` with `npx beam.com`), and the script `deploy` (`wrangler deploy`). |
| `worker.js` | The entry, the same on both hosts. |
| `wrangler.jsonc` | The name of the Worker, the Data rule for `*.com`, and for a stateful app the Durable Object. |
| `deno.json` | The `deploy` key of Deno Deploy: `npm install`, `npm run build`, and the entrypoint `worker.js`. |

The entry:

```js
import app from './app.com' with { type: 'bytes' };
import { serve } from 'beam.com';
export { Beam } from 'beam.com';   // stateful only

const beam = serve(app);

export default {
  fetch(request, env, ctx) {
    return beam.fetch(request, env, ctx);
  },
};
```

With the Durable Object `Beam` and its binding, the app is stateful: one
VM serves all the requests, its timers run between requests, and its
SQLite storage keeps the database. With no binding, it is stateless:
each isolate runs its own VM. A Phoenix app needs no secret and no
variable: the VM makes `SECRET_KEY_BASE` one time and keeps it, and
`PHX_HOST` is the host of the first request.

Test on this computer:

```sh
npm install && npm run build
npx wrangler dev                 # Cloudflare Workers, in workerd
npx deno serve -A worker.js      # Deno
```

[`examples/phoenix_demo`](examples/phoenix_demo) (stateful) and
[`examples/worker`](examples/worker) (stateless) are such projects, with
one-click buttons for both hosts. Copy one to start. See "Deploy at each
git push" in [`docs/WORKERS.md`](docs/WORKERS.md).

The program does not change. Its HTTP server (Bandit or Cowboy) listens
with `gen_tcp`, and all of OTP is there. Outgoing HTTP goes through
`fetch()` of the host, and other TCP through `connect()`. Give the build
`--cacerts FILE` for HTTPS: the runtime has no root certificates of its
own.

A Worker makes a snapshot of its booted VM at its first boot, and the
next isolates restore it. For the shortest cold start, the build can
also make one, and a stateless Worker then restores its VM before the
first request: see "The snapshot of the build" in
[`docs/WORKERS.md`](docs/WORKERS.md).

## Publish on GitHub Pages

An Erlang or Elixir app can run in the browser of each visitor, at
`https://USER.github.io/REPO/`. The code of the app does not change, and
you need no Erlang, Elixir or Node.js on your computer. Add this file to
the repository of the app:

```yaml
# .github/workflows/pages.yml
name: Pages
on:
  push:
    branches: [main]
  workflow_dispatch:
permissions:
  contents: read
  pages: write
  id-token: write
jobs:
  pages:
    uses: sntran/BEAM.com/.github/workflows/pages-app.yml@v0.1.0
```

Then turn on Pages one time: Settings, Pages, Source "GitHub Actions". The
`GITHUB_TOKEN` cannot do this step. Until the release `v0.1.0`, use the
release candidate `@v0.1.0-rc.10` in place of `@v0.1.0`. With `@main`, the
workflow uses the `edge` build of `beam.com`.

The workflow ([`pages-app.yml`](.github/workflows/pages-app.yml)) builds
the app with `beam.com INPUT -o DIR --target wasm32`, and publishes the
static site `DIR/page`: the release (`release.bin`), the runtime, and the
page that runs them. A Mix project with Phoenix becomes a release first
(`mix.com release`). Its inputs:

| Input | Default | What |
|---|---|---|
| `path` | `.` | The directory of the app. |
| `beam-com` | the tag of the workflow, else `edge` | The version of `beam.com`. |
| `env` | none | The variables of the app: `NAME=VALUE` lines, as `--env` of `beam.com`. Each visitor can read them, so give no secret. |
| `deploy` | `true` | `false`: build the site, and do not publish it. |

The workflow that calls it must give `pages: write` and `id-token: write`,
also with `deploy: false`: else GitHub refuses the run when it starts.
When the workflow uses `edge` (a pin to a branch, such as `@main`), the
run shows a warning. A pin to a commit SHA uses the release of that
commit, and stops with an error when the commit has no release tag.
Before the build, the workflow checks the SHA-256 of `beam.com` and its
provenance (`gh attestation verify`). The check stops the build when
`build.yml` of BEAM.com did not make the file from the commit of the
release tag (or from `main`, for `edge`), or when the check cannot reach
GitHub or Sigstore. It needs no other permission.

The app needs an HTTP listener on `PORT` (4000 by default), and only the
NIFs of the WebAssembly runtime. The limits:

- Each browser has its own copy of the app. Two visitors do not share
  data.
- The data stays in the memory of the VM. 30 s after the last tab of the
  site closes, the data goes, and the next visit starts from the snapshot
  of the boot.
- No outgoing TCP: a connection of Erlang gets `econnrefused`.
- The first visit downloads `beam.wasm` and `release.bin`: for
  `examples/phoenix_demo`, 21 MB, or 12 MB with the compression of GitHub
  Pages.
- The browser needs JSPI: Chrome and Edge 137 or later, Firefox 153 or
  later, or Safari 27 or later.

Caution: all the project sites of one GitHub account share one origin
(`USER.github.io`), also the user site. A page of another site of the
same account can read the data of the app in the browser: its secret,
the snapshot of its VM, and its frame. Give an app with private data its
own custom domain (Settings, Pages, Custom domain).

See "A static site for any app" in [`docs/WORKERS.md`](docs/WORKERS.md).

## npm

This repository is also the npm package `beam.com`, of the same version
as `beam.com`:

```sh
npx beam.com app.erl -o app.com
npx beam.com mix phx.server
```

The package does not hold `beam.com` (about 41 MB). At the first run,
`npx beam.com` downloads `beam.com` of the same version from the GitHub
release, and checks its SHA-256 against the value that the package
holds. Then the file stays in the cache (`~/.cache/beam.com/npm/`). A
host that only uses the runtime never downloads it.

Each GitHub release from 0.1.0-rc.2 also holds the package, the same
file as on npm. npm installs it with no registry:

```sh
npm install https://github.com/sntran/BEAM.com/releases/download/v0.1.0-rc.10/beam.com-0.1.0-rc.10.tgz
```

- `BEAM_COM`: the path of a `beam.com` to use. Then nothing is
  downloaded.
- `BEAM_COM_DOWNLOAD`: the URL of a directory with the file `beam.com`,
  in place of the GitHub release.
- `BEAM_COM_CACHE`: the cache directory.

The package also has the WebAssembly runtime, for a native `app.com`.
In Node.js 25 or later (for JSPI):

```js
import { boot } from 'beam.com';

const vm = await boot('app.com', { env: { PORT: '4000' } });
const response = await vm.fetch(new Request('http://localhost/'));
```

The file must come from `beam.com` of the version of the package: a file
for another runtime is an error. `release(app)` gives the release of the
file, without a VM.

`import ... from 'beam.com'` gives the module of the runtime that
imports it (the conditions of `exports` in `package.json`):

| Runtime (condition) | What |
|---|---|
| Cloudflare Workers, with Wrangler (`workerd`) | `serve(app)`, the engine that serves the `app.com` of the project, and the Durable Object `Beam`. |
| Deno (`deno`) | `serve(app)`, with the same API: the same entry runs on both hosts. |
| Node.js (`node`) | `boot`, `release`, `appRelease` and `runtimeId`. |

The other modules of the package:

| Import | What |
|---|---|
| `beam.com/app.com` | The reader of an `app.com`, for any host: `appRelease(read, size, { runtime })`. `beam.com/app-com` is the same module, for the code of 0.1.0-rc.8 and before. |
| `beam.com/runtime-id` | The identity of this runtime, for `appRelease`. |
| `beam.com/worker` | The runtime (`worker.js` of Cloudflare Workers). |
| `beam.com/beam.wasm` | The VM: ERTS built for WebAssembly. |

The same `app.com` runs on Cloudflare Workers and Deno Deploy with
`serve(app)` (see [Deploy to the edge](#deploy-to-the-edge)), and in a
web page with `main.js` of the package.

The release job of CI makes the generated part of the package
(`runtime/`, with `scripts/npm.sh`) and publishes it with each tag `v*`.

## Documentation

The site <https://sntran.github.io/BEAM.com/> is Livebook in your
browser, with these pages as notebooks that run (see
[`docs/NOTEBOOKS.md`](docs/NOTEBOOKS.md)). The same pages are at
[`docs/`](https://sntran.github.io/BEAM.com/docs/) as static pages, and
the Erlang shell in your browser is at
[`repl/`](https://sntran.github.io/BEAM.com/repl/).

| File | What |
|---|---|
| [`docs/PROGRAMS.md`](docs/PROGRAMS.md) | Run and build programs: the inputs, Hex packages, command line programs, native files (`--target`), distributed Erlang, a release in the zip, debugging. |
| [`docs/ELIXIR.md`](docs/ELIXIR.md) | Elixir programs, the tools (`mix`, `iex`, `elixir`), Phoenix from source, Phoenix in one file, the file watcher. |
| [`docs/DEPLOY.md`](docs/DEPLOY.md) | Deploy a Phoenix app to a Linux server: a build on the server or in CI, systemd, migrations, new code with no restart, and what needs a restart. |
| [`docs/WORKERS.md`](docs/WORKERS.md) | Cloudflare Workers, Deno Deploy and web pages: `app.com` with the npm package, Durable Objects, Ecto SQLite, HTTP through `fetch()`, snapshots, tenants, static sites (`--target wasm32`), and limits. |
| [`docs/NOTEBOOKS.md`](docs/NOTEBOOKS.md) | The documentation as notebooks that run in your browser: a tour of beam.com, the WebAssembly VM, the anatomy of the file, WebAssembly programs, hosts and storage, networking, and building programs. |
| [`docs/LIBRARIES.md`](docs/LIBRARIES.md) | Crypto and TLS, SQLite, and WebAssembly in Erlang code. |
| [`docs/SANDBOX.md`](docs/SANDBOX.md) | `--allow-read`, `--allow-write`, `--allow-net`, `--allow-run`: a program that gives up what it does not need. |
| [`docs/PLATFORMS.md`](docs/PLATFORMS.md) | The status of each system, and the known limits. |
| [`docs/INTERNALS.md`](docs/INTERNALS.md) | How one file runs everywhere, and the changes to OTP. |
| [`docs/JIT.md`](docs/JIT.md), [`docs/BENCHMARKS.md`](docs/BENCHMARKS.md) | The JIT in one file for two CPUs, and what each part costs. |
| [`docs/BUILDING.md`](docs/BUILDING.md), [`docs/TESTING.md`](docs/TESTING.md) | Build BEAM.com, a custom build, CI and the tests. |
| [`docs/UPSTREAM.md`](docs/UPSTREAM.md) | The problems found in Cosmopolitan, OTP, Emscripten and other projects, with reproducers and fixes. |
| [`docs/ROADMAP.md`](docs/ROADMAP.md) | What comes next. |

## Examples

| Example | What it shows |
|---|---|
| [`examples/hashsum.erl`](examples/hashsum.erl) | A program in one `.erl` file. |
| [`examples/greeter`](examples/greeter) | An application with a supervisor, as a rebar3 release in the zip of `beam.com`. |
| [`examples/hexweb`](examples/hexweb) | A web server with Hex packages (cowboy, jsx). |
| [`examples/greeter_ex`](examples/greeter_ex) | A Mix project with a Hex package in Elixir. |
| [`examples/toolbox`](examples/toolbox) | A command line program: its entry, `priv` files, and a second VM from its own file. |
| [`examples/counter`](examples/counter) | Distributed Erlang: a remote shell into a running program. |
| [`examples/worker`](examples/worker) | The Erlang shell (`shell` of stdlib) on the web, with Cowboy: natively, on Workers, on Deno, and in a web page ([`pages.sh`](examples/worker/pages.sh)). |
| [`examples/notes`](examples/notes) | Ecto SQLite on a computer, and on Workers with D1 or a Durable Object. |
| [`examples/phoenix_demo`](examples/phoenix_demo) | Phoenix LiveView with `phx.gen.auth` in a Durable Object. |

## Platforms

| System | Status |
|---|---|
| Linux x86_64 and aarch64, WSL2 | ✅ |
| macOS arm64 and x86_64 | ✅ |
| Windows x86_64, and Windows 11 on ARM64 (native code) | ✅ |
| FreeBSD, NetBSD, OpenBSD 7.3 | ✅ |
| OpenBSD 7.4 and later | ❌ (not supported by Cosmopolitan) |

CI runs the tests on each system. See
[`docs/PLATFORMS.md`](docs/PLATFORMS.md) for the details and the known
limits. The main limits: a package with a NIF needs a precompiled NIF
library, because `beam.com` has no compiler of C or Rust (see
[`docs/NIFS.md`](docs/NIFS.md)), and Hex packages are the only
dependencies of a build (no git dependencies).

## Contributing

See [`CONTRIBUTING.md`](CONTRIBUTING.md). Report a security problem in
private: see [`SECURITY.md`](SECURITY.md).

## License

BEAM.com is licensed under the [Apache License 2.0](LICENSE). The file
`beam.com` contains Erlang/OTP, Elixir, Cosmopolitan Libc, OpenSSL,
SQLite, WAMR and other software, under their own licenses:
[`NOTICE`](NOTICE) names them, and the license texts are in
[`licenses/`](licenses) and in the zip of each file.
