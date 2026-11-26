#!/usr/bin/env bash
set -euo pipefail
root="$(cd "$(dirname "${BASH_SOURCE[0]}")/../../.." && pwd)"
out="$root/build/host/audioroute"
mkdir -p "$out"
python3 "$root/src/kernel/drivers/audioroute/build.py" "$out/generated"
flags=(-DCIUKI_AUDIOROUTE_INTEL_SOURCE=\""$out/generated/intel8x0.inc"\"
 -DCIUKI_AUDIOROUTE_VIA_SOURCE=\""$out/generated/via82xx.inc"\"
 -std=gnu17 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all
 -include "$root/tests/host/audio/crystal_shim.h" -I "$root/src/kernel/include"
 -I "$root/src/kernel/drivers/audioroute/compat")
objects=()
for unit in intel8x0 via82xx services codec; do
 clang "${flags[@]}" -c "$root/src/kernel/drivers/audioroute/$unit.c" -o "$out/$unit.o"
 objects+=("$out/$unit.o")
done
clang "${flags[@]}" "$root/tests/host/audio/audioroute_port_test.c" "${objects[@]}" \
 "$root/src/kernel/drivers/ac97_codec.c" -o "$out/port_test"
"$out/port_test"
clang "${flags[@]}" -c "$root/src/kernel/drivers/audioroute/native.c" -o "$out/native.o"
clang "${flags[@]}" "$root/tests/host/audio/audioroute_native_test.c" "${objects[@]}" "$out/native.o" \
 "$root/src/kernel/drivers/ac97_codec.c" -o "$out/native_test"
"$out/native_test"
for fault in {0..11}; do "$out/native_test" "$fault"; done
# fx-irqstall: the production shared-IRQ chain (registry.c/work.c/irq_budget.c,
# compiled into the chain side as in kernel_sync_test.c) with the native
# AC'97 acknowledgement as a member of a level-triggered line.
clang "${flags[@]}" -c "$root/tests/host/audio/audioroute_irqchain_device.c" -o "$out/irqchain_device.o"
clang "${flags[@]}" -c "$root/src/kernel/drivers/ac97_codec.c" -o "$out/irqchain_ac97_codec.o"
clang -std=gnu17 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all \
 -I "$root/src/kernel/include" -c "$root/tests/host/audio/audioroute_irqchain_test.c" -o "$out/irqchain_chain.o"
clang -std=gnu17 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all \
 -I "$root/src/kernel/include" -c "$root/tests/host/entropy/unavailable_stub.c" -o "$out/irqchain_entropy.o"
clang -fsanitize=address,undefined "$out/irqchain_chain.o" "$out/irqchain_device.o" "${objects[@]}" "$out/native.o" \
 "$out/irqchain_ac97_codec.o" "$out/irqchain_entropy.o" -o "$out/irqchain_test"
"$out/irqchain_test"

# Compilation only: canonical CFLAGS, including the kernel frame bound.
python3 - "$root" "$out" <<'PYTHON'
from pathlib import Path
import runpy
import subprocess
import sys
root, out = map(Path, sys.argv[1:])
flags = runpy.run_path(str(root / 'scripts/build_kernel.py'))['CFLAGS']
recipe = runpy.run_path(str(root / 'src/kernel/drivers/audioroute/build.py'))
includes = recipe['prepare'](out / 'generated')
for source in recipe['sources']():
    subprocess.run(['clang', *flags, '-I', str(root / 'src/kernel/include'),
                    *includes, '-c', str(source), '-o',
                    str(out / (source.stem + '_i686.o'))], check=True)
print('audioroute canonical-flag target compilation PASS: 5 units')
PYTHON
python3 "$root/tests/host/audio/audioroute_symbols.py" "$out"
