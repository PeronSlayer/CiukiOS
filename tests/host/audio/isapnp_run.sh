#!/usr/bin/env bash
set -euo pipefail
root="$(cd "$(dirname "${BASH_SOURCE[0]}")/../../.." && pwd)"
out="$root/build/host"
mkdir -p "$out"
flags=(-std=gnu17 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all -ffunction-sections -fdata-sections
 -include "$root/tests/host/audio/crystal_shim.h" -I "$root/src/kernel/include" -I "$root/src/kernel/drivers/audiomore/compat")
objects=()
for unit in isapnp pnp_port pnp_card; do
 clang "${flags[@]}" -c "$root/src/kernel/drivers/audiomore/$unit.c" -o "$out/isapnp_$unit.o"
 objects+=("$out/isapnp_$unit.o")
done
clang "${flags[@]}" -Wl,--gc-sections "$root/tests/host/audio/isapnp_test.c" "${objects[@]}" "$root/src/kernel/lib/fmt.c" -o "$out/isapnp_test"
for fixture in ok zero-checksum bad-resource bad-serial swallow net-3c515 net-ne net-swallow multimem24 multimem32 multimem-swallow resource-widths; do
 "$out/isapnp_test" "$fixture"
done
