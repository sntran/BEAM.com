defmodule EdgeDepsCheck do
  @moduledoc """
  Two Hex packages with a NIF as main dependencies, natively and at the
  edge: lazy_html (its precompiled library natively, a library in
  WebAssembly of beam.com at the edge) and exqlite (the linked NIF
  natively, the SQL of the host at the edge).

      ./beam.com tests/programs/edge_deps_check -o edge_deps_check.com
      ./edge_deps_check.com
      ./beam.com tests/programs/edge_deps_check -o DIR --target wasm32
      node tests/host/boot_app_com.mjs DIR edge_deps_check.com --sql \\
          --expect 'edge_deps_check: ok'

  Each check writes a line, and the last line is "edge_deps_check: ok".
  """
  use Application

  @impl true
  def start(_type, _args) do
    spawn(fn ->
      ok = [:lazy_html, :exqlite] |> Enum.map(&check/1) |> Enum.all?()
      IO.puts("edge_deps_check: #{if ok, do: "ok", else: "failed"}")
      System.halt(if ok, do: 0, else: 1)
    end)

    Supervisor.start_link([], strategy: :one_for_one)
  end

  defp check(name) do
    :ok = run(name)
    IO.puts("edge_deps_check: #{name}: ok")
    true
  rescue
    e -> failed(name, Exception.message(e))
  catch
    kind, reason -> failed(name, inspect({kind, reason}))
  end

  defp failed(name, text) do
    IO.puts("edge_deps_check: #{name}: failed: #{text}")
    false
  end

  defp run(:lazy_html) do
    html = LazyHTML.from_fragment(~s(<ul><li class="a">x &amp; y</li><li>z</li></ul>))
    "x & y" = html |> LazyHTML.query("li.a") |> LazyHTML.text()
    ["x & y", "z"] = html |> LazyHTML.query("li") |> Enum.map(&LazyHTML.text/1)
    :ok
  end

  # A text that is not UTF-8: SQLite takes it, and the same bytes come
  # back, also as the value of a search.
  defp run(:exqlite) do
    {:ok, conn} = Exqlite.start_link(database: ":memory:", pool_size: 1)
    query = fn sql, params -> Exqlite.query!(conn, sql, params).rows end
    query.("CREATE TABLE t (id INTEGER PRIMARY KEY, name TEXT)", [])

    names = ["text", "Sơn", <<0xFF, 0xFE, "a">>, <<"caf", 0xE9>>, <<0xE1, 0xBB>>]
    for name <- names, do: query.("INSERT INTO t (name) VALUES (?)", [name])

    ^names = List.flatten(query.("SELECT name FROM t ORDER BY id", []))

    for {name, id} <- Enum.with_index(names, 1),
        do: [[^id]] = query.("SELECT id FROM t WHERE name = ?", [name])

    [] = query.("SELECT id FROM t WHERE name = ?", [<<"te", 0x80>>])
    :ok
  end
end
