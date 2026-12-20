# A Mix project with eight packages that have a NIF, for beam.com with no
# custom build (tests/run.sh, tests/run.ps1, docs/NIFS.md):
#
#   - esqlite, exqlite, bcrypt_elixir and argon2_elixir: linked NIFs.
#   - picosat_elixir: native NIF objects (FILE_NIFS of scripts/steps.sh).
#   - vix (elixir_make), rusty_csv and ex_pdfium (rustler_precompiled):
#     the precompiled NIF libraries of the packages.
#
# NIF_DEPS_CHECK_OMIT names the packages to leave out, separated by
# spaces. On an Intel Mac, tests/run.sh leaves out vix and ex_pdfium:
# their builds for macOS need frameworks of macOS, and vix calls its NIF
# while it compiles, so the compile of the project stops.
#
# CI also makes the program of -o of this project one time, on Linux,
# and runs it on each system, also on an Intel Mac (build.yml).
defmodule NifDepsCheck.MixProject do
  use Mix.Project

  def project do
    [
      app: :nif_deps_check,
      version: "0.1.0",
      elixir: "~> 1.18",
      deps: deps(),
      escript: [main_module: NifDepsCheck]
    ]
  end

  def application, do: [extra_applications: [:logger]]

  defp deps do
    omit = String.split(System.get_env("NIF_DEPS_CHECK_OMIT", ""))
    Enum.reject(all_deps(), fn {name, _} -> Atom.to_string(name) in omit end)
  end

  defp all_deps do
    [
      {:esqlite, "0.8.9"},
      {:exqlite, "0.43.0"},
      {:bcrypt_elixir, "4.0.0"},
      {:argon2_elixir, "5.0.0"},
      {:picosat_elixir, "0.2.3"},
      {:vix, "0.44.0"},
      {:rusty_csv, "0.5.0"},
      {:ex_pdfium, "0.7.0"}
    ]
  end
end
