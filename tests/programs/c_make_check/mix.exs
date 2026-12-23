# C code with a Makefile that beam.com compiles itself (docs/NIFS.md, "C
# code of a project"): c_src/Makefile of this project, with elixir_make,
# and packages of Hex: lz4, brotli and sha3 run make in a hook of rebar3,
# cmark and picosat_elixir use elixir_make, and siphash has its own compiler
# of Mix that runs make. The .app file of lz4 0.2.4 says 0.2.2.
#
# esqlite has port_specs in rebar.config.script. beam.com has a native NIF
# of esqlite, so only the library for the edge comes from the C code of the
# package.
#
#   beam.com tests/programs/c_make_check
#   beam.com tests/programs/c_make_check -o c_make_check.com
defmodule CMakeCheck.MixProject do
  use Mix.Project

  def project do
    [
      app: :c_make_check,
      version: "1.0.0",
      elixir: "~> 1.18",
      compilers: [:elixir_make] ++ Mix.compilers(),
      make_cwd: "c_src",
      make_env: fn -> %{"GREETING" => "hello from make"} end,
      deps: deps()
    ]
  end

  def application, do: [extra_applications: [:logger, :crypto], mod: {CMakeCheck, []}]

  defp deps do
    [
      {:elixir_make, "~> 0.9", runtime: false},
      {:lz4, "~> 0.2.2"},
      {:brotli, "0.3.4"},
      {:cmark, "0.10.0"},
      {:sha3, "2.0.0"},
      {:picosat_elixir, "0.2.3"},
      {:esqlite, "0.10.1"},
      {:siphash, "3.2.0"}
    ]
  end
end
