# A Mix project with 17 popular Hex packages that have a precompiled NIF
# library (rustler_precompiled, or elixir_make with a precompiler), for
# beam.com with no custom build (tests/run.sh, tests/run.ps1,
# docs/NIFS.md). lib/nif_top_check.ex calls the NIF of each one.
#
# CI runs the project on each system, and also makes the program of -o of
# it one time, on Linux, and runs it on each system (build.yml).
defmodule NifTopCheck.MixProject do
  use Mix.Project

  def project do
    [
      app: :nif_top_check,
      version: "0.1.0",
      elixir: "~> 1.18",
      deps: deps(),
      escript: [main_module: NifTopCheck]
    ]
  end

  def application, do: [extra_applications: [:logger]]

  defp deps do
    [
      {:adbc, "0.12.1"},
      {:autumn, "0.7.0"},
      {:duckdbex, "0.7.2"},
      {:ex_keccak, "0.7.8"},
      {:ex_ratatui, "0.21.0"},
      {:ex_secp256k1, "0.8.0"},
      {:explorer, "0.14.0"},
      # adbc asks for fine 0.1 and lazy_html for fine 0.2: a library of
      # C++ headers for the compile of a NIF. The precompiled NIFs need
      # no compile.
      {:fine, "~> 0.2", override: true},
      # resvg 0.6.0 asks for rustler_precompiled 0.8, and mjml for 0.10.
      {:rustler_precompiled, "~> 0.10.1", override: true},
      # tiktoken asks for rustler 0.36, and explorer for 0.38.
      {:rustler, "~> 0.38", override: true},
      {:html5ever, "0.18.1"},
      {:lazy_html, "0.1.17"},
      {:mdex, "0.15.3"},
      {:mjml, "6.1.0"},
      {:resvg, "0.6.0"},
      {:tiktoken, "0.4.2"},
      {:tokenizers, "0.5.2"},
      {:typst, "0.4.7"},
      {:vix, "0.46.0"},
      {:wasmex, "0.18.1"}
    ]
  end
end
