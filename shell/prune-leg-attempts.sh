#!/usr/bin/env bash

set -eo pipefail
source "$(dirname "$0")/common.sh"

START=$(gh_retry gh run view "$2" --repo "$GITHUB_REPOSITORY" --json createdAt -q .createdAt)
runs=$(gh_retry list_leg_runs "$START")
echo "$runs" | filter_leg_runs "$2" "$1" |
  jq -r '[.[] | select(.status == "completed" and (.conclusion == "failure" or .conclusion == "cancelled"))] | sort_by(.createdAt) | .[:-1][] | .databaseId' | tr -d '\r' |
  while read -r id; do
    delete_run "$id" && echo "Deleted older failed $1 attempt (run $id)."
  done
