#!/usr/bin/env bash

set -eo pipefail
source "$(dirname "$0")/common.sh"

START=$(gh_retry gh run view "$GITHUB_RUN_ID" --repo "$GITHUB_REPOSITORY" --json createdAt -q .createdAt)
runs=$(gh_retry list_leg_runs "$START")
mkdir -p results
while read -r leg; do
  id=$(echo "$runs" | filter_leg_runs "$GITHUB_RUN_ID" "$leg" | jq -r '[.[] | select(.conclusion == "success")][0].databaseId')
  gh_retry gh run download "$id" --repo "$GITHUB_REPOSITORY" --dir results
done < <(leg_names)
find results -name '*.md' | sort | while read -r file; do
  cat "$file"
  echo
done | tee -a "$GITHUB_STEP_SUMMARY"
