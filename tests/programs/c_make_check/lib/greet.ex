defmodule CMakeCheck.Greet do
  @moduledoc false
  @on_load :load

  def load, do: :erlang.load_nif(:filename.join(:code.priv_dir(:c_make_check), ~c"greet_nif"), 0)
  def greet, do: :erlang.nif_error(:not_loaded)
end
