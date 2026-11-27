#!/usr/bin/env bash
# fx-usbstick: the exFAT port (upstream files, Linux services, fs_ro adapter)
# compiled for host harnesses: clang, -DFS_HOST, ASan+UBSan, the per-file
# include sets and warning relaxations of build.py. Objects go to
# build/host/exfat-link/; their absolute paths are printed one per line on
# stdout and nothing else. The objects define exfat_ops and the exfat_* /
# exfat_lx_* port symbols only (no klog, klog_periodic, klog_diag, g_boot).
# Usage: host_objects.sh [extra clang flags...]
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
root="$(cd "$here/../../../.." && pwd)"
out="$root/build/host/exfat-link"
mkdir -p "$out"
common=(-std=c17 -O1 -g -Wall -Wextra -Werror -Wno-unused-parameter -fsanitize=address,undefined
        -fno-omit-frame-pointer -fno-strict-aliasing -DFS_HOST -D_POSIX_C_SOURCE=200809L -pthread "$@")
# One line per source: path<TAB>flags<TAB>includes (from build.py).
python3 -B - "$here/build.py" <<'EOF' |
import runpy, sys
r = runpy.run_path(sys.argv[1])
for c in r["sources"]():
    print(f"{c}\t{' '.join(r['flags'](c))}\t{' '.join(r['includes'](c))}")
EOF
while IFS=$'\t' read -r src flags incs; do
    name="$(basename "$(dirname "$src")")_$(basename "${src%.c}").o"
    # shellcheck disable=SC2086
    nice -n 19 clang "${common[@]}" $flags $incs -c "$src" -o "$out/$name" >&2
    printf '%s\n' "$out/$name"
done
