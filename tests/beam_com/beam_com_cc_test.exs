defmodule BeamComCcTest do
  @moduledoc """
  The tests of `:beam_com_cc`: the C code of a NIF, compiled by the C
  compiler in beam.com.

  A test changes the environment of the OS, so the module is not async.
  """
  use ExUnit.Case, async: false
  use ExUnitProperties
  import ExUnit.CaptureIO

  @moduletag :tmp_dir

  @nif """
  #include <erl_nif.h>
  #include "add.h"
  static ERL_NIF_TERM add(ErlNifEnv *env, int argc, const ERL_NIF_TERM argv[]) {
      int a, b;
      if (!enif_get_int(env, argv[0], &a) || !enif_get_int(env, argv[1], &b))
          return enif_make_badarg(env);
      return enif_make_int(env, sum(a, b) + OFFSET);
  }
  static ErlNifFunc funcs[] = {{"add", 2, add}};
  ERL_NIF_INIT(beam_com_cc_nif, funcs, NULL, NULL, NULL, NULL)
  """
  @sum "#include \"add.h\"\nint sum(int a, int b) { return a + b; }\n"
  @head "int sum(int a, int b);\n#ifndef OFFSET\n#define OFFSET 0\n#endif\n"

  setup %{tmp_dir: tmp_dir} do
    old = for name <- ["BEAM_COM_CC", "BEAM_COM_CXX"], do: {name, System.get_env(name)}
    on_exit(fn -> System.put_env(old) end)
    System.delete_env("BEAM_COM_CC")
    # No download of clang (beam_com_cxx_test.exs has the tests of it).
    System.put_env("BEAM_COM_CXX", "0")

    write = fn files ->
      for {name, data} <- files do
        path = Path.join(tmp_dir, name)
        File.mkdir_p!(Path.dirname(path))
        File.write!(path, data)
      end
    end

    code = fn ->
      write.(%{"c_src/add.c" => @nif, "c_src/sum.c" => @sum, "c_src/add.h" => @head})
    end

    [cpu | _] = String.split(to_string(:erlang.system_info(:system_architecture)), "-")
    %{dir: String.to_charlist(tmp_dir), write: write, code: code, cpu: cpu}
  end

  describe "plan/1" do
    test "no code", %{dir: dir} do
      assert :none == :beam_com_cc.plan(dir)
    end

    test "c_src: each file with ERL_NIF_INIT is a library", %{dir: dir, code: code, write: write} do
      code.()
      write.(%{"c_src/two.c" => "  ERL_NIF_INIT (two, f, NULL, NULL, NULL, NULL)\n"})
      write.(%{"c_src/note.c" => "// see ERL_NIF_INIT(x)\n"})
      assert {:ok, libs} = :beam_com_cc.plan(dir)

      assert [
               {~c"add", [~c"c_src/add.c", ~c"c_src/note.c", ~c"c_src/sum.c"], [~c"-Ic_src"]},
               {~c"two", [~c"c_src/two.c", ~c"c_src/note.c", ~c"c_src/sum.c"], [~c"-Ic_src"]}
             ] == for(l <- libs, do: {l.name, l.files, l.flags.(~c"aarch64")})
    end

    test "c_src with a build file, or with no NIF", %{dir: dir, code: code, write: write} do
      write.(%{"c_src/main.c" => "int main(void) { return 0; }\n"})
      assert :none == :beam_com_cc.plan(dir)
      code.()

      for file <- ["Makefile", "Makefile.unix", "c_src/makefile", "c_src/build.sh", "configure"] do
        assert {:ok, [_]} = :beam_com_cc.plan(dir)
        write.(%{file => ""})
        assert {file, :none} == {file, :beam_com_cc.plan(dir)}
        File.rm!(Path.join(dir, file))
      end
    end

    test "port_specs: the forms of pc", %{dir: dir, code: code, write: write} do
      code.()

      write.(%{
        "rebar.config" => """
        {port_env, [{"CFLAGS", "$CFLAGS -Wall -DA=1"}, {"aarch64", "CFLAGS", "${CFLAGS} -DARM"},
                    {"darwin", "CFLAGS", "-DMAC"}, odd,
                    {"ERL_LDFLAGS", " -L$ERL_EI_LIBDIR -lei"}, {"LDFLAGS", "$LDFLAGS -lm"}]}.
        {port_specs, [{"priv/a.so", ["c_src/a*.c", "c_src/add.c"]},
                      {"linux", "priv/sub/b.so", ["c_src/sum.c"]},
                      {"win32", "priv/w.dll", ["c_src/none.c"]},
                      {".*", "priv/c.so", ["c_src/sum.c"], [{env, [{"DRV_CFLAGS", "-I c_src -DC"}]}]}]}.
        """
      })

      assert {:ok, libs} = :beam_com_cc.plan(dir)

      assert [
               {~c"a", [~c"c_src/add.c"], [~c"-DA=1"], [~c"-DA=1", ~c"-DARM"]},
               {~c"sub/b", [~c"c_src/sum.c"], [~c"-DA=1"], [~c"-DA=1", ~c"-DARM"]},
               {~c"c", [~c"c_src/sum.c"], [~c"-DA=1", ~c"-Ic_src", ~c"-DC"],
                [~c"-DA=1", ~c"-DARM", ~c"-Ic_src", ~c"-DC"]}
             ] ==
               for(l <- libs, do: {l.name, l.files, l.flags.(~c"x86_64"), l.flags.(~c"aarch64")})
    end

    test "C++ code: its own flags, and libstdc++ is no library of the computer",
         %{dir: dir, write: write} do
      write.(%{"c_src/x.cc" => "", "c_src/y.c" => ""})

      config = [
        port_env: [
          {~c"CFLAGS", ~c"-std=c99 -DC"},
          {~c"CXXFLAGS", ~c"$CXXFLAGS -std=c++11 -O3 -Wall"},
          {~c"DRV_CFLAGS", ~c"-Iinclude"},
          {~c"LDFLAGS", ~c"$LDFLAGS -lstdc++"}
        ],
        port_specs: [{~c"priv/x.so", [~c"c_src/x.cc", ~c"c_src/y.c"]}]
      ]

      assert :port_specs == :beam_com_cc.can_build(config)
      assert {:ok, [lib]} = :beam_com_cc.plan(dir, config)
      assert [~c"c_src/x.cc", ~c"c_src/y.c"] == lib.files
      assert [~c"-std=c99", ~c"-DC", ~c"-Iinclude"] == lib.flags.(~c"x86_64")

      assert [~c"-std=c++11", ~c"-O3", ~c"-Wall", ~c"-Iinclude"] ==
               lib.cxx_flags.(~c"x86_64")
    end

    test "c_src with C++ code", %{dir: dir, write: write} do
      write.(%{
        "c_src/one.cpp" => "ERL_NIF_INIT(one, f, nullptr, nullptr, nullptr, nullptr)\n",
        "c_src/more.cc" => "",
        "c_src/c.c" => "",
        "c_src/one.hpp" => ""
      })

      assert {:ok, [%{name: ~c"one"} = lib]} = :beam_com_cc.plan(dir)
      assert [~c"c_src/one.cpp", ~c"c_src/c.c", ~c"c_src/more.cc"] == lib.files
      assert [~c"-Ic_src", ~c"-std=gnu++20"] == lib.cxx_flags.(~c"x86_64")
    end

    test "port_specs for other systems only", %{dir: dir} do
      assert :none ==
               :beam_com_cc.plan(dir, port_specs: [{~c"win32", ~c"priv/w.dll", [~c"c_src/w.c"]}])
    end

    test "port_specs that it cannot compile", %{dir: dir} do
      for {specs, env, text} <- [
            {[{~c"bin/x", [~c"c_src/x.c"]}], [], "bin/x is not a NIF library in priv/"},
            {[{~c"priv/x_drv.exe", [~c"c_src/x.c"]}], [], "is not a NIF library"},
            {[{~c"priv/x.so", [~c"c_src/x.c"]}], [{~c"LDFLAGS", ~c"-l ssl"}],
             "it needs the library ssl"},
            {[{~c"priv/x.so", [~c"c_src/x.cc"]}],
             [{~c"DRV_LDFLAGS", ~c"$DRV_LDFLAGS c_src/re2/obj/libre2.a -lstdc++"}],
             "it links the file c_src/re2/obj/libre2.a"},
            {[{~c"priv/x.so", [~c"c_src/x.c"]}], [], "no file c_src/x.c"},
            {[:odd], [], "a port_specs entry of another form: odd"}
          ] do
        config = [port_specs: specs, port_env: env]
        assert {:error, why} = :beam_com_cc.plan(dir, config)
        assert to_string(why) =~ text
        # The files come later: the plugin pc has nothing to do for them.
        assert if(text =~ "no file", do: :port_specs, else: false) ==
                 :beam_com_cc.can_build(config)
      end
    end

    test "BEAM_COM_CC=0", %{dir: dir, code: code} do
      code.()
      config = [port_specs: [{~c"priv/x.so", [~c"c_src/add.c"]}]]
      assert :port_specs == :beam_com_cc.can_build(config)
      refute :beam_com_cc.can_build([])
      System.put_env("BEAM_COM_CC", "0")
      assert :none == :beam_com_cc.plan(dir)
      assert :none == :beam_com_cc.plan(dir, config)
      refute :beam_com_cc.can_build(config)
    end
  end

  # As rebar3 and Mix read them: the script gets the terms of rebar.config.
  describe "rebar.config.script" do
    test "changes the terms, or gives them all", %{dir: dir, code: code, write: write} do
      code.()
      assert {:ok, []} == :beam_com_cc.rebar_config(dir)

      write.(%{
        "vars" => "\"-DOFFSET=5\".\n",
        "rebar.config.script" => """
        {ok, [Flag]} = file:consult(filename:join(filename:dirname(SCRIPT), "vars")),
        true = filelib:is_regular("vars"),
        CONFIG ++ [{port_env, [{"CFLAGS", Flag}]}, {port_specs, [{"priv/x.so", ["c_src/*.c"]}]}].
        """
      })

      {:ok, cwd} = :file.get_cwd()
      assert {:ok, [%{name: ~c"x", flags: flags}]} = :beam_com_cc.plan(dir)
      assert [~c"-DOFFSET=5"] == flags.(~c"x86_64")
      assert {:ok, cwd} == :file.get_cwd()

      write.(%{"rebar.config" => "{a, 1}.\n", "rebar.config.script" => "[{b, 2} | CONFIG].\n"})
      assert {:ok, [b: 2, a: 1]} == :beam_com_cc.rebar_config(dir)
    end

    test "that fails stops only the build of C code", %{dir: dir, code: code, write: write} do
      for {script, text} <- [
            {"rebar_api:info(\"x\", []).\n", "rebar_api"},
            {"[a.\n", "syntax error"},
            {"ok.\n", "gives no list"}
          ] do
        write.(%{"rebar.config.script" => script})
        File.rm_rf!(Path.join(dir, "c_src"))
        assert :none == :beam_com_cc.plan(dir)
        code.()
        assert {:error, why} = :beam_com_cc.plan(dir)
        assert to_string(why) =~ "rebar.config.script"
        assert to_string(why) =~ text
      end

      # The compiler is off: the script does not run.
      System.put_env("BEAM_COM_CC", "0")
      write.(%{"rebar.config.script" => "exit(ran).\n"})
      assert :none == :beam_com_cc.plan(dir)
    end
  end

  test "note/1: what does not work at the edge" do
    assert :none == :beam_com_cc.note("a.c:1: warning: unused\n")

    calls =
      "warning: b_fun does not exist in WebAssembly: its call stops with an error\n" <>
        "a.c:1: warning: unused\n" <>
        "warning: a_fun does not exist in WebAssembly: its call stops with an error\n"

    longs =
      for line <- [10, 20], into: "" do
        "/tmp/x y/c_src/a.c:#{line}: warning: a `long' has 32 bits, and this value has 64\n"
      end

    calls_note =
      "calls functions that do not exist at the edge: a_fun, b_fun. " <>
        "Such a call stops there with an error"

    longs_note =
      "puts a value of 64 bits into a long, which has 32 bits at the edge (a.c:10). " <>
        "Its results can be wrong there"

    for {text, note} <- [
          {calls, calls_note},
          {longs, longs_note},
          {longs <> calls, calls_note <> ". It " <> longs_note}
        ] do
      assert note == IO.iodata_to_binary(:beam_com_cc.note(text))
    end
  end

  describe "a hook of rebar.config that runs make" do
    test "make_hook/1" do
      for {hook, result} <- [
            {{:compile, ~c"make -C c_src"}, {:compile, [~c"-C", ~c"c_src"]}},
            {{~c"(linux|darwin)", :compile, ~c"make nif -j"}, {:compile, [~c"nif", ~c"-j"]}},
            {{~c"freebsd", :compile, ~c"gmake -C c_src"}, :none},
            {{~c"linux", :clean, ~c"gmake clean"}, {:clean, [~c"clean"]}},
            {{:compile, ~c"make -C c_src && cp a b"}, :none},
            {{:compile, ~c"./build.sh"}, :none},
            {{:compile, {:pc, :compile}}, :none},
            {:odd, :none}
          ] do
        assert result == :beam_com_cc.make_hook(hook)
      end
    end

    test "plan/2 and can_build/1", %{dir: dir, code: code} do
      code.()
      hook = {~c"(linux|darwin)", :compile, ~c"make -C c_src"}
      config = [pre_hooks: [{:clean, ~c"make clean"}, hook]]
      assert {:make, %{args: [~c"-C", ~c"c_src"]}} == :beam_com_cc.plan(dir, config)
      assert :make == :beam_com_cc.can_build(config)
      refute :beam_com_cc.can_build(pre_hooks: [{:clean, ~c"make clean"}])
      # port_specs come first.
      config = [port_specs: [{~c"priv/x.so", [~c"c_src/add.c"]}]] ++ config
      assert {:ok, [_]} = :beam_com_cc.plan(dir, config)
    end

    test "nifs/3 and write/4", %{dir: dir, code: code, write: write, cpu: cpu} do
      code.()

      write.(%{
        "rebar.config" => ~s({post_hooks, [{compile, "make -C c_src"}]}.\n),
        "c_src/Makefile" =>
          "../priv/add.so: add.c sum.c\n\tmkdir -p ../priv\n\t$(CC) -shared -o $@ $^\n"
      })

      file = String.to_charlist("add.#{cpu}.so")
      assert [{^file, data}] = :beam_com_cc.nifs(:cc_app, dir, %{})
      priv = :filename.join(dir, ~c"_build/dev/lib/cc_app/priv")
      write_nif = fn options -> :beam_com_cc.write(:cc_app, dir, priv, options) end
      line = "beam.com: compiled the C code of cc_app: add.#{cpu}.so\n"
      assert line == capture_io(fn -> :ok = write_nif.(%{}) end)
      assert {:ok, data} == :file.read_file(:filename.join(priv, file))
      assert "" == capture_io(fn -> :ok = write_nif.(%{}) end)
      assert "" == capture_io(fn -> :ok = write_nif.(%{again: true}) end)

      # The library of the other CPU, after a run with one.
      on_exit(fn -> :beam_com_rustler.platforms(:host) end)
      :beam_com_rustler.platforms(:all)
      other = if cpu == "x86_64", do: "aarch64", else: "x86_64"

      assert "beam.com: compiled the C code of cc_app: add.#{other}.so\n" ==
               capture_io(fn -> :ok = write_nif.(%{again: true}) end)

      :beam_com_rustler.platforms(:host)
      write.(%{"c_src/add.c" => "#error no\n"})
      warning = capture_io(:stderr, fn -> [] = :beam_com_cc.nifs(:cc_app, dir, %{dep: true}) end)
      assert warning =~ "the C code of cc_app is not compiled for #{cpu}"
      assert warning =~ "add.c:1: error: #error no"

      assert {:error, ~c"the C code, for ~ts: ~ts", _} =
               catch_throw(:beam_com_cc.nifs(:cc_app, dir, %{}))
    end
  end

  test "make/4: the make of elixir_make", %{dir: dir, code: code, write: write, cpu: cpu} do
    code.()

    write.(%{
      "mix.exs" => "",
      "c_src/Makefile" =>
        "$(MIX_APP_PATH)/priv/add.so: add.c sum.c\n\t$(CC) -shared -o $@ $^ -DOFFSET=$(BY)\n" <>
          "clean:\n"
    })

    app = :filename.join(dir, ~c"_build/dev/lib/cc_app")
    cwd = :filename.join(dir, ~c"c_src")
    make = fn args -> :beam_com_cc.make(:cc_app, cwd, args, app) end
    lib = Path.join(app, "priv/add.#{cpu}.so")
    assert capture_io(fn -> :ok = make.([~c"BY=2"]) end) =~ "compiled the C code of cc_app"
    assert File.exists?(lib)

    # A later program of -o makes the other CPU with the same arguments.
    on_exit(fn -> :beam_com_rustler.platforms(:host) end)
    :beam_com_rustler.platforms(:all)
    priv = :filename.join(app, ~c"priv")

    assert capture_io(fn ->
             :ok = :beam_com_cc.write(:cc_app, dir, priv, %{dep: true, again: true})
           end) =~ "compiled the C code of cc_app: add."

    :beam_com_rustler.platforms(:host)
    assert 2 == length(Path.wildcard(Path.join(app, "priv/*.so")))
    assert :ok == make.([~c"clean"])
    assert [] == Path.wildcard(Path.join(dir, "_build/dev/beam_com_cc/*/cc_app"))
    assert {:error, why} = make.([~c"BY=x"])
    assert to_string(why) =~ "error: "
    System.put_env("BEAM_COM_CC", "0")
    assert {:error, ~c"no compiler"} == make.([])
  end

  test "write/4: one warning for an error after each compile of Mix", ctx do
    ctx.write.(%{
      "rebar.config" => ~s({port_specs, [{"priv/x.so", ["c_src/x.c"]}]}.\n),
      "c_src/x.c" => "#error no\n"
    })

    for f <- ["rebar.config", "c_src/x.c"] do
      File.touch!(Path.join(ctx.dir, f), System.os_time(:second) - 60)
    end

    priv = :filename.join(ctx.dir, ~c"_build/dev/lib/cc_app/priv")
    write = fn -> :beam_com_cc.write(:cc_app, ctx.dir, priv, %{dep: true, again: true}) end
    assert capture_io(:stderr, fn -> :error = write.() end) =~ "error: #error no"
    assert "" == capture_io(:stderr, fn -> :ok = write.() end)
    ctx.write.(%{"c_src/x.c" => "int x;\n"})
    assert capture_io(fn -> :ok = write.() end) =~ "x.#{ctx.cpu}.so"
  end

  test "write/4: the next beam.com tries again after a failed download of clang", ctx do
    on_exit(fn ->
      :persistent_term.erase({:beam_com_cxx, :failed})
      :persistent_term.erase({:beam_com_build, :missing_nifs})
    end)

    ctx.write.(%{
      "rebar.config" => ~s({port_specs, [{"priv/x.so", ["c_src/x.c"]}]}.\n),
      "c_src/x.c" => "#error no\n",
      "make/Makefile" => "all:\n\t@echo no C code\n",
      "make/mix.exs" => ""
    })

    for f <- ["rebar.config", "c_src/x.c"] do
      File.touch!(Path.join(ctx.dir, f), System.os_time(:second) - 60)
    end

    build = :filename.join(ctx.dir, ~c"_build/dev")
    priv = &:filename.join([build, ~c"lib", &1, ~c"priv"])
    options = %{dep: true, again: true}
    ports = fn -> :beam_com_cc.write(:cc_app, ctx.dir, priv.(~c"cc_app"), options) end
    make = Map.put(options, :make, %{args: []})
    root = :filename.join(ctx.dir, ~c"make")
    makes = fn -> :beam_com_cc.write(:mk_app, root, priv.(~c"mk_app"), make) end

    for {write, name} <- [{ports, :cc_app}, {makes, :mk_app}] do
      failed = Path.join([build, "beam_com_cc", ctx.cpu, "#{name}", "failed"])
      :persistent_term.erase({:beam_com_cxx, :failed})
      warning = "the C code of #{name} is not compiled"

      # An error of the code: no other beam.com tries again.
      assert capture_io(:stderr, fn -> :error = write.() end) =~ warning
      assert "" == File.read!(failed)
      assert [] == :beam_com_build.missing_nifs()

      # A failed download: this beam.com does not try again, the next one does.
      :persistent_term.put({:beam_com_cxx, :failed}, true)
      File.write!(failed, "1")
      assert capture_io(:stderr, fn -> :error = write.() end) =~ warning
      assert System.pid() == File.read!(failed)
      assert [name] == :beam_com_build.missing_nifs()
      assert "" == capture_io(:stderr, fn -> :ok = write.() end)
      :persistent_term.erase({:beam_com_build, :missing_nifs})
    end
  end

  describe "words/1" do
    test "the quotes of a shell" do
      for {line, words} <- [
            {~c"", []},
            {~c" -O2\t -g\n", [~c"-O2", ~c"-g"]},
            {~S(-DV=\"1.0\" '-DW="a b"' "-DX=a\"b") |> String.to_charlist(),
             [~c"-DV=\"1.0\"", ~c"-DW=\"a b\"", ~c"-DX=a\"b"]},
            {~c"-I a -D B -U C -l m -L d", [~c"-Ia", ~c"-DB", ~c"-UC", ~c"-lm", ~c"-Ld"]}
          ] do
        assert words == :beam_com_cc.words(line)
      end
    end

    property "words with no quote or space stay the same" do
      word = string([?a..?z, ?0..?9, ?=, ?_, ?/, ?.], min_length: 1)

      check all(words <- list_of(word)) do
        words = Enum.map(words, &String.to_charlist/1)
        assert words == :beam_com_cc.words(Enum.join(words, "  ") |> String.to_charlist())
      end
    end
  end

  describe "nifs/3" do
    test "the library loads", %{dir: dir, code: code, cpu: cpu} do
      code.()
      assert [{file, data}] = :beam_com_cc.nifs(:cc_app, dir, %{})
      assert to_string(file) == "add.#{cpu}.so"
      path = Path.join(dir, "add")
      File.write!("#{path}.#{cpu}.so", data)

      defmodule :beam_com_cc_nif do
        def load(path), do: :erlang.load_nif(path, 0)
        def add(_a, _b), do: :erlang.nif_error(:not_loaded)
      end

      assert :ok == :beam_com_cc_nif.load(String.to_charlist(path))
      assert 42 == :beam_com_cc_nif.add(40, 2)
      assert_raise ArgumentError, fn -> :beam_com_cc_nif.add(:a, 2) end
    end

    test "both CPUs for a program of -o", %{dir: dir, code: code, write: write} do
      code.()
      write.(%{"rebar.config" => ~s({port_specs, [{"priv/n/add.so", ["c_src/*.c"]}]}.\n)})
      on_exit(fn -> :beam_com_rustler.platforms(:host) end)
      :beam_com_rustler.platforms(:all)

      assert [{~c"n/add.x86_64.so", x}, {~c"n/add.aarch64.so", a}] =
               :beam_com_cc.nifs(:cc_app, dir, %{})

      # e_machine of the ELF header.
      assert {62, 183} == {:binary.at(x, 18), :binary.at(a, 18)}
    end

    test "no code, a linked NIF, and code of C++", %{dir: dir, code: code, write: write} do
      assert [] == :beam_com_cc.nifs(:cc_app, dir, %{})
      code.()
      key = {:beam_com_mix, :linked}
      old = :persistent_term.get(key, [])
      on_exit(fn -> :persistent_term.put(key, old) end)
      :persistent_term.put(key, [:cc_app])
      assert [] == :beam_com_cc.nifs(:cc_app, dir, %{})
      assert :ok == :beam_com_cc.write(:cc_app, dir, dir, %{})
      :persistent_term.put(key, [])
      write.(%{"rebar.config" => ~s({port_specs, [{"priv/x.so", ["c_src/x.cc"]}]}.\n)})

      write.(%{"c_src/x.cc" => ""})
      why = "it needs clang, the C++ compiler, and BEAM_COM_CXX=0 turns it off"

      assert {:error, ~c"the C code, for ~ts: ~ts", [_cpu, ^why]} =
               catch_throw(:beam_com_cc.nifs(:cc_app, dir, %{}))

      for f <- [
            fn -> [] = :beam_com_cc.nifs(:cc_app, dir, %{dep: true}) end,
            fn ->
              priv = :filename.join(dir, ~c"_build/lib/cc_app/priv")
              :error = :beam_com_cc.write(:cc_app, dir, priv, %{dep: true})
            end
          ] do
        assert capture_io(:stderr, f) =~
                 ~r/warning: the C code of cc_app is not compiled for \w+, so its NIF does not load on that CPU: #{Regex.escape(why)}/
      end
    end

    test "needs_clang/1: only what clang has and TinyCC does not have" do
      for text <- [
            "x.c:1: error: the type '__int128' is not supported",
            "x.c:1: error: cannot convert 'unsigned long' to 'struct __uint128__'",
            "x.c:1: error: the attribute 'vector_size' is not supported",
            "x.c:1: error: _Complex is not yet supported",
            "x.c:1: error: the attribute 'mode (TI)' is not supported",
            "x.c:1: error: include file 'immintrin.h' not found",
            "x.c:1: error: include file 'arm_neon.h' not found",
            "x.c:9: error: implicit declaration of function 'vaddq_u8'",
            "x.c:9: error: implicit declaration of function '__builtin_cpu_supports'"
          ],
          do: assert({text, true} == {text, :beam_com_cc.needs_clang(text)})

      for text <- [
            "x.c:1: error: include file 'sodium.h' not found",
            "x.c:1: error: implicit declaration of function 'value'",
            "x.c:1: error: ';' expected (got 'f')"
          ],
          do: assert({text, false} == {text, :beam_com_cc.needs_clang(text)})
    end

    test "C code that TinyCC does not know asks for clang", %{dir: dir, write: write} do
      wide = "unsigned __int128 f(unsigned long a) { return (unsigned __int128)a * a; }\n"
      write.(%{"c_src/x.c" => wide <> "ERL_NIF_INIT(x, f, 0, 0, 0, 0)\n"})

      assert {:error, _, [_cpu, text]} = catch_throw(:beam_com_cc.nifs(:cc_app, dir, %{}))

      assert text ==
               "c_src/x.c:1: error: the type '__int128' is not supported: it needs clang, " <>
                 "the C++ compiler, and BEAM_COM_CXX=0 turns it off"
    end

    test "an error and a warning of the compiler", %{dir: dir, write: write, cpu: cpu} do
      init = "ERL_NIF_INIT(x, f, NULL, NULL, NULL, NULL)\n"
      head = "#include <erl_nif.h>\nstatic ErlNifFunc f[] = {};\n"
      write.(%{"c_src/x.c" => head <> "int g(void) { return no_such(1); }\n" <> init})
      text = "c_src/x.c:3: error: implicit declaration of function 'no_such'"

      assert {:error, ~c"the C code, for ~ts: ~ts", [arch, ^text]} =
               catch_throw(:beam_com_cc.nifs(:cc_app, dir, %{}))

      assert cpu == to_string(arch)

      assert capture_io(:stderr, fn -> [] = :beam_com_cc.nifs(:cc_app, dir, %{dep: true}) end) =~
               "the C code of cc_app is not compiled for #{cpu}, so its NIF does not load on " <>
                 "that CPU: #{text}"

      # The project has the library of another build.
      write.(%{"priv/x.so" => "ELF"})
      assert capture_io(:stderr, fn -> [] = :beam_com_cc.nifs(:cc_app, dir, %{}) end) =~ text

      # The project sees a warning, and a dep does not.
      write.(%{"c_src/x.c" => head <> "char *g(int *p) { return p; }\n" <> init})

      assert capture_io(:stderr, fn -> [_] = :beam_com_cc.nifs(:cc_app, dir, %{}) end) =~
               "c_src/x.c:3: warning: "

      assert "" ==
               capture_io(:stderr, fn -> [_] = :beam_com_cc.nifs(:cc_app, dir, %{dep: true}) end)
    end

    test "an attribute that changes a type is right or an error", %{dir: dir, write: write} do
      build = fn text ->
        write.(%{
          "c_src/x.c" => """
          #include <erl_nif.h>
          #{text}
          static ErlNifFunc f[] = {};
          ERL_NIF_INIT(x, f, NULL, NULL, NULL, NULL)
          """
        })

        try do
          {:ok, :beam_com_cc.nifs(:cc_app, dir, %{})}
        catch
          {:error, _, [_, text]} -> {:error, to_string(text)}
        end
      end

      assert {:ok, [_]} =
               build.("""
               typedef unsigned int a __attribute__((mode(QI)));
               typedef unsigned int __attribute__((__mode__(__HI__))) b;
               typedef int c __attribute__((mode(DI))), d;
               typedef int e __attribute__((__mode__(word)));
               struct s { int a __attribute__((mode(HI))); char b; };
               _Static_assert(sizeof(a) == 1 && sizeof(b) == 2 && sizeof(c) == 8, "a, b, c");
               _Static_assert(sizeof(d) == 4 && sizeof(e) == 8 && sizeof(struct s) == 4, "d, e, s");
               _Static_assert((a)-1 == 255 && (c)-1 < 0, "the sign");
               """)

      for {attribute, name} <- [
            {"mode(TI)", "mode (TI)"},
            {"vector_size(16)", "vector_size"},
            {~s[scalar_storage_order("big-endian")], "scalar_storage_order"}
          ] do
        assert {:error, text} = build.("typedef int t __attribute__((#{attribute}));")
        assert text =~ "c_src/x.c:2: error: the attribute '#{name}' is not supported"
      end
    end
  end

  describe "edge/1: the library in WebAssembly" do
    setup do
      on_exit(fn -> :beam_com_cc.edge(:none) end)
      :beam_com_cc.edge(:optional)
    end

    test "is one more file of a build", ctx do
      ctx.code.()
      native = String.to_charlist("add.#{ctx.cpu}.so")
      assert [{^native, _}, {~c"add.wasm", data}] = :beam_com_cc.nifs(:cc_app, ctx.dir, %{})
      assert <<0, "asm", 1, 0, 0, 0, _::binary>> = data
      # The exports and an import (docs/NIFS.md).
      for name <- ["nif_init", "erl_nif_wasm_malloc", "_initialize", "enif_get_int"] do
        assert data =~ <<byte_size(name), name::binary>>
      end

      priv = :filename.join(ctx.dir, ~c"_build/dev/lib/cc_app/priv")
      write = fn -> :ok = :beam_com_cc.write(:cc_app, ctx.dir, priv, %{again: true}) end

      assert "beam.com: compiled the C code of cc_app: add.#{ctx.cpu}.so, add.wasm\n" ==
               capture_io(write)

      assert {:ok, data} == :file.read_file(:filename.join(priv, ~c"add.wasm"))
    end

    test "of a Makefile", ctx do
      ctx.code.()

      ctx.write.(%{
        "rebar.config" => ~s({pre_hooks, [{compile, "make -C c_src"}]}.\n),
        "c_src/Makefile" => """
        CFLAGS += -O3 -march=native -MMD -MP -Werror -Wall
        ../priv/add.so: add.o libsum.a
        \tmkdir -p ../priv
        \t$(CC) -shared -Wl,-O1 -o $@ add.o -L. -lsum -lm -lei
        libsum.a: sum.o
        \t$(AR) rcs $@ $^
        \tranlib $@
        -include add.d
        """
      })

      assert [_, {~c"add.wasm", <<0, "asm", _::binary>>}] =
               :beam_com_cc.nifs(:cc_app, ctx.dir, %{})
    end

    test "is not there when the package has its own, or the runtime has the NIF", ctx do
      ctx.code.()
      # A name of beam_com_wasm:edge_nifs/0.
      assert [_] = :beam_com_cc.nifs(:wasm, ctx.dir, %{})
      ctx.write.(%{"priv/add.wasm" => "own"})
      assert [_] = :beam_com_cc.nifs(:cc_app, ctx.dir, %{})
    end

    test "gives a warning for code that only a computer can run", ctx do
      ctx.write.(%{
        "c_src/x.c" =>
          "#include <erl_nif.h>\n#include <sys/wait.h>\nstatic ErlNifFunc f[] = {};\n" <>
            "int g(void) { return wait(0); }\nERL_NIF_INIT(x, f, NULL, NULL, NULL, NULL)\n"
      })

      nifs = fn options -> :beam_com_cc.nifs(:cc_app, ctx.dir, options) end

      line =
        "the C code of cc_app is not compiled for WebAssembly, so its NIF does not load at " <>
          "the edge"

      why = "c_src/x.c:2: error: Cannot open file: <sys/wait.h>"
      assert capture_io(:stderr, fn -> [_] = nifs.(%{}) end) =~ "warning: #{line}: #{why}\n"
      priv = :filename.join(ctx.dir, ~c"_build/dev/lib/cc_app/priv")
      write = fn -> :ok = :beam_com_cc.write(:cc_app, ctx.dir, priv, %{}) end
      capture_io(fn -> assert capture_io(:stderr, write) =~ line end)

      # --target wasm32: an error for the project, and a warning for a dep.
      :beam_com_cc.edge(:wanted)
      assert {:error, ~c"the C code, for WebAssembly: ~ts", [^why]} = catch_throw(nifs.(%{}))
      assert capture_io(:stderr, fn -> [_] = nifs.(%{dep: true}) end) =~ line

      # The same error for the CPU: one warning.
      ctx.write.(%{"c_src/x.c" => "ERL_NIF_INIT(\n"})
      warnings = capture_io(:stderr, fn -> [] = nifs.(%{dep: true}) end)
      assert [_, ""] = String.split(warnings, "\n")
    end

    # The linker of wcc makes a function that stops its caller. The other
    # functions of the library work.
    test "names the functions that do not exist there", ctx do
      ctx.code.()

      ctx.write.(%{
        "c_src/sum.c" =>
          "#include \"add.h\"\n" <>
            "#ifdef __wasm32__\nint no_such(int);\n#else\n#define no_such(x) (x)\n#endif\n" <>
            "int sum(int a, int b) { return a < 0 ? no_such(a) : a + b; }\n"
      })

      :beam_com_cc.edge(:optional)

      warning =
        capture_io(:stderr, fn ->
          files = :beam_com_cc.nifs(:cc_app, ctx.dir, %{dep: true})
          assert {_, <<"\0asm", _::binary>>} = List.keyfind(files, ~c"add.wasm", 0)
        end)

      assert warning =~
               "warning: the C code of cc_app calls functions that do not exist at the edge: no_such."
    end

    # The library has only the functions that the NIF reaches.
    test "leaves out the functions and the data that nothing uses", ctx do
      ctx.code.()
      :beam_com_cc.edge(:optional)

      sum = fn more ->
        ctx.write.(%{
          "c_src/sum.c" => "#include \"add.h\"\nint sum(int a, int b) { return a + b; }\n" <> more
        })

        assert capture_io(:stderr, fn ->
                 files = :beam_com_cc.nifs(:cc_app, ctx.dir, %{dep: true})
                 {_, wasm} = List.keyfind(files, ~c"add.wasm", 0)
                 send(self(), wasm)
               end) == ""

        assert_received <<"\0asm", _::binary>> = wasm
        wasm
      end

      small = sum.("")

      # This code needs a function that does not exist, and printf().
      unused = """
      #include <stdio.h>
      extern int no_such(int);
      const char text[] = "a text of data that nothing uses";
      int uncalled(int a) { return printf("%f %s", no_such(a) * 0.5, text); }
      int (*const table[])(int) = {uncalled};
      """

      wasm = sum.(unused)
      for text <- ["uncalled", "nothing uses", "printf"], do: refute(wasm =~ text)
      # Only the types of the functions stay.
      assert byte_size(wasm) - byte_size(small) < 300
    end

    # C code for a long of 64 bits, as siphash 3.2.0 of Hex: it gets one.
    # tests/programs/c_src_check checks the values.
    test "a long of 64 bits, for the C code that needs it", ctx do
      ctx.code.()
      :beam_com_cc.edge(:optional)

      build = fn sum ->
        ctx.write.(%{"c_src/sum.c" => "#include \"add.h\"\n#include <stdio.h>\n" <> sum})

        capture_io(:stderr, fn ->
          assert List.keymember?(
                   :beam_com_cc.nifs(:cc_app, ctx.dir, %{dep: true}),
                   ~c"add.wasm",
                   0
                 )
        end)
      end

      shift = "  unsigned long x = (unsigned long)((unsigned long long)a << 32);\n"

      assert build.("int sum(int a, int b) {\n" <> shift <> "  return (int)(x >> 32) + b;\n}\n") ==
               ""

      # With a long of 32 bits, these two cases are the same one: an error.
      assert build.(
               "int sum(int a, int b) {\n" <>
                 shift <>
                 "  switch (x) { case 1: return 1; case 0x100000001: return 2; }\n  return a + b;\n}\n"
             ) == ""

      # The C library takes a long of printf() with 32 bits. size_t has 32
      # bits, so the second code does not compile with a long of 64 bits.
      for {code, line} <- [
            {"  printf(\"%lu\", x);\n", 5},
            {"  size_t n = 1; unsigned long *p = &n;\n  b += (int)*p;\n", 4}
          ] do
        assert build.(
                 "int sum(int a, int b) {\n" <> shift <> code <> "  return a + b + (int)x;\n}\n"
               ) =~
                 "warning: the C code of cc_app puts a value of 64 bits into a long, " <>
                   "which has 32 bits at the edge (sum.c:#{line})."
      end
    end

    test "with the variable of the tools of Elixir", ctx do
      ctx.code.()
      :beam_com_cc.edge(:none)
      old = System.get_env("BEAM_COM_NIF_EDGE")
      on_exit(fn -> System.put_env([{"BEAM_COM_NIF_EDGE", old}]) end)

      for {value, count} <- [{"none", 1}, {"optional", 2}, {"wanted", 2}] do
        System.put_env("BEAM_COM_NIF_EDGE", value)
        assert count == length(:beam_com_cc.nifs(:cc_app, ctx.dir, %{}))
      end
    end

    test "of a package with a linked NIF", ctx do
      ctx.code.()
      key = {:beam_com_mix, :linked}
      old = :persistent_term.get(key, [])
      on_exit(fn -> :persistent_term.put(key, old) end)
      :persistent_term.put(key, [:cc_app])
      assert [{~c"add.wasm", _}] = :beam_com_cc.nifs(:cc_app, ctx.dir, %{})
    end
  end

  test "nifs/3 with the config of the caller", %{dir: dir, code: code, cpu: cpu} do
    code.()

    config = [
      port_specs: [{~c"priv/mine.so", [~c"c_src/*.c"]}],
      port_env: [{~c"CFLAGS", ~c"-DX"}]
    ]

    assert [{file, _}] = :beam_com_cc.nifs(:cc_app, dir, %{config: config})
    assert to_string(file) == "mine.#{cpu}.so"
  end

  test "write/4: only a library that is older than its files", ctx do
    ctx.code.()
    priv = :filename.join(ctx.dir, ~c"build/priv")
    lib = Path.join(priv, "add.#{ctx.cpu}.so")
    write = fn -> capture_io(fn -> :ok = :beam_com_cc.write(:cc_app, ctx.dir, priv, %{}) end) end
    age = fn path, seconds -> File.touch!(path, System.os_time(:second) - seconds) end
    line = "beam.com: compiled the C code of cc_app: add.#{ctx.cpu}.so\n"
    for f <- ["add.c", "sum.c", "add.h"], do: age.(Path.join([ctx.dir, "c_src", f]), 60)
    assert line == write.()
    assert "" == write.()
    age.(lib, 30)
    assert "" == write.()
    age.(Path.join(ctx.dir, "c_src/add.h"), 10)
    assert line == write.()

    ctx.write.(%{"c_src/add.c" => "ERL_NIF_INIT(\n"})
    age.(lib, 30)
    assert {:error, ~c"the C code, for ~ts: ~ts", _} = catch_throw(write.())
    refute File.exists?(lib)
    assert :ok == :beam_com_cc.write(:cc_app, priv, priv, %{})
  end
end
