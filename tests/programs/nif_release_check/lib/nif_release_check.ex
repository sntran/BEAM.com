defmodule NifReleaseCheck do
  @moduledoc """
  One call of the NIF of each package of the project. Each package gives
  the line "nif_release_check: NAME: ok", or an error that stops the
  program. The program then exits (config/runtime.exs).
  """
  use Application

  @impl true
  def start(_type, _args) do
    {:ok, [_ | _]} = Tiktoken.encode("gpt-4", "hello world")
    IO.puts("nif_release_check: tiktoken: ok")

    {:ok, db} = :esqlite3.open(~c":memory:")
    [[42]] = :esqlite3.q(db, "SELECT 40 + 2")
    IO.puts("nif_release_check: esqlite: ok")

    # A terminal in memory.
    terminal = ExRatatui.init_test_terminal(20, 2)
    true = is_reference(terminal)
    IO.puts("nif_release_check: ex_ratatui: ok")

    if Application.fetch_env!(:nif_release_check, :exit), do: spawn(&System.stop/0)
    Supervisor.start_link([], strategy: :one_for_one)
  end
end
