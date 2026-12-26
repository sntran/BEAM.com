defmodule BeamComCcMakeTest do
  @moduledoc """
  The tests of `:beam_com_cc_make`: a Makefile that runs with the make, the
  C compiler and the small tools in beam.com (c_src/cosmo/beam_com_cc.c).

  A test starts programs of the zip, so the module is not async.
  """
  use ExUnit.Case, async: false
  use ExUnitProperties

  @moduletag :tmp_dir

  @nif """
  #include <erl_nif.h>
  static ERL_NIF_TERM get(ErlNifEnv *env, int argc, const ERL_NIF_TERM argv[]) {
      return enif_make_int(env, VALUE);
  }
  static ErlNifFunc funcs[] = {{"get", 0, get}};
  ERL_NIF_INIT(beam_com_cc_make_nif, funcs, NULL, NULL, NULL, NULL)
  """

  # As the Makefile of a package: flags of the system from uname, a link
  # step with flags for GCC, and a second make.
  @makefile """
  CFLAGS ?= -O3 -march=native -Wall -fvisibility=hidden
  VALUE ?= 1
  ifeq ($(shell uname -s),Linux)
  LDFLAGS += -shared -Wl,--gc-sections -static-libgcc -lerl_interface -lei -lstdc++
  else
  LDFLAGS += -bundle -undefined dynamic_lookup
  endif

  all:
  \t$(MAKE) ../priv/get.so

  ../priv/get.so: get.o
  \tmkdir -p ../priv
  \t$(CC) $^ $(LDFLAGS) -o $@
  \tstrip $@

  %.o: %.c
  \t$(CC) $(CFLAGS) -fPIC -I$(ERTS_INCLUDE_DIR) -DVALUE=$(VALUE) -c -o $@ $<
  """

  setup %{tmp_dir: tmp_dir} do
    write = fn files ->
      for {name, data} <- files do
        path = Path.join(tmp_dir, name)
        File.mkdir_p!(Path.dirname(path))
        File.write!(path, data)
      end
    end

    root = Path.join(tmp_dir, "pkg")

    build = fn what, arch ->
      what = Map.merge(%{root: String.to_charlist(root)}, what)
      :beam_com_cc_make.build(what, arch, String.to_charlist(Path.join(tmp_dir, "tree")))
    end

    %{write: write, build: build, root: root, tree: Path.join(tmp_dir, "tree")}
  end

  describe "build/3" do
    test "the libraries of both CPUs, and the source stays the same", ctx do
      ctx.write.(%{"pkg/c_src/Makefile" => @makefile, "pkg/c_src/get.c" => @nif})
      what = %{cwd: ~c"c_src", env: [{~c"VALUE", ~c"42"}]}

      for {arch, machine} <- [{~c"x86_64", 62}, {~c"aarch64", 183}] do
        File.rm_rf!(ctx.tree)
        assert {:ok, [{~c"get", data}], :none} = ctx.build.(what, arch)
        assert machine == :binary.at(data, 18)

        if String.starts_with?(system(), to_string(arch)) do
          File.write!(Path.join(ctx.tmp_dir, "get.so"), data)

          defmodule :beam_com_cc_make_nif do
            def load(path), do: :erlang.load_nif(path, 0)
            def get, do: :erlang.nif_error(:not_loaded)
          end

          assert :ok ==
                   :beam_com_cc_make_nif.load(String.to_charlist(Path.join(ctx.tmp_dir, "get")))

          assert 42 == :beam_com_cc_make_nif.get()
        end
      end

      assert ["c_src"] == File.ls!(ctx.root)
      assert ["Makefile", "get.c"] == Enum.sort(File.ls!(Path.join(ctx.root, "c_src")))
    end

    test "make runs again only after a change, without the old files", ctx do
      makefile = """
      all: $(patsubst %.c,priv/%.so,$(wildcard *.c))
      priv/%.so: %.c
      \techo $< >> log
      \tmkdir -p priv
      \t$(CC) -shared -o $@ $<
      """

      ctx.write.(%{"pkg/Makefile" => makefile, "pkg/a.c" => "int a;", "pkg/b.c" => "int b;"})
      log = Path.join(ctx.tree, "pkg/log")
      assert {:ok, [{~c"a", _}, {~c"b", b}] = libs, :none} = ctx.build.(%{}, ~c"x86_64")
      assert "a.c\nb.c\n" == File.read!(log)
      File.write!(log, "the same copy")
      assert {:ok, libs, :none} == ctx.build.(%{}, ~c"x86_64")
      assert "the same copy" == File.read!(log)

      # Another argument, another text, no a.c, and a text with an error.
      assert {:ok, ^libs, :none} = ctx.build.(%{args: [~c"X=1"]}, ~c"x86_64")
      assert "a.c\nb.c\n" == File.read!(log)
      ctx.write.(%{"pkg/b.c" => "int b, c;"})
      assert {:ok, [{~c"a", _}, {~c"b", new}], :none} = ctx.build.(%{}, ~c"x86_64")
      assert new != b
      File.rm!(Path.join(ctx.root, "a.c"))
      assert {:ok, [{~c"b", ^new}], :none} = ctx.build.(%{}, ~c"x86_64")
      assert "b.c\n" == File.read!(log)
      ctx.write.(%{"pkg/b.c" => "#error no\n"})
      assert {:error, text} = ctx.build.(%{}, ~c"x86_64")
      assert text =~ "#error no"
      # The build with the error does not count as one that worked.
      assert {:error, ^text} = ctx.build.(%{}, ~c"x86_64")
    end

    test "with BEAM_COM_VERBOSE=1", ctx do
      old = System.get_env("BEAM_COM_VERBOSE")
      on_exit(fn -> System.put_env([{"BEAM_COM_VERBOSE", old}]) end)
      System.put_env("BEAM_COM_VERBOSE", "1")
      ctx.write.(%{"pkg/c_src/Makefile" => @makefile, "pkg/c_src/get.c" => @nif})
      assert {:ok, [{~c"get", _}], :none} = ctx.build.(%{cwd: ~c"c_src"}, ~c"x86_64")
    end

    test "with the shell and the tools for Windows, and an empty PATH", ctx do
      old = for name <- ["BEAM_COM_CC_SH", "PATH"], do: {name, System.get_env(name)}
      on_exit(fn -> System.put_env(old) end)
      System.put_env([{"BEAM_COM_CC_SH", "1"}, {"PATH", "/nowhere"}])

      makefile = ~S"""
      DIR := $(shell pwd)
      SOURCES := $(shell find $(DIR) -type f \( -name "*.c" -o -name "*.cc" \) )
      VSN := $(shell erl -noshell -eval "io:format(\"~s\", [erlang:system_info(otp_release)])." -s init stop)
      OBJECTS = $(addsuffix .o, $(basename $(SOURCES)))
      CFLAGS += -DVALUE=$(VSN)

      ../priv/get.so: $(OBJECTS)
      	@hash clang 2>/dev/null || hash gcc 2>/dev/null || (echo no && exit 1)
      	@if [ ! -d ../priv ]; then mkdir -p ../priv; fi
      	@for o in $^; do echo $$(basename $$o .o) >> names; done
      	$(CC) -shared -o $@ $^
      """

      ctx.write.(%{
        "pkg/c_src/Makefile" => makefile,
        "pkg/c_src/get.c" => @nif,
        "pkg/c_src/sub/more.c" => "int more;"
      })

      assert {:ok, [{~c"get", _}], :none} = ctx.build.(%{cwd: ~c"c_src"}, ~c"x86_64")
      assert "get\nmore\n" == File.read!(Path.join(ctx.tree, "pkg/c_src/names"))
    end

    test "the paths of the caller in the arguments and the variables", ctx do
      ctx.write.(%{
        "pkg/Makefile" =>
          "$(OUT)/priv/x.so: $(SRC)/x.c\n\tmkdir -p $(@D)\n\t$(CC) -shared -o $@ $<\n",
        "pkg/x.c" => "int x;"
      })

      app = Path.join(ctx.root, "_build/dev/lib/pkg")

      what = %{
        app_path: String.to_charlist(app),
        env: [{~c"OUT", String.to_charlist(app)}],
        args: [String.to_charlist("SRC=" <> ctx.root)]
      }

      assert {:ok, [{~c"x", _}], :none} = ctx.build.(what, ~c"x86_64")
      refute File.exists?(app)
    end

    # MIX_BUILD_PATH is _build/ENV of Mix, and MIX_APP_PATH is
    # lib/NAME in it: a Makefile can use each of them (picosat_elixir uses
    # the first one).
    test "the build path of Mix", ctx do
      ctx.write.(%{
        "pkg/Makefile" =>
          "D = $(MIX_BUILD_PATH)/lib/pkg/priv\n" <>
            "all: $(D)/x.so $(MIX_APP_PATH)/priv/y.so\n" <>
            "%.so: x.c\n\tmkdir -p $(@D)\n\t$(CC) -shared -o $@ $<\n",
        "pkg/x.c" => "int x;"
      })

      assert {:ok, libs, :none} = ctx.build.(%{}, ~c"x86_64")
      assert [~c"x", ~c"y"] == Enum.sort(for {name, _} <- libs, do: name)

      # The values of the caller, for a project whose _build is in its root.
      build = Path.join(ctx.root, "_build/dev")
      app = Path.join(build, "lib/pkg")

      env = [
        {~c"MIX_BUILD_PATH", String.to_charlist(build)},
        {~c"MIX_APP_PATH", String.to_charlist(app)}
      ]

      File.rm_rf!(ctx.tree)
      what = %{app_path: String.to_charlist(app), env: env}
      assert {:ok, [_, _], :none} = ctx.build.(what, ~c"x86_64")
      refute File.exists?(build)
    end

    # The Makefile of sha3 uses the full path of its folder.
    test "a project folder with a space in its path", ctx do
      dir = Path.join(ctx.tmp_dir, "My Projects (1)")
      root = Path.join(dir, "pkg")
      app = Path.join(dir, "_build/lib/pkg")
      File.mkdir_p!(Path.join(root, "c_src"))
      File.write!(Path.join(root, "c_src/x.c"), "int x;")

      File.write!(Path.join(root, "c_src/Makefile"), """
      CURDIR := $(shell pwd)
      BASEDIR := $(abspath $(CURDIR)/..)
      SOURCES := $(shell find $(CURDIR) -type f -name '*.c')
      OBJECTS = $(addsuffix .o, $(basename $(SOURCES)))
      all: $(BASEDIR)/priv/x.so $(MIX_APP_PATH)/priv/y.so
      $(BASEDIR)/priv/x.so $(MIX_APP_PATH)/priv/y.so: $(OBJECTS)
      \t@mkdir -p $(dir $@)
      \t$(CC) -shared -o $@ $^
      """)

      what = %{
        root: String.to_charlist(root),
        cwd: String.to_charlist(Path.join(root, "c_src")),
        app_path: String.to_charlist(app),
        env: [{~c"MIX_APP_PATH", String.to_charlist(app)}]
      }

      tree = String.to_charlist(Path.join(dir, "tree"))
      build = fn -> :beam_com_cc_make.build(what, ~c"x86_64", tree) end
      assert {:ok, [{~c"x", _}, {~c"y", _}] = libs, :none} = build.()
      # Only the result stays.
      assert ["last"] == File.ls!(tree)
      assert {:ok, libs, :none} == build.()
      File.write!(Path.join(tree, "last"), "a part of the file")
      assert {:ok, libs, :none} == build.()
    end

    test "the options of GCC and Clang", ctx do
      options =
        "-ansi -pedantic-errors -save-temps -Qunused-arguments --std=c99 -iquote inc " <>
          "-idirafter inc -O3 -g3 -fPIC -fvisibility=hidden -march=native -Wall -Wextra " <>
          "-Wl,--gc-sections -Wl,-O1 -static-libgcc -undefined dynamic_lookup -arch x86_64"

      build = fn options, arch ->
        ctx.write.(%{
          "pkg/Makefile" =>
            "priv/x.so: x.c\n\tmkdir -p priv\n\t$(CC) #{options} -shared -o $@ $<\n",
          "pkg/x.c" => """
          #include "x.h"
          int x = X;
          int sum(int n) { int i, s = 0; for (i = 0; i < n; i++) s += i * i; return s; }
          """,
          "pkg/inc/x.h" => "#define X 1\n"
        })

        File.rm_rf!(ctx.tree)
        ctx.build.(%{}, arch)
      end

      for arch <- [~c"x86_64", ~c"aarch64"] do
        assert {:ok, [{~c"x", library}], :none} = build.(options, arch)
        # With -g, TinyCC keeps each variable in memory: slower code.
        assert {:ok, [{~c"x", library}], :none} == build.("-Iinc", arch)
      end

      # A library for the edge must be a NIF.
      with {:error, text} <- build.(options, ~c"wasm32") do
        assert text =~ "error: undefined symbol: "
      end
    end

    test "the options of elixir_make in mix.exs", ctx do
      env = Mix.env()
      on_exit(fn -> Mix.env(env) end)
      config = fn -> :beam_com_elixir.make_config(String.to_charlist(ctx.root)) end

      write = fn options ->
        ctx.write.(%{
          "pkg/mix.exs" => """
          defmodule OptionsOfMake.MixProject do
            use Mix.Project
            def project, do: [app: :pkg, version: "1.0.0", #{options}]
          end
          """
        })
      end

      write.("compilers: [:elixir_make] ++ Mix.compilers()")
      assert %{cwd: cwd, args: [], env: []} = config.()
      assert ctx.root == Path.expand(to_string(cwd))

      write.(
        ~s(compilers: [:elixir_make], make_cwd: "c_src", make_makefile: "nif.mk", ) <>
          ~s(make_targets: ["nif"], make_args: ["-s"], make_env: fn -> %{"A" => "1"} end)
      )

      assert %{
               cwd: String.to_charlist(Path.join(ctx.root, "c_src")),
               args: [~c"-f", ~c"nif.mk", ~c"nif", ~c"-s"],
               env: [{~c"A", ~c"1"}]
             } == config.()

      write.("compilers: [:leex] ++ Mix.compilers()")
      assert :none == config.()
    end

    # The package has no elixir_make: a task of its mix.exs runs make.
    test "a compiler that mix.exs defines", ctx do
      ctx.write.(%{
        "pkg/mix.exs" => """
        defmodule OwnMake.MixProject do
          use Mix.Project
          def project, do: [app: :pkg, version: "1.0.0", compilers: [:own] ++ Mix.compilers()]
        end

        defmodule Mix.Tasks.Compile.Own do
          def run(_) do
            {_, 0} = System.cmd("make", ["out"], stderr_to_stdout: true)
            :ok
          end
        end
        """,
        "pkg/Makefile" =>
          "out: x.c\n\tmkdir -p priv\n\techo $(SHELL) > shell\n" <>
            "\t$(CC) -shared -o priv/x.so $<\nall:\n\tfalse\n",
        "pkg/x.c" => "int x;"
      })

      # make_config/1 reads mix.exs with the environment prod.
      env = Mix.env()
      on_exit(fn -> Mix.env(env) end)

      assert %{mix: [~c"compile.own"]} ==
               :beam_com_elixir.make_config(String.to_charlist(ctx.root))

      what = %{mix: [~c"compile.own"]}
      assert {:ok, [{~c"x", _}], :none} = ctx.build.(what, ~c"aarch64")
      refute File.exists?(Path.join(ctx.root, "priv"))
      refute File.exists?(Path.join(ctx.root, "_build"))

      ctx.write.(%{"pkg/x.c" => "#error no\n"})
      assert {:error, text} = ctx.build.(what, ~c"aarch64")
      assert text =~ "error: #error no"

      # With the tools for Windows, and no program in PATH.
      old = for name <- ["BEAM_COM_CC_SH", "PATH"], do: {name, System.get_env(name)}
      on_exit(fn -> System.put_env(old) end)
      System.put_env([{"BEAM_COM_CC_SH", "1"}, {"PATH", "/nowhere"}])
      ctx.write.(%{"pkg/x.c" => "int y;"})
      assert {:ok, [{~c"x", _}], :none} = ctx.build.(what, ~c"aarch64")
      assert File.read!(Path.join(ctx.tree, "pkg/shell")) =~ "/cc-sh/sh"
      System.put_env(old)

      # The task hides the warnings of the compiler. This code needs a long
      # of 64 bits, and the second make gives it one.
      nif = String.replace(@nif, "VALUE", "(int)(unsigned long)(argc * 5ULL)")
      ctx.write.(%{"pkg/x.c" => nif})
      assert {:ok, [{~c"x", _}], :none} = ctx.build.(what, ~c"wasm32")

      # With a long of 64 bits, this code does not compile.
      ctx.write.(%{"pkg/x.c" => nif <> "size_t n; unsigned long *p = &n;\n"})
      assert {:ok, [{~c"x", _}], note} = ctx.build.(what, ~c"wasm32")

      assert IO.iodata_to_binary(note) =~
               "the C code puts a value of 64 bits into a long, " <>
                 "which has 32 bits at the edge (x.c:3)"
    end

    test "errors", ctx do
      old = System.get_env("BEAM_COM_CXX")
      on_exit(fn -> System.put_env([{"BEAM_COM_CXX", old}]) end)
      System.put_env("BEAM_COM_CXX", "0")
      ctx.write.(%{"pkg/Makefile" => "all:\n\techo nothing\n"})
      assert {:error, text} = ctx.build.(%{}, ~c"x86_64")
      assert to_string(text) == "make made no NIF library in priv/: nothing"

      for {recipe, text} <- [
            {"$(CXX) -c x.cc",
             "it needs clang, the C++ compiler, and BEAM_COM_CXX=0 turns it off"},
            {"echo '#include <immintrin.h>' > w.c; $(CC) -shared -o w.so w.c",
             "w.c:1: error: include file 'immintrin.h' not found: it needs clang, the C++ compiler, " <>
               "and BEAM_COM_CXX=0 turns it off"},
            {"cargo build", "error: the Makefile runs cargo, which beam.com does not have"},
            {"$(CC) -o prog x.c",
             "cc: error: the C compiler of beam.com makes NIF libraries (-shared), not programs"},
            {"$(CC) -c x.c", "x.c:1: error: implicit declaration of function 'g'"}
          ] do
        ctx.write.(%{
          "pkg/Makefile" => "all:\n\t#{recipe}\n",
          "pkg/x.c" => "int f(void) { return g(); }"
        })

        assert {:error, text} == ctx.build.(%{}, ~c"x86_64")
      end
    end

    test "a package that also makes a program: its NIF, and the error", ctx do
      ctx.write.(%{
        "pkg/Makefile" =>
          "all: priv/port priv/x.so\npriv/port: x.c\n\t$(CC) -o $@ $<\n" <>
            "priv/x.so: x.c\n\tmkdir -p priv\n\t$(CC) -shared -o $@ $<\n",
        "pkg/x.c" => "int x;"
      })

      assert {:ok, [{~c"x", _}], note} = ctx.build.(%{}, ~c"aarch64")
      assert note =~ "not programs"
    end

    test "the tools: uname, erl and ar", ctx do
      ctx.write.(%{
        "pkg/Makefile" => """
        all:
        \techo "$$(uname) $$(uname -m) $$(uname -sp)" > out
        \techo "$$(erl -noshell -eval 'io:format("~ts", [erlang:system_info(otp_release)]), halt().')" >> out
        \t$(CC) -c x.c && $(AR) rcs libx.a x.o && ranlib libx.a
        \tmkdir -p priv && $(CC) -shared -o priv/x.so x.o libx.a
        """,
        "pkg/x.c" => "int x;"
      })

      assert {:ok, [{~c"x", _}], :none} = ctx.build.(%{}, ~c"aarch64")

      assert "Linux aarch64 Linux aarch64\n#{:erlang.system_info(:otp_release)}\n" ==
               File.read!(Path.join(ctx.tree, "pkg/out"))
    end

    # simdjsone reads its flags with erl. A report of the logger in them
    # stopped the build at times.
    test "the tools: erl writes no report into a value of the Makefile", ctx do
      ctx.write.(%{
        "pkg/Makefile" => """
        FLAGS := $(shell erl -noshell -eval 'logger:error("no"), timer:sleep(100), io:put_chars("-DA"), halt().')
        all:
        \t@mkdir -p priv && echo '$(FLAGS)' > flags
        \t$(CC) $(FLAGS) -shared -o priv/x.so x.c
        """,
        "pkg/x.c" => "#ifdef A\nint x;\n#endif"
      })

      assert {:ok, [{~c"x", _}], :none} = ctx.build.(%{}, ~c"x86_64")
      assert "-DA\n" == File.read!(Path.join(ctx.tree, "pkg/flags"))
    end

    # os:find_executable/1 gives make.exe on Windows, so a task of Mix that
    # runs make starts that name. It ran the make for elixir_make, which
    # made a second build in the build.
    test "the tools: make.exe is make", ctx do
      make = Path.join(ctx.tmp_dir, "make.exe")
      File.ln_s!(to_string(:beam_com_build.executable()), make)
      env = [{"BEAM_COM_CC_ARCH", "x86_64"}, {"PATH", "/nowhere"}]
      assert {version, 0} = System.cmd(make, ["--version"], env: env)
      assert version =~ "GNU Make 4."
    end
  end

  test "files/1 and copy/3: the sources, with the time and the mode", ctx do
    ctx.write.(%{
      "pkg/a.c" => "a",
      "pkg/sub/run.sh" => "#!/bin/sh\n",
      "pkg/a.o" => "",
      "pkg/priv/x.so" => "",
      "pkg/_build/y.c" => "",
      "pkg/deps/z.c" => ""
    })

    File.chmod!(Path.join(ctx.root, "sub/run.sh"), 0o555)
    File.touch!(Path.join(ctx.root, "a.c"), 1_000_000)
    File.ln_s!("nothing", Path.join(ctx.root, "link"))
    root = String.to_charlist(ctx.root)
    files = :beam_com_cc_make.files(root)
    assert [~c"a.c", ~c"priv", ~c"sub", ~c"sub/run.sh"] == Enum.map(files, &elem(&1, 0))
    assert :ok == :beam_com_cc_make.copy(files, root, String.to_charlist(ctx.tree))
    assert ["a.c", "priv", "sub"] == Enum.sort(File.ls!(ctx.tree))
    assert [] == File.ls!(Path.join(ctx.tree, "priv"))
    assert "a" == File.read!(Path.join(ctx.tree, "a.c"))
    assert 1_000_000 == File.stat!(Path.join(ctx.tree, "a.c"), time: :posix).mtime
    assert 0o755 == Bitwise.band(File.stat!(Path.join(ctx.tree, "sub/run.sh")).mode, 0o777)
  end

  test "libraries/2: only the shared objects of the CPU", ctx do
    elf = fn type, machine ->
      <<0x7F, "ELF", 0::96, type::16-little, machine::16-little, 0::32>>
    end

    ctx.write.(%{
      "priv/a.so" => elf.(3, 62),
      "priv/sub/b.so" => elf.(3, 62),
      "priv/arm.so" => elf.(3, 183),
      "priv/program.so" => elf.(2, 62),
      "priv/mac.so" => <<0xFEEDFACF::32-little>>,
      "priv/edge.so" => <<0, "asm", 1::32-little>>,
      "priv/a.txt" => elf.(3, 62)
    })

    priv = String.to_charlist(Path.join(ctx.tmp_dir, "priv"))

    names = fn arch ->
      for {name, _} <- :beam_com_cc_make.libraries([priv, ~c"/none"], arch), do: name
    end

    assert [~c"a", ~c"sub/b"] == names.(~c"x86_64")
    assert [~c"arm"] == names.(~c"aarch64")
    assert [~c"edge"] == names.(~c"wasm32")
  end

  describe "replace/2" do
    test "the first path wins, and the new text stays" do
      paths = [{~c"/p/_build/lib/a", ~c"/p/_build/cc/app"}, {~c"/p", ~c"/p/_build/cc/src"}]

      assert ~c"-I/p/_build/cc/src/c_src -o /p/_build/cc/app/priv" ==
               :beam_com_cc_make.replace("-I/p/c_src -o /p/_build/lib/a/priv", paths)
    end

    test "only a complete path" do
      for {text, result} <- [
            {"/app", ~c"/new"},
            {"-I/app/c_src:/app/x \"/app\" SRC=/app", ~c"-I/new/c_src:/new/x \"/new\" SRC=/new"},
            {"/srv/app /apple /app.old /app-1 ./app", ~c"/srv/app /apple /app.old /app-1 ./app"},
            {"/app/é", ~c"/new/é"}
          ] do
        assert result == :beam_com_cc_make.replace(text, [{~c"/app", ~c"/new"}])
      end

      assert ~c"/a+b(c)/é" == :beam_com_cc_make.replace("/x/é", [{~c"/x", ~c"/a+b(c)"}])
      assert ~c"/n/x" == :beam_com_cc_make.replace("/a+b(ü)/x", [{~c"/a+b(ü)", ~c"/n"}])
    end

    property "a text with no path stays the same" do
      check all(text <- string(:alphanumeric)) do
        assert String.to_charlist(text) == :beam_com_cc_make.replace(text, [{~c"/a", ~c"/b"}])
      end
    end
  end

  test "shell/1 and make_flags/1: a path with a space, as a user name of Windows", ctx do
    assert [] == :beam_com_cc_make.shell(~c"/nowhere")
    assert false == :beam_com_cc_make.make_flags([])
    ctx.write.(%{"First Last $x/sh" => ""})
    links = String.to_charlist(Path.join(ctx.tmp_dir, "First Last $x"))
    assert [shell] = :beam_com_cc_make.shell(links)
    assert to_string(shell) =~ ~S"/First\ Last\ $$x/sh"
    assert to_string(:beam_com_cc_make.make_flags([shell])) =~ ~S"/First\\\ Last\\\ $$$$x/sh"
  end

  test "work_dir/1: the folder itself, or a new one when make cannot read its path", ctx do
    work_dir = fn path -> to_string(:beam_com_cc_make.work_dir(String.to_charlist(path))) end
    for path <- ["/a/b-1.0_x", "/C/Users/Sơn/ü"], do: assert(path == work_dir.(path))
    old = for name <- ["TMPDIR", "TMP", "TEMP"], do: {name, System.get_env(name)}
    on_exit(fn -> System.put_env(old) end)
    tmp = Path.join(ctx.tmp_dir, "t")
    File.mkdir_p!(tmp)
    # No use of a folder that is not there, or that has a space too.
    System.put_env([{"TMPDIR", "/nowhere"}, {"TMP", ctx.tmp_dir <> "/a b"}, {"TEMP", tmp}])
    File.mkdir_p!(ctx.tmp_dir <> "/a b")

    for path <- ["/a b", "/a$b", "/a#b", "/a(b", "/a:b", "/a=b", "/a%b", "/a'b"] do
      dir = work_dir.(path)
      assert Path.dirname(dir) == tmp
      assert [] == File.ls!(dir)
    end
  end

  test "message/1: the first error, else the last line" do
    text = "cc x.c\nx.c:1: warning: w\nx.c:2: error: e\nx.c:3: error: f\nmake: *** Error 1\n"
    assert "x.c:2: error: e" == :beam_com_cc_make.message(text)
    text = "a\nmake: *** Error 1\nmake: Leaving directory '/x'\n"
    assert "make: *** Error 1" == :beam_com_cc_make.message(text)
    text = text <> "make: Target 'all' not remade because of errors.\n"
    assert "make: *** Error 1" == :beam_com_cc_make.message(text)
    assert "make did not work" == :beam_com_cc_make.message("")
  end

  defp system, do: to_string(:erlang.system_info(:system_architecture))
end
