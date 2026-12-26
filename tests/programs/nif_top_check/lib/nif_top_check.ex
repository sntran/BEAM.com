defmodule NifTopCheck do
  @moduledoc """
  One call of the NIF of each of 17 popular Hex packages with a
  precompiled NIF library. Each package gives the line
  "nif_top_check: NAME: ok", or "nif_top_check: NAME: failed" and the
  error. A package that is not in the project gives
  "nif_top_check: NAME: skip". The last line gives the count of the
  packages that work, of the packages in the project.

  The line "nif_top_check: explorer over HTTPS" is the result of an HTTPS
  request that the NIF library of explorer makes itself. It needs the
  internet, and it does not count.
  """

  def main(_args) do
    results = for {name, module, fun} <- checks(), do: check(name, module, fun)
    https()
    present = Enum.reject(results, &(&1 == :skip))
    IO.puts("nif_top_check: #{Enum.count(present, & &1)} of #{length(present)} work")
  end

  # Each package: its name, a module of it, and the check, which gets the
  # module. The modules come from their names at run time, so a package
  # that the project leaves out gives no warning when the project compiles.
  defp checks do
    [
      {"adbc", "Adbc.Nif",
       fn m ->
         {:ok, ref} = m.adbc_database_new()
         true = is_reference(ref)
       end},
      {"autumn", "Autumn",
       fn m -> true = ok(m.highlight("1 + 1", language: "elixir")) =~ "<pre" end},
      {"duckdbex", "Duckdbex",
       fn m ->
         {:ok, db} = m.open()
         {:ok, conn} = m.connection(db)
         {:ok, res} = m.query(conn, "SELECT 40 + 2")
         [[42]] = m.fetch_all(res)
       end},
      {"ex_keccak", "ExKeccak",
       fn m ->
         "c5d2460186f7233c927e7db2dcc703c0e500b653ca82273b7bfad8045d85a470" =
           Base.encode16(ok(m.hash_256("")), case: :lower)
       end},
      {"ex_ratatui", "ExRatatui",
       fn m ->
         # A terminal in memory: the tests of CI have no terminal.
         terminal = m.init_test_terminal(20, 2)
         text = struct(module("ExRatatui.Widgets.Paragraph"), text: "hello")
         area = struct(module("ExRatatui.Layout.Rect"), x: 0, y: 0, width: 20, height: 2)
         :ok = m.draw(terminal, [{text, area}])
         true = m.get_buffer_content(terminal) =~ "hello"
       end},
      {"ex_secp256k1", "ExSecp256k1",
       fn m -> <<4, 0x79, 0xBE, _::binary-size(62)>> = ok(m.create_public_key(<<1::256>>)) end},
      {"explorer", "Explorer.Series",
       fn m ->
         6 = [1, 2, 3] |> m.from_list() |> m.sum()

         # Binaries with memory of the library, which its own allocator
         # made. The VM writes them to a file (docs/UPSTREAM.md, C99).
         series = m.from_list(Enum.to_list(1..100_000))
         data = m.to_iovec(series)
         file = Path.join(System.tmp_dir!(), "nif_top_check.#{System.pid()}")
         :ok = File.write(file, data)
         {:ok, written} = File.read(file)
         File.rm!(file)
         true = written == IO.iodata_to_binary(for i <- 1..100_000, do: <<i::64-native>>)
       end},
      {"html5ever", "Html5ever", fn m -> true = inspect(ok(m.parse("<p>hi</p>"))) =~ "hi" end},
      {"lazy_html", "LazyHTML",
       fn m -> "<b>hi</b>" = "<b>hi</b>" |> m.from_fragment() |> m.to_html() end},
      {"mdex", "MDEx", fn m -> true = ok(m.to_html("# Hi")) =~ "<h1>Hi</h1>" end},
      {"mjml", "Mjml",
       fn m ->
         true = ok(m.to_html("<mjml><mj-body><mj-text>hi</mj-text></mj-body></mjml>")) =~ "hi"
       end},
      {"resvg", "Resvg",
       fn m ->
         svg =
           ~s(<svg xmlns="http://www.w3.org/2000/svg" width="8" height="8"><rect width="8" height="8"/></svg>)

         # A list of the bytes of the PNG file.
         <<0x89, "PNG", _::binary>> =
           :erlang.list_to_binary(
             ok(m.svg_string_to_png_buffer(svg, resources_dir: System.tmp_dir!()))
           )
       end},
      {"tiktoken", "Tiktoken", fn m -> [_ | _] = ok(m.encode("gpt-4", "hello world")) end},
      {"tokenizers", "Tokenizers.PreTokenizer",
       fn m ->
         [{"hello", _}, {"world", _}] = ok(m.pre_tokenize(ok(m.whitespace()), "hello world"))
       end},
      {"typst", "Typst", fn m -> "%PDF" <> _ = ok(m.render_to_pdf("= Hello")) end},
      {"vix", "Vix.Vips.Operation",
       fn m ->
         {:ok, img} = m.black(8, 8)
         image = module("Vix.Vips.Image")
         {:ok, <<0x89, "PNG", _::binary>>} = image.write_to_buffer(img, ".png")
       end},
      {"wasmex", "Wasmex",
       fn m ->
         wat = ~s{(module (func (export "add") (param i32 i32) (result i32)
                  local.get 0 local.get 1 i32.add))}
         {:ok, pid} = m.start_link(%{bytes: wat})
         # 60 s, and the time of the call: a slow call is not a call
         # that never ends (OpenBSD).
         t = System.monotonic_time(:millisecond)
         {:ok, [42]} = m.call_function(pid, "add", [40, 2], 60_000)

         IO.puts(
           "nif_top_check: wasmex: the call took #{System.monotonic_time(:millisecond) - t} ms"
         )

         # A call of Elixir from the module, a load outside its memory (a
         # SIGSEGV that wasmtime makes a trap), and unreachable (SIGILL).
         # The module still runs after each trap.
         wat = ~s{(module (import "env" "twice" (func $twice (param i32) (result i32)))
                  (memory 1)
                  (func (export "f") (param i32) (result i32) local.get 0 call $twice)
                  (func (export "load") (param i32) (result i32) local.get 0 i32.load)
                  (func (export "stop") unreachable))}
         imports = %{env: %{twice: {:fn, [:i32], [:i32], fn _context, x -> 2 * x end}}}
         {:ok, pid} = m.start_link(%{bytes: wat, imports: imports})
         {:ok, [42]} = m.call_function(pid, "f", [21], 60_000)
         {:error, _} = m.call_function(pid, "load", [-8], 60_000)
         {:ok, [0]} = m.call_function(pid, "load", [8], 60_000)
         {:error, _} = m.call_function(pid, "stop", [], 60_000)
         {:ok, [42]} = m.call_function(pid, "f", [21], 60_000)
       end}
    ]
  end

  # The library of explorer reads a file of S3 with its own HTTP client
  # (Tokio and rustls), not with OTP: the names of DNS, TCP and the root
  # certificates of the system. The access key does not exist, so the
  # answer 403 of the server shows that the request came to it.
  defp https do
    if present?(:explorer) do
      config = [
        access_key_id: "AKIAIOSFODNN7EXAMPLE",
        secret_access_key: "none",
        region: "us-east-1"
      ]

      frame = module("Explorer.DataFrame")

      text =
        try do
          case frame.from_parquet("s3://nyc-tlc/none.parquet", config: config, lazy: true) do
            {:ok, lazy} -> inspect(frame.collect(lazy))
            error -> inspect(error, printable_limit: 1000)
          end
        rescue
          e -> Exception.message(e)
        end

      result = if text =~ "403", do: "ok", else: "failed: #{String.slice(text, 0, 400)}"
      IO.puts("nif_top_check: explorer over HTTPS: #{result}")
    end
  end

  defp ok({:ok, value}), do: value
  defp ok(value), do: value

  defp module(name), do: Module.concat([name])

  defp present?(app) do
    case Application.load(app) do
      :ok -> true
      {:error, {:already_loaded, _}} -> true
      {:error, _} -> false
    end
  end

  # true, false, or :skip when the package is not in the project. The
  # application of the package tells if it is in the project: a module
  # whose NIF library does not load is not available, and its check fails.
  defp check(name, module, fun) do
    m = module(module)

    if present?(String.to_atom(name)) do
      try do
        fun.(m)
        IO.puts("nif_top_check: #{name}: ok")
        true
      rescue
        e ->
          IO.puts(
            "nif_top_check: #{name}: failed: #{Exception.message(e) |> String.slice(0, 300)}"
          )

          false
      catch
        kind, reason ->
          IO.puts(
            "nif_top_check: #{name}: failed: #{inspect({kind, reason}) |> String.slice(0, 300)}"
          )

          false
      end
    else
      IO.puts("nif_top_check: #{name}: skip")
      :skip
    end
  end
end
