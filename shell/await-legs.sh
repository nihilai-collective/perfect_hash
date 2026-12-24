#!/usr/bin/env bash

set -eo pipefail
source "$(dirname "$0")/common.sh"

declare -A IDLE_POLLS=()
START=$(date -u -d '-10 minutes' +%Y-%m-%dT%H:%M:%SZ)

while true; do
  pending=0
  runs=$(gh_retry list_leg_runs "$START") || { sleep 60; continue; }
  while read -r leg; do
    legRuns=$(echo "$runs" | filter_leg_runs "$GITHUB_RUN_ID" "$leg")
    [ "$(echo "$legRuns" | jq '[.[] | select(.conclusion == "success")] | length')" != "0" ] && continue
    pending=1
    if [ "$(echo "$legRuns" | jq '[.[] | select(.status != "completed")] | length')" != "0" ]; then
      IDLE_POLLS[$leg]=0
      continue
    fi
    IDLE_POLLS[$leg]=$(( ${IDLE_POLLS[$leg]:-0} + 1 ))
    if [ "${IDLE_POLLS[$leg]}" -ge 6 ]; then
      echo "$leg has no queued, running or successful attempt, so its retry chain has ended." >&2
      exit 1
    fi
  done < <(leg_names)
  [ "$pending" = "0" ] && break
  sleep 60
done
