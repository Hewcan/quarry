#!/usr/bin/env bash
# Decides how much CI a push needs (docs/SETUP.md, section "CI").
#
# Usage: ci-plan.sh <event> <base-sha> <head-sha> <forced: true|false> [macos: true|false]
#
# Prints key=value lines (the workflow appends them to $GITHUB_OUTPUT):
#   docs     true  -> a pull request that only touches documentation: nothing is built
#   full     true  -> the Windows and Linux matrix (plus macOS when `macos` is on); false -> Linux only
#   macos    true  -> macOS is part of the full run; false (the default) -> paused since 2026-11-24, to
#                     concentrate on Windows and Linux. It is asked for with the `macos` input of the manual
#                     dispatch or "[macos-ci]" in the commit message or PR title (docs/SETUP.md)
#   servers  true  -> Linux starts the database containers and sshd for the provider and tunnel
#                     tests; false -> those tests skip (their QUARRY_TEST_*_URL are not set)
#   matrix   the build matrix as JSON
#   reason   why, for the log
#
# The full run happens when: it was asked for (manual dispatch, "[full-ci]" in the commit message or
# PR title), the event is a pull request, the base commit is unknown, or the build, dependency or
# packaging setup changed (those can break one platform only). The servers start when full is on or
# the push touches providers, the provider API or the SSH tunnel code.
set -euo pipefail

event=${1:-push}
base=${2:-}
head=${3:-HEAD}
forced=${4:-false}
macos=${5:-false}

linux='{"name":"Linux","os":"ubuntu-24.04","preset":"linux-release","qt_dir":"~/Qt"}'
windows='{"name":"Windows","os":"windows-2022","preset":"windows-release","qt_dir":"C:\\Qt"}'
macos_arm='{"name":"macOS (arm64)","os":"macos-15","preset":"macos-release","qt_dir":"~/Qt"}'
macos_x64='{"name":"macOS (x64)","os":"macos-15-intel","preset":"macos-x64-release","qt_dir":"~/Qt"}'

emit() { # full servers reason
    local matrix
    if [ "$1" = "true" ] && [ "$macos" = "true" ]; then
        matrix="{\"include\":[$windows,$macos_arm,$macos_x64,$linux]}"
    elif [ "$1" = "true" ]; then
        matrix="{\"include\":[$windows,$linux]}"
    else
        matrix="{\"include\":[$linux]}"
    fi
    echo "docs=${docs:-false}"
    echo "full=$1"
    echo "macos=$macos"
    echo "servers=$2"
    echo "matrix=$matrix"
    echo "reason=$3"
}

if [ "$forced" = "true" ]; then
    emit true true "full run requested"
    exit 0
fi
if [ "$event" = "pull_request" ]; then
    # Three dots: only what the branch changed, not what landed on main meanwhile.
    if files=$(git diff --name-only "$base...$head" 2>/dev/null) && [ -n "$files" ] &&
        ! grep -qvE '^docs/|\.md$' <<<"$files"; then
        docs=true
        emit false false "documentation only"
        exit 0
    fi
    emit true true "pull request"
    exit 0
fi
if [ -z "$base" ] || [[ "$base" =~ ^0+$ ]] || ! git cat-file -e "${base}^{commit}" 2>/dev/null; then
    emit true true "no usable base commit"
    exit 0
fi

changed=$(git diff --name-only --diff-filter=d "$base" "$head")

# Build, dependency or packaging setup: it can break one platform only.
if grep -Eq '^(CMakeLists\.txt|CMakePresets\.json|cmake/|vcpkg\.json|vcpkg-overlays/|packaging/|\.qt-version|\.github/workflows/|scripts/(setup|ci-plan)|scripts/requirements-aqt\.txt)' <<<"$changed"; then
    emit true true "build, dependency or packaging setup changed"
    exit 0
fi

if grep -Eq '^(src/providers/|tests/providers/|src/core/api/|src/core/src/(ssh|known_hosts|provider_registry)|src/core/include/quarry/(ssh|provider))' <<<"$changed"; then
    emit false true "providers or the SSH tunnel changed: Linux with the database servers"
    exit 0
fi

emit false false "Linux only, without the database servers"
