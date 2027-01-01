defmodule LolHtmlCheck.Native do
  @moduledoc """
  The NIF: lol_html, with no call from Rust into Elixir. build.sh makes the
  builds, and the CI job serves them at this URL.
  """
  use RustlerPrecompiled,
    otp_app: :lol_html_check,
    crate: "lol_html_check",
    base_url: "http://127.0.0.1:18098/files",
    version: "0.1.0",
    nif_versions: ["2.15"],
    targets: ~w(x86_64-unknown-linux-gnu wasm32-wasip1)

  def new(_selectors), do: :erlang.nif_error(:nif_not_loaded)
  def write(_rewriter, _chunk), do: :erlang.nif_error(:nif_not_loaded)
  def finish(_rewriter), do: :erlang.nif_error(:nif_not_loaded)
end
