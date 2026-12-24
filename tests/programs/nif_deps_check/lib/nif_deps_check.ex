defmodule NifDepsCheck do
  @moduledoc """
  One call of the NIF of each package. Each package gives the line
  "nif_deps_check: NAME: ok", or "nif_deps_check: NAME: failed" and the
  error. A package that is not in the project (a copy of the project
  with fewer deps) gives "nif_deps_check: NAME: skip". The last line
  gives the count of the packages that work, of the packages in the
  project.
  """

  def main(_args) do
    results = for {name, module, fun} <- checks(), do: check(name, module, fun)
    present = Enum.reject(results, &(&1 == :skip))
    IO.puts("nif_deps_check: #{Enum.count(present, & &1)} of #{length(present)} work")
  end

  # Each package: its name, a module of it, and the check, which gets the
  # module. The modules come from their names at run time, so a package
  # that the project leaves out gives no warning when the project compiles.
  defp checks do
    [
      {"esqlite", :esqlite3,
       fn m ->
         {:ok, db} = m.open(~c":memory:")
         [[2]] = m.q(db, "select 1 + 1")
       end},
      {"exqlite", "Exqlite.Sqlite3",
       fn m ->
         {:ok, db} = m.open(":memory:")
         {:ok, st} = m.prepare(db, "select 40 + 2")
         {:row, [42]} = m.step(db, st)
       end},
      {"bcrypt_elixir", "Bcrypt",
       fn m -> true = m.verify_pass("secret", m.hash_pwd_salt("secret", log_rounds: 4)) end},
      {"argon2_elixir", "Argon2",
       fn m ->
         true = m.verify_pass("secret", m.hash_pwd_salt("secret", t_cost: 1, m_cost: 8))
       end},
      {"picosat_elixir", "Picosat", fn m -> {:ok, [-1, 2]} = m.solve([[1, 2], [-1]]) end},
      {"vix", "Vix.Vips.Operation",
       fn m ->
         {:ok, img} = m.black(8, 8)
         image = module("Vix.Vips.Image")
         {:ok, <<0x89, "PNG", _::binary>>} = image.write_to_buffer(img, ".png")
       end},
      {"rusty_csv", "RustyCSV.RFC4180", fn m -> [["1", "2"]] = m.parse_string("a,b\n1,2\n") end},
      {"ex_pdfium", "ExPdfium",
       fn m ->
         {:ok, doc} = m.open(pdf())
         {:ok, 1} = m.page_count(doc)
       end}
    ]
  end

  defp module(name) when is_atom(name), do: name
  defp module(name), do: Module.concat([name])

  # true, false, or :skip when the package is not in the project.
  defp check(name, module, fun) do
    m = module(module)

    if Code.ensure_loaded?(m) do
      run(name, m, fun)
    else
      IO.puts("nif_deps_check: #{name}: skip")
      :skip
    end
  end

  defp run(name, m, fun) do
    fun.(m)
    IO.puts("nif_deps_check: #{name}: ok")
    true
  rescue
    e ->
      text = Exception.format(:error, e, __STACKTRACE__) |> String.slice(0, 600)
      IO.puts("nif_deps_check: #{name}: failed: #{text}")
      false
  catch
    kind, reason ->
      IO.puts("nif_deps_check: #{name}: failed: #{inspect({kind, reason}, limit: 20)}")
      false
  end

  # A PDF of one empty page, with a correct table of the objects.
  defp pdf do
    objs = [
      "<< /Type /Catalog /Pages 2 0 R >>",
      "<< /Type /Pages /Kids [3 0 R] /Count 1 >>",
      "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 100 100] >>"
    ]

    {body, offsets} =
      objs
      |> Enum.with_index(1)
      |> Enum.reduce({"%PDF-1.4\n", []}, fn {o, i}, {acc, offs} ->
        {acc <> "#{i} 0 obj\n#{o}\nendobj\n", [byte_size(acc) | offs]}
      end)

    table =
      offsets
      |> Enum.reverse()
      |> Enum.map_join(fn off -> String.pad_leading("#{off}", 10, "0") <> " 00000 n \n" end)

    body <>
      "xref\n0 4\n0000000000 65535 f \n" <>
      table <>
      "trailer\n<< /Size 4 /Root 1 0 R >>\nstartxref\n#{byte_size(body)}\n%%EOF\n"
  end
end
