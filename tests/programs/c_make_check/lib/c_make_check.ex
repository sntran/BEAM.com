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

    check("picosat_elixir", fn ->
      # 6 pigeons, 5 holes, and one pigeon in each hole: no answer.
      var = fn pigeon, hole -> pigeon * 5 + hole end
      each = for p <- 0..5, do: for(h <- 1..5, do: var.(p, h))
      one = for h <- 1..5, p <- 0..5, q <- 0..5, p < q, do: [-var.(p, h), -var.(q, h)]

      Picosat.solve(each ++ one) == {:error, :unsatisfiable} and
        Picosat.solve([[1, 2], [-1]]) == {:ok, [-1, 2]}
    end)

    check("esqlite", fn ->
      {:ok, db} = :esqlite3.open(~c":memory:")
      :ok = :esqlite3.exec(db, "create table t (a integer, b text)")
      for i <- 1..100, do: [] = :esqlite3.q(db, "insert into t values (?1, ?2)", [i, @text])

      [[5050, 500_000]] == :esqlite3.q(db, "select sum(a), sum(length(b)) from t")
    end)

    # The C code of siphash is for a long of 64 bits: a warning of beam.com
    # tells that the results at the edge are wrong.
    if not String.starts_with?("#{:erlang.system_info(:system_architecture)}", "wasm32") do
      check("siphash", fn ->
        SipHash.hash!("0123456789ABCDEF", "hello") == 4_402_678_656_023_170_274
      end)
    end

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
