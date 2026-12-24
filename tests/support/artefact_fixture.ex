defmodule BeamCom.ArtefactFixture do
  @moduledoc """
  A package of elixir_make with a precompiled NIF, and a stand-in for the
  module `ElixirMake.Artefact` of elixir_make. The test project has no
  elixir_make, so a test loads the stand-in with `load/1`.
  """

  import ExUnit.Callbacks, only: [on_exit: 1]

  @doc """
  Loads the stand-in until the end of the test. Each download gives
  RESULT, which is `{:ok, data}` or `{:error, text}`.
  """
  def load(result) do
    :persistent_term.put(__MODULE__, result)

    # A second load in one test replaces the result only.
    unless :code.is_loaded(ElixirMake.Artefact) do
      Module.create(ElixirMake.Artefact, artefact(), Macro.Env.location(__ENV__))

      on_exit(fn ->
        :code.purge(ElixirMake.Artefact)
        :code.delete(ElixirMake.Artefact)
        :code.purge(ElixirMake.Artefact)
        :persistent_term.erase(__MODULE__)
      end)
    end

    :ok
  end

  @doc "The error of the downloader of elixir_make for the answer ANSWER of httpc."
  def failed(answer),
    do: {:error, "couldn't fetch NIF from https://example.com/nif.tar.gz: #{inspect(answer)}"}

  @doc "The answer of httpc with STATUS."
  def status(status, reason),
    do: {:ok, {{~c"HTTP/1.1", status, reason}, [{~c"cache-control", ~c"no-cache"}], ""}}

  @doc "Writes the package APP into DIR (a charlist), and gives DIR."
  def package(dir, app) do
    :ok = :filelib.ensure_path(dir)
    module = Macro.camelize(Atom.to_string(app))

    :ok =
      :file.write_file(:filename.join(dir, ~c"mix.exs"), """
      defmodule #{module}.MixProject do
        use Mix.Project

        def project do
          [
            app: #{inspect(app)},
            version: "0.1.0",
            compilers: [:elixir_make] ++ Mix.compilers(),
            make_precompiler: {:nif, #{module}.Precompiler}
          ]
        end
      end
      """)

    dir
  end

  defp artefact do
    quote do
      def current_target_url(_config, _precompiler, nif),
        do: {:ok, "x86_64-linux-gnu", nif, "https://example.com/nif.tar.gz"}

      def archive_path(_config, target, nif),
        do: Path.join([File.cwd!(), "cache", "nif-#{nif}-#{target}.tar.gz"])

      def download(_config, _url), do: :persistent_term.get(BeamCom.ArtefactFixture)

      def verify_and_decompress(archive, priv) do
        File.mkdir_p!(priv)
        File.write!(Path.join(priv, "nif.so"), File.read!(archive))
      end
    end
  end
end
