defmodule BeamCom.TestedRunTest do
  @moduledoc """
  The tests of .github/scripts/tested_run.sh: the run whose files a push to
  main takes, in place of a new build. A program gh of the test gives the
  answers of the API from JSON files. The script needs jq (gh has its own).
  """
  use ExUnit.Case, async: true

  @moduletag :tmp_dir
  @script Path.expand("../.github/scripts/tested_run.sh", __DIR__)

  # gh api PATH --jq FILTER, and gh run download ID -R REPO -n tree -D DIR.
  @gh """
  #!/bin/sh
  set -eu
  if [ "$1" = api ]; then
      name=$(printf %s "$2" | tr '/?&=' ____)
      jq -r "$4" "$GH_ANSWERS/$name.json"
  else
      [ -f "$GH_ANSWERS/tree-$3" ]
      mkdir -p "$9"
      cp "$GH_ANSWERS/tree-$3" "$9/tree.txt"
  fi
  """

  setup %{tmp_dir: dir} do
    bin = Path.join(dir, "bin")
    File.mkdir_p!(bin)
    File.write!(Path.join(bin, "gh"), @gh)
    File.chmod!(Path.join(bin, "gh"), 0o755)

    # The commit "merge" of main has the tree "t1". Its pull request has the
    # head "head", and another one that is not merged has "other".
    answer(dir, "commits/merge", ~s({"commit": {"tree": {"sha": "t1"}}}))

    answer(dir, "commits/merge/pulls", """
    [{"merged_at": "2026-12-24", "head": {"sha": "head"}},
     {"merged_at": null, "head": {"sha": "other"}}]
    """)

    runs(dir, "merge", [{9, "o/r", "in_progress", nil}])
    :ok
  end

  defp answer(dir, path, json) do
    name = String.replace("repos/o/r/" <> path, ["/", "?", "&", "="], "_")
    File.write!(Path.join(dir, name <> ".json"), json)
  end

  # The runs of the commit head: {id, repository, status, conclusion}.
  defp runs(dir, head, runs) do
    list =
      for {id, repo, status, conclusion} <- runs do
        ~s({"id": #{id}, "head_repository": {"full_name": "#{repo}"}, "status": "#{status}", ) <>
          ~s("conclusion": #{if conclusion, do: ~s("#{conclusion}"), else: "null"}})
      end

    path = "actions/workflows/build.yml/runs?head_sha=#{head}&per_page=30"
    answer(dir, path, ~s({"workflow_runs": [#{Enum.join(list, ", ")}]}))
  end

  defp tree(dir, id, tree), do: File.write!(Path.join(dir, "tree-#{id}"), tree <> "\n")

  # The run 9 is the run of main itself, which asks.
  defp tested(dir) do
    env = [
      {"PATH", Path.join(dir, "bin") <> ":" <> System.get_env("PATH")},
      {"GH_ANSWERS", dir},
      {"GITHUB_REPOSITORY", "o/r"},
      {"GITHUB_RUN_ID", "9"}
    ]

    System.cmd("sh", [@script, "merge"], env: env, stderr_to_stdout: true)
  end

  test "the newest passed run of the same tree", %{tmp_dir: dir} do
    runs(dir, "head", [
      {5, "o/r", "completed", "failure"},
      {4, "o/r", "completed", "success"},
      {3, "o/r", "completed", "success"},
      {2, "o/r", "completed", "success"}
    ])

    # The run 4 has the tree of an older main, and 3 has no artifact.
    tree(dir, 5, "t1")
    tree(dir, 4, "t0")
    tree(dir, 2, "t1")
    assert {"2\n", 0} == tested(dir)
  end

  test "no run of the same tree, and a run of a fork", %{tmp_dir: dir} do
    runs(dir, "head", [
      {4, "o/r", "completed", "success"},
      {3, "x/r", "completed", "success"}
    ])

    tree(dir, 4, "t0")
    tree(dir, 3, "t1")
    assert {"", 1} == tested(dir)
  end

  test "a run that did not end: ask again", %{tmp_dir: dir} do
    runs(dir, "head", [
      {4, "o/r", "in_progress", nil},
      {3, "o/r", "completed", "cancelled"}
    ])

    assert {"", 3} == tested(dir)
  end

  test "no pull request", %{tmp_dir: dir} do
    answer(dir, "commits/merge/pulls", "[]")
    assert {"", 1} == tested(dir)
  end
end
