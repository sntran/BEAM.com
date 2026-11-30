#!/bin/sh
# The id of a passed run of build.yml that built and tested the tree of
# the commit SHA, for the job reuse of build.yml. A push to main that has
# the tree of its pull request (a merge, or a squash, onto the base that
# the pull request tested) then takes the files of the run of that pull
# request, and builds and tests nothing.
#
#   .github/scripts/tested_run.sh SHA
#
# The build job of each run puts the tree that it built in the artifact
# "tree" (git rev-parse 'HEAD^{tree}'). A run of a pull request builds the
# merge of the pull request, so its tree is the tree of that merge. The
# candidates are the runs of SHA and of the head of each merged pull
# request of SHA, from this repository only (not from a fork), and not
# the run GITHUB_RUN_ID itself.
#
# Exit status: 0 with the id on standard output, 3 when a candidate run
# has not ended yet (ask again later), 1 when no run fits. gh needs
# GH_TOKEN with read access to the actions of GITHUB_REPOSITORY.
set -eu
[ $# -eq 1 ] || { echo "usage: $0 SHA" >&2; exit 2; }
sha=$1
repo=${GITHUB_REPOSITORY:?}
self=${GITHUB_RUN_ID:-0}

tree=$(gh api "repos/$repo/commits/$sha" --jq .commit.tree.sha)
heads=$(gh api "repos/$repo/commits/$sha/pulls" --jq '.[] | select(.merged_at != null) | .head.sha')
dir=$(mktemp -d)
trap 'rm -rf "$dir"' EXIT

waiting=0
for head in $sha $heads; do
    runs=$(gh api "repos/$repo/actions/workflows/build.yml/runs?head_sha=$head&per_page=30" \
        --jq ".workflow_runs[] | select(.head_repository.full_name == \"$repo\") | select(.id != $self) | \"\(.id) \(.status) \(.conclusion)\"")
    # The newest run first, as the API gives them.
    while read -r id status conclusion; do
        [ -n "$id" ] || continue
        if [ "$status" != completed ]; then
            waiting=1
            continue
        fi
        [ "$conclusion" = success ] || continue
        if gh run download "$id" -R "$repo" -n tree -D "$dir/$id" > /dev/null 2>&1 &&
            [ "$(cat "$dir/$id/tree.txt" 2>/dev/null)" = "$tree" ]; then
            echo "$id"
            exit 0
        fi
    done <<RUNS
$runs
RUNS
done
[ "$waiting" = 0 ] || exit 3
exit 1
