defmodule BeamComMixTest do
  @moduledoc """
  The tests of `:beam_com_mix`: when a Mix project needs Mix itself, and
  the release that a child beam.com makes with Mix.

  The module is not async: the tests read mix.exs with Mix, and they
  change the environment of Mix (see BeamComElixirTest).
  """
  use ExUnit.Case, async: false

  import ExUnit.CaptureIO

  @moduletag :tmp_dir

  setup %{tmp_dir: dir} do
    env = Mix.env()
    project = Mix.Project.get()
    file = Mix.Project.project_file()

    on_exit(fn ->
      Mix.env(env)
      if project && Mix.Project.get() != project, do: Mix.Project.push(project, file)
    end)

    %{dir: String.to_charlist(dir)}
  end

  describe "reasons" do
    test "a project of Hex deps and no config/runtime.exs needs no Mix", %{dir: dir} do
      config = [app: :a, deps: [{:jason, "~> 1.4"}, {:credo, git: "x", only: :dev}]]
      assert [] == :beam_com_mix.reasons(dir, config)
    end

    test "config/runtime.exs, deps that are not Hex packages, compilers, assets.deploy",
         %{dir: dir} do
      write(:filename.join(dir, ~c"config"), ~c"runtime.exs", "import Config\n")

      config = [
        app: :a,
        compilers: [:phoenix_live_view],
        aliases: ["assets.deploy": ["tailwind a --minify"], setup: ["deps.get"]],
        deps: [
          {:phoenix, "~> 1.8"},
          {:heroicons, github: "tailwindlabs/heroicons", app: false, compile: false},
          {:local, path: "../local"},
          {:tool, git: "https://example.com/tool.git", only: [:dev, :prod]},
          {:dev_only, git: "https://example.com/dev.git", only: :dev}
        ]
      ]

      assert [:runtime_exs, {:deps, [:heroicons, :local, :tool]}, :compilers, :"assets.deploy"] ==
               :beam_com_mix.reasons(dir, config)
    end

    test "deps of an organization or of another Hex repository", %{dir: dir} do
      config = [
        app: :a,
        deps: [
          {:jason, "~> 1.4", repo: "hexpm"},
          {:priv, "~> 1.0", organization: "acme"},
          {:mine, "~> 1.0", repo: "my_repo"},
          {:dev_priv, "~> 1.0", organization: "acme", only: :dev}
        ]
      ]

      assert [{:repo, [:mine, :priv]}] == :beam_com_mix.reasons(dir, config)

      # The lock: a package of an organization that a dep needs. A lock
      # entry of a dep only for :dev is not a reason.
      write(dir, ~c"mix.lock", """
      %{
        "dep_of_priv": {:hex, :dep_of_priv, "1.0.0", "aa", [:mix], [], "hexpm:acme", "bb"},
        "dev_priv": {:hex, :dev_priv, "1.0.0", "aa", [:mix], [], "hexpm:acme", "bb"},
        "jason": {:hex, :jason, "1.4.4", "aa", [:mix], [], "hexpm", "bb"},
        "old": {:hex, :old, "1.0.0", "aa"},
        "credo": {:git, "https://example.com/credo.git", "abc", []},
      }
      """)

      deps = [{:jason, "~> 1.4"}, {:dev_priv, "~> 1.0", organization: "acme", only: :dev}]
      assert [{:repo, [:dep_of_priv]}] == :beam_com_mix.reasons(dir, app: :a, deps: deps)

      write(dir, ~c"mix.lock", "%{")
      assert [] == :beam_com_mix.reasons(dir, app: :a, deps: [{:jason, "~> 1.4"}])
    end

    test "a dep that is only an atom is not a dep of Mix", %{dir: dir} do
      assert [{:deps, [:g]}] == :beam_com_mix.reasons(dir, deps: [:jason, {:g, git: "x"}])
      assert [] == :beam_com_mix.reasons(dir, deps: [:jason, {"s", "~> 1.0"}])
    end

    test "reasons/1 reads mix.exs", %{dir: dir} do
      write(
        dir,
        ~c"mix.exs",
        "defmodule R.MixProject do\n  use Mix.Project\n" <>
          "  def project, do: [app: :r, version: \"0.1.0\", deps: [{:d, git: \"x\"}]]\nend\n"
      )

      assert [{:deps, [:d]}] == :beam_com_mix.reasons(dir)
    end
  end

  test "hex_deps and has_alias" do
    assert :beam_com_mix.hex_deps(deps: [{:jason, "~> 1.4"}])
    assert :beam_com_mix.hex_deps(deps: [{:jason, ">= 0.0.0", hex: :jason}])
    # A git dep, and a dep only for :test: deps.get gets them, and they
    # can need Hex.
    assert :beam_com_mix.hex_deps(deps: [{:a, git: "x"}])
    assert :beam_com_mix.hex_deps(deps: [{:b, "~> 1.0", only: :test}])
    refute :beam_com_mix.hex_deps(deps: [])
    refute :beam_com_mix.hex_deps([])
    assert :beam_com_mix.has_alias([aliases: ["assets.deploy": []]], :"assets.deploy")
    refute :beam_com_mix.has_alias([aliases: [setup: []]], :"assets.deploy")
    refute :beam_com_mix.has_alias([], :"assets.deploy")
  end

  test "asset_tools: tailwind and esbuild of mix.exs with no target and no path" do
    deps = [:phoenix, :tailwind, :esbuild]

    version = fn
      :esbuild, :version -> "0.25.4"
      _app, _key -> :undefined
    end

    assert [:tailwind, :esbuild] == :beam_com_mix.asset_tools(version, deps)
    assert [] == :beam_com_mix.asset_tools(version, [:phoenix])
    assert [:tailwind] == :beam_com_mix.asset_tools(fn _app, _key -> :undefined end, deps)

    assert [:esbuild] ==
             :beam_com_mix.asset_tools(
               fn
                 :tailwind, :target -> "windows-x64.exe"
                 app, key -> version.(app, key)
               end,
               deps
             )

    assert [] ==
             :beam_com_mix.asset_tools(
               fn
                 _app, :path -> "/p"
                 app, key -> version.(app, key)
               end,
               deps
             )
  end

  test "tailwind_version: the version of the config, with no version of a profile" do
    assert {:ok, ~c"4.1.12"} == :beam_com_mix.tailwind_version(version: "4.1.12")

    assert {:ok, ~c"4.1.12"} ==
             :beam_com_mix.tailwind_version(version: "4.1.12", hello: [args: ["--minify"]])

    assert :none == :beam_com_mix.tailwind_version([])
    assert :none == :beam_com_mix.tailwind_version(version: "")
    assert :none == :beam_com_mix.tailwind_version(version: :latest)
    # A version that is not safe in a URL and in a file name.
    assert :none == :beam_com_mix.tailwind_version(version: "4.1/../x")
    assert :none == :beam_com_mix.tailwind_version(version: "4.1 x")
    # One path is for one version.
    assert :none ==
             :beam_com_mix.tailwind_version(version: "4.1.12", hello: [version: "3.4.0"])
  end

  describe "tailwind_exe" do
    setup %{dir: dir} do
      %{out: Path.join(dir, "_build") |> String.to_charlist()}
    end

    test "the program of the release, and the file again", c do
      parent = self()

      http = fn :get, url, [], :none, max ->
        send(parent, {:get, url, max})
        "MZ tailwind"
      end

      path = :beam_com_mix.tailwind_exe(~c"4.1.12", c.out, http)
      assert path == Path.join(c.out, "tailwind-windows-x64-4.1.12.exe") |> String.to_charlist()
      assert "MZ tailwind" == File.read!(path)
      assert {:ok, %File.Stat{mode: mode}} = File.stat(path)
      assert Bitwise.band(mode, 0o777) == 0o755

      assert_received {:get,
                       ~c"https://github.com/tailwindlabs/tailwindcss/releases/download/v4.1.12/tailwindcss-windows-x64.exe",
                       536_870_912}

      assert path ==
               :beam_com_mix.tailwind_exe(~c"4.1.12", c.out, fn _, _, _, _, _ -> flunk() end)

      refute File.exists?(path ++ ~c".new")
    end

    test "a file that is not a program of Windows", c do
      http = fn :get, _url, [], :none, _max -> "<html>" end

      assert {:error, ~c"~ts: not a program of Windows", [_url]} =
               catch_throw(:beam_com_mix.tailwind_exe(~c"4.1.12", c.out, http))

      refute File.exists?(Path.join(c.out, "tailwind-windows-x64-4.1.12.exe"))
    end
  end

  describe "esbuild_exe" do
    # A package of npm as the registry gives it: the metadata of the
    # version, with the integrity and a signature over "ID:INTEGRITY",
    # and the tarball. The key is a new key of the test.
    setup %{dir: dir} do
      key = :public_key.generate_key({:namedCurve, :secp256r1})
      {:ECPrivateKey, _, _, params, point, _} = key
      tgz = npm_tarball(dir, [{~c"package/esbuild.exe", "MZ exe"}])

      %{
        key: key,
        tgz: tgz,
        limits: %{keys: %{"SHA256:test" => {{:ECPoint, point}, params}}, unpacked: 1_000_000},
        out: Path.join(dir, "_build") |> String.to_charlist()
      }
    end

    test "esbuild.exe of a signed package, and the file again", c do
      http = npm_http(npm_meta(c, "@esbuild/win32-x64", "0.25.4"), c.tgz)
      path = :beam_com_mix.esbuild_exe(~c"0.25.4", c.out, http, c.limits)
      assert path == Path.join(c.out, "esbuild-win32-x64-0.25.4.exe") |> String.to_charlist()
      assert "MZ exe" == File.read!(path)
      assert {:ok, %File.Stat{mode: mode}} = File.stat(path)
      assert Bitwise.band(mode, 0o777) == 0o755
      assert_received {:get, ~c"https://registry.npmjs.org/@esbuild/win32-x64/0.25.4", 1_048_576}

      assert_received {:get,
                       ~c"https://registry.npmjs.org/@esbuild/win32-x64/-/win32-x64-0.25.4.tgz",
                       67_108_864}

      assert path == :beam_com_mix.esbuild_exe(~c"0.25.4", c.out, fn _, _, _, _, _ -> flunk() end)
      refute File.exists?(path ++ ~c".new")
    end

    test "esbuild before 0.16.0: the package esbuild-windows-64", c do
      http = npm_http(npm_meta(c, "esbuild-windows-64", "0.15.18"), c.tgz)
      path = :beam_com_mix.esbuild_exe(~c"0.15.18", c.out, http, c.limits)
      assert "MZ exe" == File.read!(path)
      assert_received {:get, ~c"https://registry.npmjs.org/esbuild-windows-64/0.15.18", _}
    end

    test "a signature that is not valid, or of no known key", c do
      meta = npm_meta(c, "@esbuild/win32-x64", "0.25.4")
      [sig] = meta["dist"]["signatures"]
      other = Base.encode64(:public_key.sign("another text", :sha256, c.key))

      for {sigs, text} <- [
            {[%{sig | "sig" => other}], ~c"~ts: the signature of npm is not valid"},
            {[%{sig | "sig" => "not base64!"}], ~c"~ts: the signature of npm is not valid"},
            {[%{sig | "keyid" => "SHA256:other"}], ~c"~ts: no signature of a known key of npm"},
            {[], ~c"~ts: no signature of a known key of npm"}
          ] do
        meta = put_in(meta, ["dist", "signatures"], sigs)

        assert {:error, ^text, [_]} =
                 catch_throw(
                   :beam_com_mix.esbuild_exe(~c"0.25.4", c.out, npm_http(meta, c.tgz), c.limits)
                 )
      end

      # The real metadata of @esbuild/win32-x64 0.25.4 on npm, with the
      # real keys of npm.
      id = "@esbuild/win32-x64@0.25.4"

      integrity =
        "sha512-nOT2vZNw6hJ+z43oP1SPea/G/6AbN6X+bGNhNuq8NtRHy4wsMhw765IKLNmnjek7GvjWBYQ8Q5VBoYTFg9y1UQ=="

      real = [
        %{
          "keyid" => "SHA256:DhQ8wR5APBvFHLF/+Tc+AYvPOdTpcIDqOhxsBHRwC7U",
          "sig" =>
            "MEUCIBu9dqofAKq4xtr/lFRugJQ+3P+RCP62/nhAjhpVaGLMAiEAzGnN+hQLvISnIANHqE37Mzwb1pkgu0iibSm4IkFJPyw="
        }
      ]

      keys = :beam_com_mix.npm_keys()
      assert 2 == map_size(keys)
      assert :ok == :beam_com_mix.verify_npm(~c"u", id <> ":" <> integrity, real, keys)

      assert {:error, ~c"~ts: the signature of npm is not valid", _} =
               catch_throw(:beam_com_mix.verify_npm(~c"u", id <> ":" <> "x", real, keys))
    end

    test "metadata of another package, or with no integrity", c do
      cases = [
        {npm_meta(c, "@esbuild/win32-x64", "0.25.3"), ~c"~ts: the metadata is for ~ts"},
        {%{"_id" => "x"},
         ~c"~ts: the metadata has no _id, integrity, signatures or https tarball"},
        {put_in(
           npm_meta(c, "@esbuild/win32-x64", "0.25.4"),
           ["dist", "tarball"],
           "http://x/t.tgz"
         ), ~c"~ts: the metadata has no _id, integrity, signatures or https tarball"},
        {npm_meta(c, "@esbuild/win32-x64", "0.25.4", "sha1-AAAA"),
         ~c"~ts: the integrity is not sha512: ~ts"},
        {npm_meta(c, "@esbuild/win32-x64", "0.25.4", "sha512-!"), ~c"~ts: a bad integrity: ~ts"}
      ]

      for {meta, text} <- cases do
        assert {:error, ^text, _} =
                 catch_throw(
                   :beam_com_mix.esbuild_exe(~c"0.25.4", c.out, npm_http(meta, c.tgz), c.limits)
                 )
      end

      assert {:error, ~c"~ts: the metadata is not JSON", _} =
               catch_throw(
                 :beam_com_mix.esbuild_exe(
                   ~c"0.25.4",
                   c.out,
                   fn _, _, _, _, _ -> "<html>" end,
                   c.limits
                 )
               )
    end

    test "a tarball that is not the signed one, not gzip, too large, or with no esbuild.exe",
         %{dir: dir} = c do
      meta = npm_meta(c, "@esbuild/win32-x64", "0.25.4")

      assert {:error, ~c"~ts: the SHA-512 of the tarball is not the signed integrity", _} =
               catch_throw(
                 :beam_com_mix.esbuild_exe(~c"0.25.4", c.out, npm_http(meta, "other"), c.limits)
               )

      tgzs = [
        {"not gzip", ~c"~ts: not a gzip file"},
        {npm_tarball(dir, [{~c"package/esbuild.exe", :binary.copy("x", 1_000_001)}]),
         ~c"~ts: the tarball has more than ~b bytes without compression"},
        {npm_tarball(dir, [{~c"package/README.md", "no exe"}]), ~c"~ts: no package/esbuild.exe"}
      ]

      for {tgz, text} <- tgzs do
        meta = npm_meta(c, "@esbuild/win32-x64", "0.25.4", npm_integrity(tgz))

        assert {:error, ^text, _} =
                 catch_throw(
                   :beam_com_mix.esbuild_exe(~c"0.25.4", c.out, npm_http(meta, tgz), c.limits)
                 )
      end

      refute File.exists?(c.out)
    end

    test "a failed write", %{dir: dir} = c do
      out = write(dir, ~c"file", "")
      http = npm_http(npm_meta(c, "@esbuild/win32-x64", "0.25.4"), c.tgz)

      dir = :filename.join(out, ~c"_build")

      assert {:error, ~c"~ts: ~ts", [^dir, ~c"not a directory"]} =
               catch_throw(
                 :beam_com_mix.esbuild_exe(
                   ~c"0.25.4",
                   dir,
                   http,
                   c.limits
                 )
               )
    end
  end

  test "windows_assets: only for the step assets.deploy and the deps of the environment" do
    no_http = [deps: [{:esbuild, "~> 0.10"}, {:tailwind, "~> 0.3", only: :test}]]
    on_exit(fn -> Application.delete_env(:tailwind, :target, persistent: true) end)
    assert :ok == :beam_com_mix.windows_assets({:unix, :windows}, no_http)
    assert :undefined == :application.get_env(:tailwind, :target)

    config = [
      aliases: ["assets.deploy": ["tailwind a"]],
      deps: [{:esbuild, "~> 0.10", only: :dev}, {:tailwind, "~> 0.3", only: :test}]
    ]

    assert :ok == :beam_com_mix.windows_assets({:unix, :linux}, config)
    assert :undefined == :application.get_env(:tailwind, :target)

    assert capture_io(fn -> :ok = :beam_com_mix.windows_assets({:unix, :windows}, config) end) ==
             "beam.com: tailwind for Windows (target windows-x64.exe)\n"

    assert {:ok, "windows-x64.exe"} == :application.get_env(:tailwind, :target)
  end

  test "steps: the order of the Mix steps" do
    parent = self()
    run = fn task, args -> send(parent, {:step, task, args}) end
    hex = fn -> send(parent, {:step, ~c"hex", []}) end
    assets = fn -> send(parent, {:step, ~c"assets", []}) end
    nif_files = fn -> send(parent, {:step, ~c"nif_files", []}) end
    config = [deps: [{:jason, "~> 1.4"}], aliases: ["assets.deploy": []]]
    :beam_com_mix.steps(config, run, hex, assets, nif_files)

    assert [
             {~c"loadconfig", []},
             {~c"hex", []},
             {~c"deps.get", []},
             {~c"assets", []},
             {~c"compile", []},
             {~c"nif_files", []},
             {~c"assets.deploy", []},
             {~c"release", [~c"--overwrite", ~c"--quiet"]}
           ] == received_steps()

    :beam_com_mix.steps([], run, hex, assets, nif_files)

    assert [
             {~c"loadconfig", []},
             {~c"deps.get", []},
             {~c"assets", []},
             {~c"compile", []},
             {~c"nif_files", []},
             {~c"release", [~c"--overwrite", ~c"--quiet"]}
           ] == received_steps()
  end

  # The NIF files of beam.com go into priv of a dep of their source and
  # version (beam_com_make:match_nifs/2): the source of a dep comes from
  # its lock entry.
  describe "the NIF files of beam.com in the deps" do
    setup %{dir: dir} do
      priv = Path.join(dir, "beam_com_priv")
      build = Path.join(dir, "_build/prod")

      put = fn name, source, files ->
        d = Path.join([priv, "nifs", name])
        File.mkdir_p!(d)
        if source, do: File.write!(Path.join(d, "SOURCE"), source)

        for {f, data} <- files do
          File.mkdir_p!(Path.dirname(Path.join(d, f)))
          File.write!(Path.join(d, f), data)
        end
      end

      # tailwind.com at a commit (its version is not checked), and vix of
      # hex.pm.
      put.(
        "tailwind-0.2.0",
        "git https://github.com/sntran/tailwind.com commit=c0be553\n",
        [
          {"native/libtailwind_nif.x86_64.o", "x86_64"},
          {"native/libtailwind_nif.aarch64.o", "aarch64"}
        ]
      )

      put.("vix-0.42.0", nil, [{"vix.x86_64.o", "vix"}])

      app = fn name, vsn ->
        ebin = Path.join(build, "lib/#{name}/ebin")
        File.mkdir_p!(ebin)

        File.write!(
          Path.join(ebin, "#{name}.app"),
          :io_lib.format(~c"~p.~n", [{:application, name, [vsn: vsn]}])
        )
      end

      %{priv: String.to_charlist(priv), build: String.to_charlist(build), app: app}
    end

    test "deps/2: the version of the build and the source of the lock", ctx do
      ctx.app.(:tailwind, ~c"0.2.0")
      ctx.app.(:vix, ~c"0.42.0")
      ctx.app.(:mine, ~c"1.0.0")
      ctx.app.(:private, ~c"2.0.0")
      ctx.app.(:old, ~c"0.1.0")
      # A directory with no .app file of its name is not a dep.
      File.mkdir_p!(Path.join(ctx.build, "lib/empty/ebin"))

      lock = %{
        tailwind:
          {:git, "https://github.com/sntran/tailwind.com.git",
           "c0be5530906454fbd3ff5b9dca9af32fb87b24af", [branch: "main"]},
        vix: {:hex, :vix, "0.42.0", "inner", [:mix], [], "hexpm", "outer"},
        private: {:hex, :private, "2.0.0", "inner", [:mix], [], "acme", "outer"},
        old: {:hex, :old_name, "0.1.0", "inner"}
      }

      assert [
               {:mine, ~c"1.0.0", :other},
               {:old, ~c"0.1.0", {:hex, ~c"old_name"}},
               {:private, ~c"2.0.0", :other},
               {:tailwind, ~c"0.2.0",
                {:git, ~c"https://github.com/sntran/tailwind.com.git",
                 ~c"c0be5530906454fbd3ff5b9dca9af32fb87b24af", [branch: ~c"main"]}},
               {:vix, ~c"0.42.0", {:hex, ~c"vix"}}
             ] == :beam_com_mix.deps(ctx.build, lock)

      assert [] == :beam_com_mix.deps(~c"/nonexistent", lock)
    end

    test "write_nif_files/3: a dep of the source of the files gets them", ctx do
      ctx.app.(:tailwind, ~c"0.2.0")
      ctx.app.(:vix, ~c"0.41.0")

      deps = [
        {:tailwind, ~c"0.2.0",
         {:git, ~c"https://github.com/sntran/tailwind.com.git",
          ~c"c0be5530906454fbd3ff5b9dca9af32fb87b24af", [branch: ~c"main"]}},
        {:vix, ~c"0.41.0", {:hex, ~c"vix"}}
      ]

      out = capture_io(fn -> :ok = :beam_com_mix.write_nif_files(ctx.priv, deps, ctx.build) end)
      assert out =~ "beam.com: the NIF files of tailwind 0.2.0 (2) in its priv directory\n"

      assert out =~
               "beam.com: the NIF files of beam.com are for vix 0.42.0 (hex), and the " <>
                 "project has vix 0.41.0 (hex vix): no NIF files\n"

      target = Path.join(ctx.build, "lib/tailwind/priv/native")
      assert "x86_64" == File.read!(Path.join(target, "libtailwind_nif.x86_64.o"))
      assert "aarch64" == File.read!(Path.join(target, "libtailwind_nif.aarch64.o"))
      refute File.exists?(Path.join(ctx.build, "lib/tailwind/priv/SOURCE"))
      refute File.exists?(Path.join(ctx.build, "lib/vix/priv"))

      # A file with the same bytes stays (its time does not change), and a
      # file with other bytes gets the bytes of beam.com.
      File.touch!(Path.join(target, "libtailwind_nif.x86_64.o"), {{2000, 1, 1}, {0, 0, 0}})
      File.write!(Path.join(target, "libtailwind_nif.aarch64.o"), "old")
      out = capture_io(fn -> :ok = :beam_com_mix.write_nif_files(ctx.priv, deps, ctx.build) end)
      assert out == "beam.com: the NIF files of tailwind 0.2.0 (2) in its priv directory\n"
      assert {{2000, 1, 1}, _} = File.stat!(Path.join(target, "libtailwind_nif.x86_64.o")).mtime
      assert "aarch64" == File.read!(Path.join(target, "libtailwind_nif.aarch64.o"))

      # Each file has the bytes of beam.com: no line, as at each compile of
      # "beam.com mix" (compiled/0). The line of vix came once in this VM.
      assert "" ==
               capture_io(fn ->
                 :ok = :beam_com_mix.write_nif_files(ctx.priv, deps, ctx.build)
               end)
    end

    test "write_nif_files/3: no write through a symbolic link in the build path", ctx do
      ctx.app.(:tailwind, ~c"0.2.0")
      # Mix makes the priv directory of a dep a link to the priv directory
      # of its source: a write there changes the dep.
      source = Path.join(ctx.build, "../../deps/tailwind/priv")
      File.mkdir_p!(source)
      priv = Path.join(ctx.build, "lib/tailwind/priv")
      File.ln_s!(Path.expand(source), priv)

      deps = [
        {:tailwind, ~c"0.2.0",
         {:git, ~c"https://github.com/sntran/tailwind.com.git",
          ~c"c0be5530906454fbd3ff5b9dca9af32fb87b24af", []}}
      ]

      out = capture_io(fn -> :ok = :beam_com_mix.write_nif_files(ctx.priv, deps, ctx.build) end)

      assert out ==
               "beam.com: the priv directory of tailwind in #{ctx.build} has a symbolic " <>
                 "link: no NIF files (a write there changes the dep)\n"

      assert [] == File.ls!(source)

      # The same files behind the link (the hook of make wrote them): no
      # write and no line.
      File.mkdir_p!(Path.join(source, "native"))
      File.write!(Path.join(source, "native/libtailwind_nif.x86_64.o"), "x86_64")
      File.write!(Path.join(source, "native/libtailwind_nif.aarch64.o"), "aarch64")

      assert "" ==
               capture_io(fn ->
                 :ok = :beam_com_mix.write_nif_files(ctx.priv, deps, ctx.build)
               end)
    end

    test "compiled/4: the files for the project, not for a dep, and not with the value 0" do
      me = self()
      write = fn -> send(me, :write) end
      :ok = :beam_com_mix.compiled(false, ~c"/p/mix.exs", ~c"/p/deps", write)
      assert_received :write
      :ok = :beam_com_mix.compiled(~c"1", ~c"/p/mix.exs", ~c"/p/deps", write)
      assert_received :write
      :ok = :beam_com_mix.compiled(~c"0", ~c"/p/mix.exs", ~c"/p/deps", write)
      :ok = :beam_com_mix.compiled(false, ~c"/p/deps/tailwind/mix.exs", ~c"/p/deps", write)
      refute_received :write
    end

    test "rebar_config/2: no plugin pc for a package with a linked NIF" do
      config = [
        erl_opts: [:debug_info],
        plugins: [{:pc, ~c"~> 1.15"}, :pc, :other],
        port_env: [{~c"CFLAGS", ~c"-Os"}],
        port_specs: [{~c"priv/x.so", [~c"c_src/x.c"]}],
        provider_hooks: [
          pre: [{:compile, {:other, :compile}}],
          post: [{:compile, {:pc, :compile}}, {:clean, {:pc, :clean}}, {:compile, :other}]
        ],
        artifacts: [~c"priv/x.so", ~c"priv/x.dll", ~c"priv/data.bin"]
      ]

      key = {:beam_com_mix, :linked}
      old = :persistent_term.get(key, [])
      on_exit(fn -> :persistent_term.put(key, old) end)
      :persistent_term.put(key, [:esqlite])

      without_pc = [
        erl_opts: [:debug_info],
        plugins: [:other],
        provider_hooks: [
          pre: [{:compile, {:other, :compile}}],
          post: [{:compile, :other}]
        ],
        artifacts: [~c"priv/data.bin"]
      ]

      assert without_pc == :beam_com_mix.rebar_config(:esqlite, config)
      # beam.com compiles the C code of port_specs itself (beam_com_cc), for
      # a dep of the project. stream_data has no such file: a warning.
      assert config == :beam_com_mix.rebar_config(:other, config)

      assert capture_io(:stderr, fn ->
               assert without_pc == :beam_com_mix.rebar_config(:stream_data, config)
             end) =~ "the C code of stream_data is not compiled"

      # The same for a hook that runs make. The Makefile does not work, and
      # the make of the computer runs only when there is one.
      hooks = [
        pre_hooks: [
          {~c"linux", :compile, ~c"make -C c_src"},
          {~c"freebsd", :compile, ~c"gmake -C c_src"},
          {:compile, ~c"echo"}
        ],
        post_hooks: [{:clean, ~c"make clean"}, {:eunit, ~c"make test"}]
      ]

      path = System.get_env("PATH")

      on_exit(fn ->
        System.put_env("PATH", path)
        File.rm_rf!(Path.join(Mix.Project.build_path(), "beam_com_cc"))
      end)

      System.put_env("PATH", "/nowhere")

      assert capture_io(:stderr, fn ->
               assert [pre_hooks: [{:compile, ~c"echo"}], post_hooks: [{:eunit, ~c"make test"}]] ==
                        :beam_com_mix.rebar_config(:stream_data, hooks)
             end) =~ "the C code of stream_data is not compiled"

      # A program for a port stays the work of pc.
      port = Keyword.put(config, :port_specs, [{~c"priv/x", [~c"c_src/x.c"]}])
      assert port == :beam_com_mix.rebar_config(:other, port)
    end

    # The copy of the project has no other task: Mix starts in it again.
    test "compilers/1: a compiler that mix.exs defines", %{dir: dir} do
      root = Path.join(to_string(dir), "own_cc")
      File.mkdir_p!(Path.join(root, "c_src"))

      write = fn files ->
        for {name, text} <- files, do: File.write!(Path.join(root, name), text)
      end

      write.(%{
        "mix.exs" => """
        defmodule OwnCc.MixProject do
          use Mix.Project
          def project, do: [app: :own_cc, version: "1.0.0"]
        end

        defmodule Mix.Tasks.Compile.OwnCc do
          def run(_), do: {_, 0} = System.cmd("make", ["lib"], stderr_to_stdout: true)
        end
        """,
        "c_src/x.c" => "int x;"
      })

      lib = "lib: c_src/x.c\n\tmkdir -p priv\n\t$(CC) -shared -o priv/x.so $<\n"
      build = Path.join(root, "_build")
      old = for name <- ["MIX_BUILD_PATH", "BEAM_COM_CC"], do: {name, System.get_env(name)}
      on_exit(fn -> System.put_env(old) end)
      System.put_env("MIX_BUILD_PATH", build)

      # The result, the output and the errors.
      compilers = fn ->
        errors =
          capture_io(:stderr, fn ->
            output =
              capture_io(fn ->
                Mix.Project.in_project(:own_cc, root, fn _ ->
                  send(self(), {:compilers, :beam_com_mix.compilers([:own_cc, :elixir])})
                end)
              end)

            send(self(), {:output, output})
          end)

        assert_received {:compilers, result}
        assert_received {:output, output}
        {result, output, errors}
      end

      # No Makefile, then one that makes a NIF.
      assert {[:own_cc, :elixir], "", ""} == compilers.()
      write.(%{"Makefile" => lib})
      assert {[:elixir], output, ""} = compilers.()
      assert output =~ "beam.com: compiled the C code of own_cc: x."
      assert [_] = Path.wildcard(Path.join(build, "lib/own_cc/priv/x.*.so"))
      assert {[:elixir], "", ""} == compilers.()

      # A task that makes no NIF, and one with an error: Mix runs them.
      write.(%{"Makefile" => "lib: c_src/x.c\n\ttouch header.h\n"})
      assert {[:own_cc, :elixir], "", ""} == compilers.()
      write.(%{"Makefile" => lib, "c_src/x.c" => "#error no\n"})
      assert {[:own_cc, :elixir], "", errors} = compilers.()
      assert errors =~ "of own_cc, so its own compiler runs: "
      assert errors =~ "#error no"

      System.put_env("BEAM_COM_CC", "0")
      assert {[:own_cc, :elixir], "", ""} == compilers.()
    end

    test "dependency/2: a project file in the directory of the deps" do
      assert :beam_com_mix.dependency(~c"/p/deps/tailwind/mix.exs", ~c"/p/deps")
      assert :beam_com_mix.dependency(~c"/p/deps/a/b/mix.exs", ~c"/p/deps/")
      refute :beam_com_mix.dependency(~c"/p/mix.exs", ~c"/p/deps")
      refute :beam_com_mix.dependency(~c"/p/apps/web/mix.exs", ~c"/p/deps")
      # A directory whose name starts with the name of the deps.
      refute :beam_com_mix.dependency(~c"/p/deps2/x/mix.exs", ~c"/p/deps")
      refute :beam_com_mix.dependency(:undefined, ~c"/p/deps")
    end

    test "write_nif_files/3: the Hex package tailwind of the same version gets no files", ctx do
      ctx.app.(:tailwind, ~c"0.2.0")
      deps = [{:tailwind, ~c"0.2.0", {:hex, ~c"tailwind"}}]
      out = capture_io(fn -> :ok = :beam_com_mix.write_nif_files(ctx.priv, deps, ctx.build) end)

      assert out ==
               "beam.com: the NIF files of beam.com are for tailwind 0.2.0 (git " <>
                 "https://github.com/sntran/tailwind.com commit=c0be553), and the project " <>
                 "has tailwind 0.2.0 (hex tailwind): no NIF files\n"

      refute File.exists?(Path.join(ctx.build, "lib/tailwind/priv"))

      # Another commit of the repository, and a path dep.
      for source <- [
            {:git, ~c"https://github.com/sntran/tailwind.com", ~c"1234567890abcdef", []},
            :other
          ] do
        out =
          capture_io(fn ->
            :ok =
              :beam_com_mix.write_nif_files(ctx.priv, [{:tailwind, ~c"0.2.0", source}], ctx.build)
          end)

        assert out =~ "no NIF files\n"
        assert out =~ if(source == :other, do: "(not of hex.pm or git)", else: "1234567890ab)")
      end

      refute File.exists?(Path.join(ctx.build, "lib/tailwind/priv"))
    end
  end

  test "releases: include_erts false and a directory in Out, for each release" do
    assert [app: [include_erts: false, path: "/out/app"]] ==
             :beam_com_mix.releases(:app, [], ~c"/out")

    assert [
             one: [applications: [x: :permanent], include_erts: false, path: "/out/one"],
             two: [path: "/out/two", include_erts: false]
           ] ==
             :beam_com_mix.releases(
               :app,
               [one: [applications: [x: :permanent], include_erts: true], two: [path: "/p"]],
               ~c"/out"
             )
  end

  test "releases: a function of arity 0 as the options" do
    assert [app: fun] =
             :beam_com_mix.releases(:app, [app: fn -> [version: "1.0.0"] end], ~c"/out")

    assert [version: "1.0.0", include_erts: false, path: "/out/app"] == fun.()
  end

  test "child_env: MIX_ENV of the user, else prod" do
    base = [{~c"BEAM_COM_MIX_DIR", ~c"/d"}, {~c"BEAM_COM_MIX_OUT", ~c"/o"}]
    assert base ++ [{~c"MIX_ENV", ~c"prod"}] == :beam_com_mix.child_env(~c"/d", ~c"/o", false)
    assert base ++ [{~c"MIX_ENV", ~c"prod"}] == :beam_com_mix.child_env(~c"/d", ~c"/o", ~c"")
    assert base == :beam_com_mix.child_env(~c"/d", ~c"/o", ~c"staging")
  end

  test "cache_env: the child gets the absolute path of BEAM_COM_CACHE" do
    assert [] == :beam_com_mix.cache_env(false)
    assert [] == :beam_com_mix.cache_env(~c"")
    assert [{~c"BEAM_COM_CACHE", ~c"/a/cache"}] == :beam_com_mix.cache_env(~c"/a/cache")
    {:ok, cwd} = :file.get_cwd()

    assert [{~c"BEAM_COM_CACHE", :filename.join(cwd, ~c"bin/cache")}] ==
             :beam_com_mix.cache_env(~c"bin/cache")
  end

  test "no_input: the output goes to the leader, and each read gets eof" do
    {:ok, out} = StringIO.open("an answer that nobody reads\n")
    leader = :beam_com_mix.no_input(out)

    IO.write(leader, "a line\n")
    assert :eof == IO.gets(leader, "Shall I install Hex? [Yn] ")
    assert :eof == IO.read(leader, 3)
    assert :eof == :io.get_password(leader)
    assert :eof == :io.request(leader, {:get_until, :unicode, :prompt, :erl_scan, :tokens, [1]})
    assert :ok == :io.requests(leader, [{:put_chars, :unicode, "x"}, {:put_chars, :unicode, "y"}])
    assert :eof == :io.requests(leader, [{:get_line, :unicode, "?"}, {:put_chars, :unicode, "z"}])

    assert {"an answer that nobody reads\n", "a line\nShall I install Hex? [Yn] promptxy?"} ==
             StringIO.contents(out)
  end

  describe "the git client of beam.com at the start of Mix" do
    setup do
      scm = Mix.SCM.available()
      on_exit(fn -> Mix.State.put(:scm, scm) end)
      Mix.State.put(:scm, [Mix.SCM.Git, Mix.SCM.Path])
      :ok
    end

    test "git_client/2: with BEAM_COM_GIT=client, or with no git program" do
      assert :beam_com_mix.git_client(~c"client", ~c"/usr/bin/git")
      assert :beam_com_mix.git_client(~c"client", false)
      assert :beam_com_mix.git_client(false, false)
      assert :beam_com_mix.git_client(~c"", false)
      refute :beam_com_mix.git_client(false, ~c"/usr/bin/git")
      refute :beam_com_mix.git_client(~c"git", ~c"/usr/bin/git")
    end

    test "started/2: the client comes before Mix.SCM.Git, one time, and with no line" do
      assert "" == capture_io(fn -> :ok = :beam_com_mix.started(false, ~c"/usr/bin/git") end)
      assert [Mix.SCM.Git, Mix.SCM.Path] == Mix.SCM.available()

      assert "" == capture_io(fn -> :ok = :beam_com_mix.started(false, false) end)
      assert [:beam_com_git_scm, Mix.SCM.Git, Mix.SCM.Path] == Mix.SCM.available()
      # The child of the Mix build starts Mix (the hook), and then adds
      # the client again with its line.
      assert capture_io(fn -> :ok = :beam_com_mix.git_scm(false, false) end) =~
               "beam.com: no git program"

      assert [:beam_com_git_scm, Mix.SCM.Git, Mix.SCM.Path] == Mix.SCM.available()
      assert "" == capture_io(fn -> :ok = :beam_com_mix.git_scm(~c"client", ~c"/usr/bin/git") end)
      assert [:beam_com_git_scm, Mix.SCM.Git, Mix.SCM.Path] == Mix.SCM.available()
    end

    test "started/0: a git dep of an https URL goes to the client when Mix has it" do
      :ok = :beam_com_mix.started()
      opts = [git: "https://github.com/sntran/tailwind.com.git", tag: "v0.7.0", dest: "d"]

      if System.find_executable("git") && System.get_env("BEAM_COM_GIT") != "client" do
        assert [Mix.SCM.Git, Mix.SCM.Path] == Mix.SCM.available()
      else
        assert [:beam_com_git_scm | _] = Mix.SCM.available()
        assert :beam_com_git_scm.accepts_options(:tailwind, opts)
      end
    end
  end

  describe "the output and the errors of the child" do
    test "relay: a character in two parts, and bytes that are not UTF-8" do
      port = make_ref()
      send(self(), {port, {:data, <<0xE2, 0x94>>}})
      send(self(), {port, {:data, <<0x82, "caf", 0xE9, "\n", 0xE2>>}})
      send(self(), {port, {:exit_status, 3}})

      assert capture_io(fn -> send(self(), {:status, :beam_com_mix.relay(port)}) end) ==
               "\u2502caf\uFFFD\n\uFFFD"

      assert_received {:status, 3}
    end

    test "relay: the output of a port program, in parts of any size", %{dir: dir} do
      big = String.duplicate("\u2502", 30_000) <> "\n"
      file = write(dir, ~c"big.txt", big <> <<"caf", 0xE9, "\n">>)

      port =
        Port.open({:spawn_executable, ~c"/bin/cat"}, [:binary, :exit_status, args: [file]])

      assert capture_io(fn -> send(self(), {:status, :beam_com_mix.relay(port)}) end) ==
               big <> "caf\uFFFD\n"

      assert_received {:status, 0}
    end

    test "status: 0, or 1 with the message of the error" do
      assert 0 == :beam_com_mix.status(fn -> :ok end)

      assert capture_io(:stderr, fn ->
               assert 1 == :beam_com_mix.status(fn -> throw({:error, ~c"no ~ts", ["x"]}) end)
             end) == "beam.com: no x\n"

      assert capture_io(:stderr, fn ->
               assert 1 == :beam_com_mix.status(fn -> Mix.raise("a Mix error") end)
             end) == "beam.com: a Mix error\n"

      assert capture_io(:stderr, fn ->
               assert 1 == :beam_com_mix.status(fn -> raise ArgumentError, "bad" end)
             end) =~ "beam.com: ** (ArgumentError) bad"
    end

    test "watch_input: the end of the input stops the child" do
      {:ok, input} = StringIO.open("a line\nanother line\n")
      parent = self()

      :ok =
        :beam_com_mix.watch_input(input, fn ->
          send(parent, :halt)
          :ok
        end)

      assert_received :halt
      assert {"", ""} == StringIO.contents(input)
    end

    test "release: the packages with no NIF, from the child", %{dir: dir} do
      on_exit(fn -> :persistent_term.erase({:beam_com_build, :missing_nifs}) end)

      # In the child, missing_nif/1 writes the names into the file.
      code = """
      #!/bin/sh
      printf 'nif_a.\\nnif_b.\\n' > "$BEAM_COM_MISSING_NIFS"
      mkdir "$BEAM_COM_MIX_OUT/app"
      """

      exe = write(dir, ~c"exe.sh", code)
      :ok = :file.change_mode(exe, 0o755)
      out = :filename.join(dir, ~c"out")
      :ok = :file.make_dir(out)

      assert :filename.join(out, ~c"app") ==
               :beam_com_mix.release(dir, %{out: out, exe: exe})

      assert [:nif_a, :nif_b] == :beam_com_build.missing_nifs()
      assert ["exe.sh", "out"] == Enum.sort(File.ls!(dir))

      file = :filename.join(dir, ~c"names")
      System.put_env("BEAM_COM_MISSING_NIFS", to_string(file))
      on_exit(fn -> System.delete_env("BEAM_COM_MISSING_NIFS") end)
      for name <- [:nif_a, :"nif-c"], do: :beam_com_build.missing_nif(name)
      assert {:ok, [:nif_a, :"nif-c"]} == :file.consult(file)
      assert [:nif_a, :nif_b, :"nif-c"] == :beam_com_build.missing_nifs()
    end

    test "with_code_path/1: the code path of the start, for one call", %{dir: dir} do
      on_exit(fn -> :persistent_term.erase({:beam_com_mix, :code_path}) end)
      assert false == :beam_com_mix.with_code_path(fn -> dir in :code.get_path() end)
      :persistent_term.put({:beam_com_mix, :code_path}, [dir | :code.get_path()])
      assert true == :beam_com_mix.with_code_path(fn -> dir in :code.get_path() end)
      catch_throw(:beam_com_mix.with_code_path(fn -> throw(:no) end))
      refute dir in :code.get_path()
    end

    test "release: an error removes the directory of the release", %{dir: dir} do
      # A program in place of beam.com: it prints bytes that are not
      # UTF-8, and it makes no release.
      exe = write(dir, ~c"exe.sh", "#!/bin/sh\nprintf 'caf\\351\\n'\nexit 0\n")
      :ok = :file.change_mode(exe, 0o755)
      out = :filename.join(dir, ~c"out")
      :ok = :file.make_dir(out)

      {{:error, format, [^dir, ^out]}, output} =
        with_io(fn -> catch_throw(:beam_com_mix.release(dir, %{out: out, exe: exe})) end)

      assert format == ~c"~ts: Mix made no release in ~ts"
      assert output == "caf\uFFFD\n"
      refute File.exists?(out)

      exe = write(dir, ~c"exe.sh", "#!/bin/sh\nexit 7\n")
      :ok = :file.make_dir(out)

      assert {:error, _, [^dir, 7]} =
               catch_throw(:beam_com_mix.release(dir, %{out: out, exe: exe}))

      refute File.exists?(out)

      :ok = :file.make_dir(out)

      assert :enoent ==
               catch_error(
                 :beam_com_mix.release(dir, %{out: out, exe: :filename.join(dir, ~c"none")})
               )

      refute File.exists?(out)
    end
  end

  describe "the choice of the builder" do
    test "Mix makes the release only for a Mix project that needs it", %{dir: dir} do
      assert :none == :beam_com_build.mix_release(dir, ~c"out.com", %{})

      assert {:error, ~c"~ts: --tool mix-release needs a Mix project (mix.exs)", [^dir]} =
               catch_throw(:beam_com_build.mix_release(dir, ~c"out.com", %{tool: :mix_release}))

      write(
        dir,
        ~c"mix.exs",
        "defmodule C.MixProject do\n  use Mix.Project\n" <>
          "  def project, do: [app: :c, version: \"0.1.0\", deps: []]\nend\n"
      )

      assert :none == :beam_com_build.mix_release(dir, ~c"out.com", %{})
      write(:filename.join(dir, ~c"config"), ~c"runtime.exs", "import Config\n")
      assert :none == :beam_com_build.mix_release(dir, ~c"out.com", %{tool: :mix})
      assert :none == :beam_com_build.mix_release(dir, ~c"out.com", %{tool: :rebar})
      # A directory with rebar.config and mix.exs is a rebar3 project.
      write(dir, ~c"rebar.config", "{deps, []}.\n")
      assert :none == :beam_com_build.mix_release(dir, ~c"out.com", %{})
    end

    # --main, -a and the escript of mix.exs need the builder of a plain Mix
    # project. A Mix release reads --extract-priv too.
    test "options of the plain builder", %{dir: dir} do
      write(dir, ~c"mix.exs", mix_exs("escript: [main_module: C.CLI]"))
      write(:filename.join(dir, ~c"config"), ~c"runtime.exs", "import Config\n")

      warning = fn opts ->
        capture_io(:stderr, fn ->
          assert :none == :beam_com_build.mix_release(dir, ~c"out.com", opts)
        end)
      end

      assert warning.(%{}) =~
               "warning: #{dir}: only the builder of a plain Mix project reads the escript " <>
                 "main_module of mix.exs, so the build makes no Mix release: the program does " <>
                 "not have config/runtime.exs\n"

      assert "" == warning.(%{quiet: true})
      write(dir, ~c"mix.exs", mix_exs("compilers: [:yecc] ++ Mix.compilers()"))

      assert warning.(%{main: :m, apps: [:x], extract_priv: [:y]}) =~ "reads --main, -a, so"

      assert warning.(%{apps: [:x]}) =~ "config/runtime.exs, the compilers of mix.exs\n"

      # Mix only: a git dep, or --tool mix-release.
      write(dir, ~c"mix.exs", mix_exs("deps: [{:g, git: \"x\"}], escript: [main_module: C.CLI]"))

      assert {:error, text, [^dir, [~c"the escript main_module of mix.exs"], why]} =
               catch_throw(:beam_com_build.mix_release(dir, ~c"out.com", %{}))

      assert text ==
               ~c"~ts: only the builder of a plain Mix project reads ~ts, and the project " ++
                 ~c"needs Mix (~ts): give the applications and the start of the program in " ++
                 ~c"mix.exs, as for a release of Mix"

      assert IO.iodata_to_binary(why) =~ "deps that are not Hex packages: g"
      write(dir, ~c"mix.exs", mix_exs(""))

      assert {:error, _, [^dir, [~c"--main"], _]} =
               catch_throw(
                 :beam_com_build.mix_release(dir, ~c"out.com", %{tool: :mix_release, main: :m})
               )
    end

    # The checks that need no Mix come before the Mix build.
    test "the base file and the directory of the output, before Mix", %{dir: dir} do
      write(dir, ~c"mix.exs", mix_exs(""))
      none = :filename.join([dir, ~c"none", ~c"out.com"])

      assert {:error, ~c"~ts: no such directory", [:filename.join(dir, ~c"none")]} ==
               catch_throw(:beam_com_build.mix_release(dir, none, %{tool: :mix_release}))

      elf =
        write(
          dir,
          ~c"native",
          <<127, "ELF", 2, 1, 1, 0, 0::64, 2::16-little, 0x3E::16-little, 0::384>>
        )

      assert {:error, ~c"this is a native file (~ts), not an APE file: " ++ _, _} =
               catch_throw(
                 :beam_com_build.mix_release(dir, ~c"out.com", %{tool: :mix_release, exe: elf})
               )
    end

    test "why: the reasons in the line of the build" do
      assert "config/runtime.exs, deps that are not Hex packages: a b, " <>
               "deps of a Hex repository other than hex.pm: p, " <>
               "the compilers of mix.exs, the alias assets.deploy, --tool mix-release" ==
               IO.iodata_to_binary(
                 :beam_com_build.why([
                   :runtime_exs,
                   {:deps, [:a, :b]},
                   {:repo, [:p]},
                   :compilers,
                   :"assets.deploy",
                   :tool
                 ])
               )
    end
  end

  # The child is this beam.com (the init argument beam_com_exe of
  # beam_com.c), with the code of this commit only in the beam.com of
  # the build (scripts/steps.sh unit).
  # The tag :beam_com_exe needs the init argument beam_com_exe
  # (tests/test_helper.exs): a test VM of beam.com.
  describe "release" do
    @describetag timeout: 600_000
    @describetag :beam_com_exe

    setup do
      {:ok, [[exe]]} = :init.get_argument(:beam_com_exe)
      %{exe: exe}
    end

    test "Mix makes a release with include_erts false and config/runtime.exs",
         %{dir: dir, exe: exe} do
      project = copy_project(dir)
      out = :filename.join(dir, ~c"out")
      :ok = :file.make_dir(out)

      # A relative path, as in "beam.com . -o FILE": the child starts
      # in the project.
      relative = project |> Path.relative_to_cwd() |> String.to_charlist()
      assert relative != project

      {rel, output} =
        own_mix_paths(fn ->
          with_io(fn -> :beam_com_mix.release(relative, %{out: out, exe: exe}) end)
        end)

      assert rel == :filename.join(out, ~c"runtime_check")
      assert File.exists?(Path.join([rel, "releases", "0.1.0", "runtime.exs"]))
      assert File.exists?(Path.join([rel, "lib", "runtime_check-0.1.0", "ebin"]))
      assert [] == Path.wildcard(Path.join(rel, "erts-*"))
      # Mix writes _build in the project, as "mix release" does.
      assert File.dir?(Path.join([project, "_build", "prod"]))
      refute output =~ "Hex"
    end

    test "an error of Mix: the exit status of the child", %{dir: dir, exe: exe} do
      project = :filename.join(dir, ~c"bad")
      out = :filename.join(dir, ~c"out")
      :ok = :file.make_dir(out)

      write(
        project,
        ~c"mix.exs",
        "defmodule Bad.MixProject do\n  use Mix.Project\n" <>
          "  def project, do: [app: :bad, version: \"0.1.0\", deps: [{:none, path: \"none\"}]]\nend\n"
      )

      {{:error, format, [^project, status]}, output} =
        own_mix_paths(fn ->
          with_io(fn -> catch_throw(:beam_com_mix.release(project, %{out: out, exe: exe})) end)
        end)

      assert format == ~c"~ts: Mix did not make a release (exit status ~p)"
      assert status != 0
      assert output =~ "beam.com: "
      refute File.exists?(out)
    end
  end

  # The child uses the environment of the builder. The tests run with
  # MIX_BUILD_ROOT, MIX_DEPS_PATH and MIX_ENV of the test build
  # (scripts/steps.sh unit): without them, Mix uses _build and deps of
  # the project, and the environment prod.
  defp own_mix_paths(fun) do
    saved = for v <- ["MIX_BUILD_ROOT", "MIX_DEPS_PATH", "MIX_ENV"], do: {v, System.get_env(v)}

    try do
      Enum.each(saved, fn {v, _} -> System.delete_env(v) end)
      fun.()
    after
      Enum.each(saved, fn
        {v, nil} -> System.delete_env(v)
        {v, value} -> System.put_env(v, value)
      end)
    end
  end

  defp copy_project(dir) do
    project = :filename.join(dir, ~c"runtime_check")
    File.cp_r!(Path.expand("../programs/runtime_check", __DIR__), to_string(project))
    project
  end

  defp npm_tarball(dir, files) do
    tgz = :filename.join(dir, ~c"e.tgz")
    :ok = :erl_tar.create(tgz, files, [:compressed])
    File.read!(tgz)
  end

  defp npm_integrity(tgz), do: "sha512-" <> Base.encode64(:crypto.hash(:sha512, tgz))

  defp npm_meta(c, name, version, integrity \\ nil) do
    integrity = integrity || npm_integrity(c.tgz)
    id = "#{name}@#{version}"
    sig = Base.encode64(:public_key.sign(id <> ":" <> integrity, :sha256, c.key))
    base = name |> String.split("/") |> List.last()

    %{
      "_id" => id,
      "dist" => %{
        "integrity" => integrity,
        "signatures" => [%{"keyid" => "SHA256:test", "sig" => sig}],
        "tarball" => "https://registry.npmjs.org/#{name}/-/#{base}-#{version}.tgz"
      }
    }
  end

  # The function of :beam_com_hex.http/5: the metadata, then the tarball.
  defp npm_http(meta, tgz) do
    parent = self()

    fn :get, url, [], :none, max ->
      send(parent, {:get, url, max})
      if List.to_string(url) =~ ~r/\.tgz$/, do: tgz, else: JSON.encode!(meta)
    end
  end

  # The steps that the funs of steps/5 sent, in their order.
  defp received_steps do
    receive do
      {:step, task, args} -> [{task, args} | received_steps()]
    after
      0 -> []
    end
  end

  defp mix_exs(more) do
    more = if more == "", do: "", else: ", " <> more

    "defmodule C.MixProject do\n  use Mix.Project\n" <>
      "  def project, do: [app: :c, version: \"0.1.0\"#{more}]\nend\n"
  end

  defp write(dir, name, content) do
    :ok = :filelib.ensure_path(dir)
    file = :filename.join(dir, name)
    :ok = :file.write_file(file, content)
    file
  end
end
