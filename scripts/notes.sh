#!/bin/bash
# Prints what CHANGELOG.md says about one version, for its release: bash scripts/notes.sh 0.0.1
set -euo pipefail
cd "$(dirname "$0")/.."
version=${1:?which version}
notes=$(awk -v want="v$version" '
    /^## / { if (on) exit; on = ($2 ~ /^[0-9]{4}-[0-9]{2}-[0-9]{2}$/ && $3 == want && NF == 3); next }
    on { print }' CHANGELOG.md | sed -e '/./,$!d')
problem=
[ "${#notes}" -ge 100 ] || problem="has no notes for v$version"
grep -q '^### ' <<< "$notes" && grep -q '^- ' <<< "$notes" || problem=${problem:-"needs a heading and a list for v$version"}
! grep -qE '^# |TODO|TBD' <<< "$notes" || problem=${problem:-"is not finished for v$version"}
[ -z "$problem" ] || { echo "CHANGELOG.md $problem" >&2; exit 1; }
printf '%s\n' "$notes"
