defmodule LolHtmlCheck.Application do
  @moduledoc """
  The checks of lol_html in a NIF of Rust: the same lines natively and at
  the edge. The program stops after them.
  """
  use Application
  alias LolHtmlCheck.Rewriter

  @html "<!DOCTYPE html><p class='a'>Hi <a href=\"/x?a=1&amp;b=2\">the <b>link</b></a>" <>
          "<br><a name=x>no</a></p><div>ä€<script>if (a < b) {}</script></div>"

  @rules [
    {"a[href]", &__MODULE__.link/1},
    {"script", &__MODULE__.remove/1}
  ]

  @expected "<!DOCTYPE html><p class='a'>Hi <a href=\"/x?a=1&amp;b=2\" rel=\"nofollow\">" <>
              "the <b>link</b> (/x?a=1&amp;b=2)</a><br><a name=x>no</a></p><div>ä€</div>"

  def link(element) do
    {"href", href} = List.keyfind(element.attributes, "href", 0)

    # A handler is code of Elixir: it can call another process.
    text = Task.await(Task.async(fn -> " (" <> href <> ")" end))
    element |> Rewriter.set_attribute("rel", "nofollow") |> Map.put(:append, text)
  end

  def remove(element), do: Map.put(element, :remove, true)

  @impl true
  def start(_type, _args) do
    check("one chunk", rewrite([@html]))

    # Each position of the input as the border of two chunks.
    for n <- 0..byte_size(@html) do
      <<first::binary-size(^n), second::binary>> = @html
      check("two chunks at #{n}", rewrite([first, second]))
    end

    check("one byte in each chunk", rewrite(for <<byte <- @html>>, do: <<byte>>))

    page = String.duplicate("<div><a href=\"/item\">An item</a> and a text</div>\n", 2_000)
    {us, out} = :timer.tc(fn -> rewrite([page]) end)
    true = length(String.split(out, "rel=\"nofollow\"")) == 2_001
    IO.puts("lol_html_check: 2000 links in #{div(us, 1000)} ms")

    IO.puts("lol_html_check: ok")
    System.halt(0)
  end

  defp rewrite(chunks) do
    {out, rewriter} = Enum.flat_map_reduce(chunks, Rewriter.new(@rules), &Rewriter.write(&2, &1))
    IO.iodata_to_binary([out, Rewriter.finish(rewriter)])
  end

  defp check(_name, @expected), do: :ok

  defp check(name, other) do
    IO.puts("lol_html_check: #{name}: #{inspect(other)}")
    System.halt(1)
  end
end
