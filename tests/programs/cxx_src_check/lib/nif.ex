defmodule CxxSrcCheck.Nif do
  @moduledoc false
  @on_load :load

  def load, do: :erlang.load_nif(:filename.join(:code.priv_dir(:cxx_src_check), ~c"cxx_nif"), 0)

  def run(_dir), do: :erlang.nif_error(:not_loaded)
end
