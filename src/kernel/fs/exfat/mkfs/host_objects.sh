#!/usr/bin/env bash
# fx-usbstick round 4: the exfatprogs mkfs.exfat port compiled for host
# harnesses (clang, ASan+UBSan, build.py's flags and includes) and combined as
# the kernel build combines it: one relocatable object whose only globals are
# the bridge (exfat_mkfs_run, exfat_mkfs_leaked_blocks), so its C library
# names never meet the host's. Prints the object's absolute path only.
# Usage: host_objects.sh [extra clang flags...]
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
root="$(cd "$here/../../../../.." && pwd)"
out="$root/build/host/exfat-mkfs"
mkdir -p "$out"
common=(-O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -fno-omit-frame-pointer -fno-strict-aliasing "$@")
objects=()
while IFS=$'\t' read -r src flags incs; do
    name="$(basename "$(dirname "$src")")_$(basename "${src%.c}").o"
    # shellcheck disable=SC2086
    nice -n 19 clang "${common[@]}" $flags $incs -c "$src" -o "$out/$name" >&2
    objects+=("$out/$name")
done < <(python3 -B - "$here/build.py" <<'EOF'
import runpy, sys
r = runpy.run_path(sys.argv[1])
for c in r["sources"]():
    print(f"{c}\t{' '.join(r['flags'](c))}\t{' '.join(r['includes'](c))}")
EOF
)
python3 -B - "$here/build.py" "$out/exfat_mkfs.o" "${objects[@]}" <<'EOF' >&2
import runpy, subprocess, sys
from pathlib import Path
r = runpy.run_path(sys.argv[1])
r["combine"](lambda cmd: subprocess.run(cmd, check=True), [Path(p) for p in sys.argv[3:]], Path(sys.argv[2]),
             linker=("ld",), objcopy="objcopy")
EOF
rm -f "${objects[@]}"
printf '%s\n' "$out/exfat_mkfs.o"
