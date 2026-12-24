#!/usr/bin/env bash

set -eo pipefail
source "$(dirname "$0")/common.sh"

echo "configs=$(jq -c --arg leg "$LEG" 'map(select(.name == $leg))' "$LEGS_FILE")" >> "$GITHUB_OUTPUT"
echo "legs=$(jq -c 'map(.name)' "$LEGS_FILE")" >> "$GITHUB_OUTPUT"
