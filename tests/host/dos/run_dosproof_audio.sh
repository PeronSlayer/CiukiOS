#!/usr/bin/env bash
# Focused production VM/mixer and DPMI exception/lock/callback host proof.
set -euo pipefail
root="$(cd "$(dirname "$0")/../../.." && pwd)"
out="$root/build/host"
mkdir -p "$out"
export PYTHONDONTWRITEBYTECODE=1 TMPDIR="$out"
python3 "$root/tests/host/vm/prepare_lifecycle.py" "$root" "$out"
for unit in vm_source opl3 mixer; do
 clang -std=c17 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
  -include "$root/tests/host/vm_audio_shim.h" -I "$root/src/kernel/include" \
  -c "$root/src/kernel/audio/$unit.c" -o "$out/dosproof_$unit.o"
done
pool="$(python3 "$root/tests/host/vm/pool_build.py" "$root" "$out/vm")"
clang -std=c17 -O1 -g -Wall -Wextra -Werror -Wno-pointer-to-int-cast -fsanitize=address,undefined \
 -ffunction-sections -fdata-sections -Wl,--gc-sections -DCIUKI_DOSVM_GUEST_CPU \
 -I "$root/src/kernel/include" -I "$out" "$root/tests/host/dosvm_test.c" \
 "$root/tests/host/dosvm_uaddr_model.c" "$root/tests/host/dosvm_guest_cpu.c" \
 "$root/src/kernel/net/ipx_config.c" "$root/src/kernel/net/bridge.c" \
 "$root/src/kernel/vm/dosvm_ipx.c" "$root/src/kernel/vm/dosvm_ne2000.c" \
 "$root/src/kernel/lib/fmt.c" "$root/src/kernel/lib/sha256.c" \
 "$root/src/kernel/vm/virtual_vga.c" "$root/src/kernel/vm/virtual_vga_bios.c" \
 "$root/src/kernel/vm/vga_x86.c" "$root/src/kernel/vm/vga_presenter.c" \
 "$out/dosproof_vm_source.o" "$out/dosproof_opl3.o" "$out/dosproof_mixer.o" \
 "$pool" -pthread -lx86emu -Wl,-u,pool_fixture_start -o "$out/dosproof_audio_test"
CIUKI_VM_DOSPROOF=1 "$out/dosproof_audio_test"
CIUKI_VM_DPMICONF=1 "$out/dosproof_audio_test"
