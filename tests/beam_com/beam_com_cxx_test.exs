defmodule BeamComCxxTest do
  @moduledoc """
  The tests of `:beam_com_cxx`: the C++ compiler that beam.com downloads for
  the C++ code of a NIF. `tests/programs/cxx_src_check` has the C++ code.

  A test changes the environment of the OS, so the module is not async.
  """
  use ExUnit.Case, async: false
  import ExUnit.CaptureIO

  @moduletag :tmp_dir

  # A file as scripts/cxx.sh makes it, with a small "clang".
  @zeros :binary.copy(<<0>>, 200_000)

  setup %{tmp_dir: tmp_dir} do
    old = for name <- ["BEAM_COM_CXX", "BEAM_COM_CACHE"], do: {name, System.get_env(name)}

    on_exit(fn ->
      System.put_env(old)
      :persistent_term.erase({:beam_com_cxx, :failed})
    end)

    cache = Path.join(tmp_dir, "cache")
    System.put_env("BEAM_COM_CACHE", cache)
    System.delete_env("BEAM_COM_CXX")

    tar = Path.join(tmp_dir, "cxx.tar")

    files = [
      {~c"bin/clang.com", "MZ" <> @zeros <> "end" <> @zeros},
      {~c"include/c++/__type_traits/is_same.h", "// is_same\n"},
      {~c"empty", ""}
    ]

    :ok = :erl_tar.create(tar, files)
    data = IO.iodata_to_binary(:zstd.compress(File.read!(tar)))
    sum = Base.encode16(:crypto.hash(:sha256, data), case: :lower)

    pin = %{
      url: ~c"http://127.0.0.1:1/",
      name: ~c"cxx-1-test.tar.zst",
      size: byte_size(data),
      sha256: String.to_charlist(sum)
    }

    file = Path.join(tmp_dir, "cxx.tar.zst")
    File.write!(file, data)
    dir = Path.join(cache, "cxx-" <> binary_part(sum, 0, 16))
    %{pin: pin, data: data, archive: String.to_charlist(file), dir: dir, files: files}
  end

  # A server of one file on 127.0.0.1. It sends {:request, path} for each one.
  defp serve(data) do
    test = self()
    {:ok, listen} = :gen_tcp.listen(0, [:binary, active: false, ip: {127, 0, 0, 1}])
    {:ok, port} = :inet.port(listen)
    pid = spawn_link(fn -> accept(listen, test, data) end)
    on_exit(fn -> Process.exit(pid, :kill) end)
    ~c"http://127.0.0.1:#{port}/"
  end

  defp accept(listen, test, data) do
    {:ok, socket} = :gen_tcp.accept(listen)
    {:ok, request} = :gen_tcp.recv(socket, 0)
    send(test, {:request, request |> String.split(" ") |> Enum.at(1)})
    head = "HTTP/1.1 200 OK\r\ncontent-length: #{byte_size(data)}\r\nconnection: close\r\n\r\n"
    :ok = :gen_tcp.send(socket, [head, data])
    :gen_tcp.close(socket)
    accept(listen, test, data)
  end

  defp error(pin, from) do
    assert {:error, why} = :beam_com_cxx.get(pin, from)
    to_string(why)
  end

  test "get/2: a file of the disk", %{pin: pin, archive: file, dir: dir, files: files} do
    assert {:ok, vars} = :beam_com_cxx.get(pin, file)
    assert String.to_charlist(dir) == :proplists.get_value(~c"BEAM_COM_CXX_DIR", vars)

    for {name, data} <- files, do: assert(data == File.read!(Path.join(dir, name)))
    clang = File.stat!(Path.join(dir, "bin/clang.com"))
    assert Bitwise.band(clang.mode, 0o777) == 0o755

    # The headers of a NIF, as files.
    erl = :proplists.get_value(~c"BEAM_COM_CXX_ERL", vars)
    assert File.read!(Path.join(erl, "erl_nif.h")) =~ "ERL_NIF_INIT"

    # Only the compiler and the headers are in the cache, no part of a build.
    assert [Path.basename(erl), Path.basename(dir)] |> Enum.sort() ==
             File.ls!(Path.dirname(dir)) |> Enum.sort()

    # The next time, the cache has it.
    assert {:ok, vars} == :beam_com_cxx.get(pin, ~c"/no/such/file")
    assert {:ok, vars} == :beam_com_cxx.get(pin, ~c"0")
  end

  test "get/2: one download for two builds", %{pin: pin, data: data} do
    pin = %{pin | url: serve(data)}

    text =
      capture_io(:stderr, fn ->
        results =
          for(_ <- 1..3, do: Task.async(fn -> :beam_com_cxx.get(pin, false) end))
          |> Task.await_many(30_000)

        assert [{:ok, vars}, {:ok, vars}, {:ok, vars}] = results
      end)

    assert text =~
             "the code of a NIF needs clang, the C++ compiler. Getting it one time (0 MB): http:"

    assert_received {:request, "/cxx-1-test.tar.zst"}
    refute_received {:request, _}
  end

  test "get/2: errors", %{pin: pin, data: data, archive: file, dir: dir} do
    assert error(pin, ~c"0") ==
             "it needs clang, the C++ compiler, and BEAM_COM_CXX=0 turns it off"

    assert error(pin, ~c"/no/such/file") =~ "BEAM_COM_CXX: /no/such/file: no such file"

    # Another file: nothing of it goes into the cache.
    File.write!(file, data <> "x")
    assert error(pin, file) =~ "the file has the SHA-256 "

    # No network, a larger file, and a changed file.
    capture_io(:stderr, fn ->
      text = error(pin, false)

      assert text =~
               "it needs clang, the C++ compiler, and beam.com did not get it (http://127.0.0.1:1/"

      assert text =~
               "You can get the file http://127.0.0.1:1/cxx-1-test.tar.zst on another computer: " <>
                 "BEAM_COM_CXX=FILE gives it to beam.com"

      assert error(%{pin | url: serve(data <> "x")}, false) =~ "has more than"
      <<_, rest::binary>> = data
      assert error(%{pin | url: serve("x" <> rest)}, false) =~ "the file has the SHA-256 "
    end)

    refute File.exists?(dir)
  end

  test "failed/0: the next beam.com can get the file", %{pin: pin, archive: file} do
    refute :beam_com_cxx.failed()
    error(pin, ~c"0")
    refute :beam_com_cxx.failed()
    assert {:ok, _} = :beam_com_cxx.get(pin, file)
    refute :beam_com_cxx.failed()

    other = %{pin | sha256: :lists.duplicate(64, ?0)}
    capture_io(:stderr, fn -> error(other, false) end)
    assert :beam_com_cxx.failed()
    # The build has a part with no C++ code, also when a later get works.
    assert {:ok, _} = :beam_com_cxx.get(pin, file)
    assert :beam_com_cxx.failed()
  end

  test "unpack/2: another build made the folder", %{data: data, dir: dir} do
    dir = String.to_charlist(dir)
    assert :ok == :beam_com_cxx.unpack(data, dir)
    assert :ok == :beam_com_cxx.unpack(data, dir)
    assert [Path.basename(dir)] == File.ls!(Path.dirname(dir))
  end

  test "cpu/2: the file for the computer" do
    assert ~c"x86_64" == :beam_com_cxx.cpu({:unix, :linux}, ~c"x86_64-pc-linux-gnu")
    assert ~c"aarch64" == :beam_com_cxx.cpu({:unix, :darwin}, ~c"aarch64-pc-linux-gnu")
    # clang for x86_64 runs on Windows on ARM64 too.
    assert ~c"x86_64" == :beam_com_cxx.cpu({:unix, :windows}, ~c"aarch64-pc-linux-gnu")
  end

  test "get/0 and env/0: the pin of this beam.com" do
    # With no compiler in the cache, and no download.
    assert [] == :beam_com_cxx.env()
    System.put_env("BEAM_COM_CXX", "0")

    assert {:error, ~c"it needs clang, the C++ compiler, and BEAM_COM_CXX=0" ++ _} =
             :beam_com_cxx.get()
  end
end
