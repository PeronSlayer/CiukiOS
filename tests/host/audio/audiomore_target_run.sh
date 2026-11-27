#!/usr/bin/env bash
set -euo pipefail
root="$(cd "$(dirname "${BASH_SOURCE[0]}")/../../.." && pwd)"
out="$root/build/host"
mkdir -p "$out"
flags=(--target=i686-unknown-elf -march=pentiumpro -O2 -ffreestanding
 -fno-pic -fno-pie -fno-builtin -mno-sse -mno-sse2 -mno-mmx -mno-80387
 -fstack-protector-strong -mstack-protector-guard=global -mstack-alignment=4
 -fno-omit-frame-pointer -Wall -Wextra -Werror -Wframe-larger-than=4096
 -I "$root/src/kernel/include" -I "$root/src/kernel/drivers/audiomore/compat")
for unit in $(python3 -c "import runpy; print(' '.join(runpy.run_path('$root/src/kernel/drivers/audiomore/build.py')['UNITS']))"); do
 clang "${flags[@]}" -c "$root/src/kernel/drivers/audiomore/$unit.c" -o "$out/audiomore_${unit}_i686.o"
done
for unit in drivers/gameport drivers/sb16 drivers/es137x core/devices audio/audio_dev audio/backend audio/voice audio/lines; do
 clang "${flags[@]}" -c "$root/src/kernel/$unit.c" -o "$out/audiomore_integration_${unit//\//_}_i686.o"
done
python3 "$root/tests/host/audio/audiomore_symbols.py" "$out"
python3 "$root/tests/host/audio/audiomore_sources.py"
