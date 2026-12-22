defmodule EdgeDepsCheck.MixProject do
  use Mix.Project

  def project do
    [app: :edge_deps_check, version: "1.0.0", elixir: "~> 1.18", deps: deps()]
  end

  def application do
    [mod: {EdgeDepsCheck, []}, extra_applications: [:logger]]
  end

  # beam.com has the NIF library in WebAssembly of lazy_html 0.1.16 for
  # the edge, and links the NIF of exqlite 0.43.0. Keep these versions.
  defp deps do
    [{:lazy_html, "0.1.16"}, {:exqlite, "0.43.0"}]
  end
end
