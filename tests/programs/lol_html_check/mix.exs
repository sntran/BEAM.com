defmodule LolHtmlCheck.MixProject do
  use Mix.Project

  def project do
    [
      app: :lol_html_check,
      version: "0.1.0",
      elixir: "~> 1.19",
      deps: [{:rustler_precompiled, "~> 0.10.1"}]
    ]
  end

  def application do
    [mod: {LolHtmlCheck.Application, []}, extra_applications: [:logger]]
  end
end
