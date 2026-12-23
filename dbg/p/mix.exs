defmodule P.MixProject do
  use Mix.Project
  def project, do: [app: :p, version: "1.0.0", deps: [{:siphash, "3.2.0"}]]
  def application, do: [mod: {P, []}]
end
