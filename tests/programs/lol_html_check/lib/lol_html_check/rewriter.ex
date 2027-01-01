defmodule LolHtmlCheck.Rewriter do
  @moduledoc """
  A small HTMLRewriter with handlers in Elixir.

  The NIF gives the output in parts. An element that a selector finds is an
  event `{:element, id, tag, attributes}` before the bytes of its start tag,
  and `{:end_tag, id}` is the event before the bytes of its end tag. So no
  code of Rust waits for a handler, and a handler can do all that a process
  can do. This also works in WebAssembly, which has no threads.

  A handler gets a map with the keys `:tag` and `:attributes`, and gives it
  back with new attributes, or with the key `:append` (HTML before the end
  tag) or `:remove` (true).
  """
  alias LolHtmlCheck.Native

  defstruct [:native, :handlers, start: nil, open: [], removed: 0]

  def new(rules) do
    {selectors, handlers} = Enum.unzip(rules)
    handlers = handlers |> Enum.with_index(&{&2, &1}) |> Map.new()
    %__MODULE__{native: Native.new(selectors), handlers: handlers}
  end

  @doc "The output for one chunk of the input, and the next state."
  def write(rewriter, chunk), do: parts(Native.write(rewriter.native, chunk), rewriter, [])

  @doc "The last output."
  def finish(rewriter), do: rewriter.native |> Native.finish() |> parts(rewriter, []) |> elem(0)

  defp parts([], rewriter, out), do: {Enum.reverse(out), rewriter}

  # Two selectors can find one element: the second handler gets the element
  # of the first one.
  defp parts([{:element, id, tag, attributes} | rest], rewriter, out) do
    {element, ids} = rewriter.start || {%{tag: tag, attributes: attributes}, []}
    element = rewriter.handlers[id].(element)
    parts(rest, %{rewriter | start: {element, [id | ids]}}, out)
  end

  defp parts([{:end_tag, id} | rest], rewriter, out) do
    {{^id, element}, open} = List.keytake(rewriter.open, id, 0)
    rewriter = %{rewriter | open: open}

    cond do
      element[:remove] ->
        # The next part is the end tag of the removed element.
        [_end_tag | rest] = rest
        parts(rest, %{rewriter | removed: rewriter.removed - 1}, out)

      rewriter.removed == 0 and element[:append] ->
        parts(rest, rewriter, [element.append | out])

      true ->
        parts(rest, rewriter, out)
    end
  end

  # The start tag of an element with an event.
  defp parts([bytes | rest], %{start: {element, [id | _]}} = rewriter, out) do
    removed = rewriter.removed + if(element[:remove], do: 1, else: 0)
    tag = if removed == 0, do: [start_tag(element, bytes)], else: []
    open = [{id, element} | rewriter.open]
    parts(rest, %{rewriter | start: nil, open: open, removed: removed}, tag ++ out)
  end

  defp parts([bytes | rest], %{removed: 0} = rewriter, out),
    do: parts(rest, rewriter, [bytes | out])

  defp parts([_bytes | rest], rewriter, out), do: parts(rest, rewriter, out)

  defp start_tag(%{changed: true} = element, _bytes) do
    attributes =
      for {name, value} <- element.attributes, do: [" ", name, "=\"", quote_value(value), "\""]

    ["<", element.tag, attributes, ">"]
  end

  defp start_tag(_element, bytes), do: bytes

  defp quote_value(value), do: String.replace(value, "\"", "&quot;")

  @doc "For a handler: the element with the attribute."
  def set_attribute(element, name, value) do
    attributes = List.keystore(element.attributes, name, 0, {name, value})
    Map.merge(element, %{attributes: attributes, changed: true})
  end
end
