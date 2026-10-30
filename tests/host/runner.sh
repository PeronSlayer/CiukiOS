#!/usr/bin/env bash
# Shared host group accounting. Source from a runner using set -euo pipefail.
# A conditional function call would disable errexit throughout the function.
# Instead only the collecting parent disables it; each child retains it.
host_groups=0
host_failures=()
host_run_group() {
    local name=$1 log status first
    local -a pipe_status
    shift
    log=$(mktemp "${TMPDIR:-/tmp}/host-group.XXXXXX")
    host_groups=$((host_groups + 1))
    printf 'GROUP %s\n' "$name"
    set +e
    (
        set -Eeuo pipefail
        shopt -s inherit_errexit
        trap 'printf "GROUP ERROR %s:%s: %s (status %s)\n" "${BASH_SOURCE[0]}" "$LINENO" "$BASH_COMMAND" "$?" >&2' ERR
        "$@"
    ) 2>&1 | tee "$log"
    pipe_status=("${PIPESTATUS[@]}")
    status=${pipe_status[0]}
    if ((status == 0 && pipe_status[1] != 0)); then status=${pipe_status[1]}; fi
    set -e
    if ((status)); then
        first=$(awk '/FAIL|ERROR|Error|error:|Assertion|Traceback|LeakSanitizer|AddressSanitizer|runtime error:|blocked|unavailable|fatal/{print; exit}' "$log")
        if [[ -z $first ]]; then first=$(sed -n '/[^[:space:]]/ {p; q;}' "$log"); fi
        host_failures+=("$name: exit=$status first=${first:-no diagnostic output}")
        printf 'GROUP FAIL %s: exit=%s first=%s\n' "$name" "$status" "${first:-no diagnostic output}"
    else
        printf 'GROUP PASS %s\n' "$name"
    fi
    rm -f "$log"
}
host_summary() {
    printf 'SUMMARY %s: groups=%s failed=%s\n' "$1" "$host_groups" "${#host_failures[@]}"
    if ((${#host_failures[@]})); then
        printf 'FAILED %s\n' "${host_failures[@]}"
        return 1
    fi
}
