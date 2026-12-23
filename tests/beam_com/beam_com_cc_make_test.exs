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

    test "a second build compiles only what changed", ctx do
      makefile =
        "all: priv/a.so priv/b.so\npriv/%.so: %.c\n\tmkdir -p priv\n" <>
          "\t$(CC) -shared -o $@ $<\n\techo $< >> log\n"

      ctx.write.(%{"pkg/Makefile" => makefile, "pkg/a.c" => "int a;", "pkg/b.c" => "int b;"})
      old = System.os_time(:second) - 60
      for f <- ["Makefile", "a.c", "b.c"], do: File.touch!(Path.join(ctx.root, f), old)
      log = Path.join(ctx.tree, "pkg/log")
      assert {:ok, [{~c"a", _}, {~c"b", _}], :none} = ctx.build.(%{}, ~c"x86_64")
      assert "a.c\nb.c\n" == File.read!(log)
      assert {:ok, [_, _], :none} = ctx.build.(%{}, ~c"x86_64")
      assert "a.c\nb.c\n" == File.read!(log)
      # A new time in the future: the clock of a file has seconds.
      ctx.write.(%{"pkg/b.c" => "int b, c;"})
      File.touch!(Path.join(ctx.root, "b.c"), System.os_time(:second) + 5)
      assert {:ok, [_, _], :none} = ctx.build.(%{}, ~c"x86_64")
      assert "a.c\nb.c\nb.c\n" == File.read!(log)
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

    test "errors", ctx do
      ctx.write.(%{"pkg/Makefile" => "all:\n\techo nothing\n"})
      assert {:error, text} = ctx.build.(%{}, ~c"x86_64")
      assert to_string(text) == "make made no NIF library in priv/: nothing"

      for {recipe, text} <- [
            {"$(CXX) -c x.cc", "c++: error: the compiler of beam.com takes C, not C++"},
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
  end

  test "sync/2: new and changed files, with the time and the mode", ctx do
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
    from = String.to_charlist(ctx.root)
    to = String.to_charlist(ctx.tree)
    assert 2 == :beam_com_cc_make.sync(from, to)
    assert ["a.c", "priv", "sub"] == Enum.sort(File.ls!(ctx.tree))
    assert [] == File.ls!(Path.join(ctx.tree, "priv"))
    assert 1_000_000 == File.stat!(Path.join(ctx.tree, "a.c"), time: :posix).mtime
    assert 0o755 == Bitwise.band(File.stat!(Path.join(ctx.tree, "sub/run.sh")).mode, 0o777)
    assert 0 == :beam_com_cc_make.sync(from, to)
    File.write!(Path.join(ctx.root, "a.c"), "b")
    assert 1 == :beam_com_cc_make.sync(from, to)
    assert "b" == File.read!(Path.join(ctx.tree, "a.c"))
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
