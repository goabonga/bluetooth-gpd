#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Chris <goabonga@pm.me>
#
# Creates or updates (by name) the repository Actions policies defined in
# .github/policies/*.json. Idempotent. GitHub blocks the pull_request_target
# event in public repositories unless a policy allows it; the resign and
# dependabot-rewrite workflows need it to reach the signing key.
#
# Usage: scripts/apply-policies.sh [owner/repo]

set -euo pipefail

repo=${1:-$(gh repo view --json nameWithOwner --jq .nameWithOwner)}
dir="$(dirname "$0")/../.github/policies"
version="X-GitHub-Api-Version: 2026-03-10"

for file in "$dir"/*.json; do
  name=$(jq -r .name "$file")
  id=$(gh api -H "$version" "repos/${repo}/actions/policies?has_parents=false" \
    --jq ".policies[] | select(.name == \"${name}\") | .id")
  if [ -n "$id" ]; then
    gh api -H "$version" -X PUT "repos/${repo}/actions/policies/${id}" --input "$file" --silent
    echo "updated policy ${name} (${id})"
  else
    gh api -H "$version" -X POST "repos/${repo}/actions/policies" --input "$file" --silent
    echo "created policy ${name}"
  fi
done
