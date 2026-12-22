# A Mix project that Mix itself builds (config/runtime.exs), with packages
# whose NIF needs help of beam.com in the build of Mix (tests/run.sh,
# tests/run.ps1, docs/NIFS.md):
#   - tiktoken needs the package rustler, whose module Rustler runs cargo.
#   - ex_ratatui calls Rustler.Compiler.compile_crate/3 itself.
#   - esqlite is a package of rebar3 whose plugin pc runs a compiler of C.
#     Its NIF is linked into beam.com. nif_deps_check has the older
#     version 0.8.9, which uses the same linked NIF.
defmodule NifReleaseCheck.MixProject do
  use Mix.Project

  def project do
    [
      app: :nif_release_check,
      version: "0.1.0",
      elixir: "~> 1.18",
      deps: [
        {:esqlite, "0.10.1"},
        {:ex_ratatui, "0.21.0"},
        {:rustler, "~> 0.38", override: true},
        {:tiktoken, "0.4.2"}
      ]
    ]
  end

  def application, do: [mod: {NifReleaseCheck, []}, extra_applications: [:logger]]
end
