#!/usr/bin/env bash
# Write the build matrix for one target set to $GITHUB_OUTPUT.
#
# Env: SET (firmware|examples), EVENT_NAME, REQUESTED_CONFIGS, BASE_SHA,
# HEAD_SHA. Requested configs win; pull requests and pushes select the
# targets affected by BASE_SHA..HEAD_SHA; anything else selects every target.
set -euo pipefail

args=(--set "$SET" --github-output "$GITHUB_OUTPUT")
zero=0000000000000000000000000000000000000000
if [[ -n "${REQUESTED_CONFIGS:-}" ]]; then
  args+=(--requested "$REQUESTED_CONFIGS")
elif [[ "$EVENT_NAME" == "pull_request" || "$EVENT_NAME" == "push" ]]; then
  # A push that created the branch, or whose base is no longer in history
  # (force push), has nothing to diff against: build every target.
  if [[ -n "${BASE_SHA:-}" && "$BASE_SHA" != "$zero" ]] \
    && git cat-file -e "$BASE_SHA^{commit}" 2>/dev/null; then
    args+=(--changed-from "$BASE_SHA" --changed-to "$HEAD_SHA")
  else
    echo "No usable base commit for $EVENT_NAME; selecting every target."
  fi
fi
exec python3 "$(dirname "$0")/firmware_ci.py" discover "${args[@]}"
