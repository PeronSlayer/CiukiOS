#!/usr/bin/env bash
# Production vm-clock -> deferred periodic logger -> stalled UART regression.
set -euo pipefail
root="$(cd "$(dirname "$0")/../../.." && pwd)"
out="$root/build/host"
mkdir -p "$out"
export TMPDIR="$out" PYTHONDONTWRITEBYTECODE=1
clang -std=c17 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -pthread \
 -ffunction-sections -fdata-sections -Wl,--gc-sections \
 -I "$root/src/kernel/include" "$root/tests/host/dosvm_output_serial_test.c" \
 "$root/src/kernel/lib/fmt.c" -o "$out/dosvm_output_serial_test"
"$out/dosvm_output_serial_test"
