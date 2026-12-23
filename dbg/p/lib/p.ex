defmodule P do
  use Application
  def start(_, _) do
    IO.puts("siphash: #{SipHash.hash!("0123456789ABCDEF", "hello")}")
    Supervisor.start_link([], strategy: :one_for_one)
  end
end
