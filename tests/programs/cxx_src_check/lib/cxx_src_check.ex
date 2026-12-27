defmodule CxxSrcCheck do
  @moduledoc false
  use Application

  @text String.duplicate("beam ", 1000)

  @parts %{
    constructors: "abcd",
    exceptions: "deep 21, nested 5 in 5",
    exception_ptr: "out_of_range",
    no_memory: "bad_alloc",
    classes: "3 Both bad_cast",
    threads: "108 28 10",
    first_use: "4 1",
    waits: "timeout shared async",
    streams: "0xff 3.142 ****42 2577.000   42|ab  |0xff|1e+100",
    files: "hello 12 3 8 none",
    library: "value 1608637542 1999 random string bad_any_cast",
    c_library: "-97.500000 0.1 wide binomial exchanged 8",
    language: "123end 6 3628800 142030248437391 583210722 374"
  }

  # Each line ends with "ok", and the last line is "cxx_src_check: ok".
  def start(_type, _args) do
    parts = CxxSrcCheck.Nif.run(System.tmp_dir!())

    for {name, want} <- @parts do
      check("C++: #{name}", fn -> parts[name] == want || (IO.inspect(parts[name]) && false) end)
    end

    check("C with integers of 128 bits", fn ->
      CxxSrcCheck.Wide.multiply(0xFFFFFFFFFFFFFFFF, 3) == {2, 4_294_967_286}
    end)

    check("C with complex numbers", fn -> CxxSrcCheck.Wide.root(-3.0, 4.0) == {1.0, 2.0} end)

    check("snappyer", fn ->
      {:ok, data} = :snappyer.compress(@text)
      byte_size(data) < 1000 and {:ok, @text} == :snappyer.decompress(data)
    end)

    check("stringprep", fn -> :stringprep.nodeprep("JúLIET") == "júliet" end)

    check("simdjsone", fn ->
      map = %{
        "a" => [1, 2.5, :null, true],
        "b" => %{"text" => "é\n"},
        "c" => Enum.to_list(1..500)
      }

      json = IO.iodata_to_binary(:simdjson.encode(map))
      :simdjson.decode(json, [:return_maps]) == map and bad_json?()
    end)

    IO.puts("cxx_src_check: ok")
    spawn(fn -> System.stop(0) end)
    Supervisor.start_link([], strategy: :one_for_one)
  end

  # The parser of simdjson gives an error, not a crash.
  defp bad_json? do
    :simdjson.decode(~s({"a": [1, 2)) && false
  rescue
    _ -> true
  catch
    _, _ -> true
  end

  defp check(name, fun) do
    result = fun.()
    IO.puts("cxx_src_check: #{name}: #{if result, do: "ok", else: "failed"}")
    result || System.halt(1)
  end
end
