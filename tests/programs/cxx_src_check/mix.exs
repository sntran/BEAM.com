# C++ code that beam.com compiles itself (docs/NIFS.md, "C++ code"), with
# the clang that it downloads one time: c_src/cxx_nif.cc of this project, and
# packages of Hex. c_src/wide_nif.c is C code that needs clang. snappyer and stringprep have port_specs, and simdjsone
# has a Makefile. simdjsone is JSON with the vector instructions of the CPU.
#
#   beam.com tests/programs/cxx_src_check
#   beam.com tests/programs/cxx_src_check -o cxx_src_check.com
defmodule CxxSrcCheck.MixProject do
  use Mix.Project

  def project do
    [app: :cxx_src_check, version: "1.0.0", elixir: "~> 1.18", deps: deps()]
  end

  def application, do: [extra_applications: [:logger], mod: {CxxSrcCheck, []}]

  defp deps do
    [{:snappyer, "1.2.10"}, {:stringprep, "1.0.34"}, {:simdjsone, "0.5.0"}]
  end
end
