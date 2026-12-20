defmodule NifDepsCheck do
  @moduledoc """
  One call of the NIF of each package. Each package gives the line
  "nif_deps_check: NAME: ok", or "nif_deps_check: NAME: failed" and the
  error. The last line gives the count of the packages that work.
  """

  def main(_args) do
    results = [
      check("esqlite", fn ->
        {:ok, db} = :esqlite3.open(~c":memory:")
        [[2]] = :esqlite3.q(db, "select 1 + 1")
      end),
      check("exqlite", fn ->
        {:ok, db} = Exqlite.Sqlite3.open(":memory:")
        {:ok, st} = Exqlite.Sqlite3.prepare(db, "select 40 + 2")
        {:row, [42]} = Exqlite.Sqlite3.step(db, st)
      end),
      check("bcrypt_elixir", fn ->
        true = Bcrypt.verify_pass("secret", Bcrypt.hash_pwd_salt("secret", log_rounds: 4))
      end),
      check("argon2_elixir", fn ->
        true = Argon2.verify_pass("secret", Argon2.hash_pwd_salt("secret", t_cost: 1, m_cost: 8))
      end),
      check("picosat_elixir", fn ->
        {:ok, [-1, 2]} = Picosat.solve([[1, 2], [-1]])
      end),
      check("vix", fn ->
        {:ok, img} = Vix.Vips.Operation.black(8, 8)
        {:ok, <<0x89, "PNG", _::binary>>} = Vix.Vips.Image.write_to_buffer(img, ".png")
      end),
      check("rusty_csv", fn ->
        [["1", "2"]] = RustyCSV.RFC4180.parse_string("a,b\n1,2\n")
      end),
      check("ex_pdfium", fn ->
        {:ok, doc} = ExPdfium.open(pdf())
        {:ok, 1} = ExPdfium.page_count(doc)
      end)
    ]

    IO.puts("nif_deps_check: #{Enum.count(results, & &1)} of #{length(results)} work")
  end

  defp check(name, fun) do
    fun.()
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
