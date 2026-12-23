defmodule CMakeCheck do
  @moduledoc false
  use Application

  @text String.duplicate("beam ", 1000)

  # Each line ends with "ok", and the last line is "c_make_check: ok".
  def start(_type, _args) do
    check("the Makefile of the project", fn -> CMakeCheck.Greet.greet() == "hello from make" end)

    check("brotli", fn ->
      {:ok, data} = :brotli.encode(@text)
      byte_size(data) < 100 and {:ok, @text} == :brotli.decode(data)
    end)

    check("lz4", fn ->
      {:ok, data} = :lz4.pack(@text)
      byte_size(data) < 100 and {:ok, @text} == :lz4.unpack(data)
    end)

    check("cmark", fn ->
      Cmark.to_html("*a* **b**") == "<p><em>a</em> <strong>b</strong></p>\n"
    end)

    check("sha3", fn -> {:ok, :crypto.hash(:sha3_256, @text)} == :sha3.hash(256, @text) end)
    IO.puts("c_make_check: ok")
    spawn(fn -> System.stop(0) end)
    Supervisor.start_link([], strategy: :one_for_one)
  end

  defp check(name, fun) do
    result = fun.()
    IO.puts("c_make_check: #{name}: #{if result, do: "ok", else: "failed"}")
    result || System.halt(1)
  end
end
