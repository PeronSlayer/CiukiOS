#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# fx-cardbus host tests (docs/design/pccard-cardbus.md 10): the unchanged
# Linux v6.12 PC Card units, the compat layer and pccard.c, built for i386
# (-m32: Linux's i386 type sizes) with ASan/UBSan, on the simulated machine.
# Two parallel compile jobs at most; the run is bounded (virtual time only,
# fixed buffers, a 300 s wall-clock limit); its output goes to a file.
set -euo pipefail
root="$(cd "$(dirname "${BASH_SOURCE[0]}")/../../.." && pwd)"
out="$root/build/host/pcmcia"
mkdir -p "$out/obj"
src="$root/src/kernel/drivers/pcmcia"
python3 -B -c "import runpy,sys; runpy.run_path('$src/build.py')['prepare'](sys.argv[1])" "$out/gen"
cflags=(-m32 -std=gnu11 -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer
        -Wall -Wextra -Werror -Wno-unused-parameter)
port_includes=(-ffreestanding -fno-builtin -I "$src/compat" -I "$root/third_party/linux-pcmcia-6.12/include"
               -I "$out/gen" -I "$root/src/kernel/include")
units=(up_cs up_cardbus up_socket_sysfs up_rsrc_nonstatic up_rsrc_mgr up_pcmcia_resource up_cistpl up_ds
       up_pcmcia_cis up_yenta_socket linux_core pci_core pccard pccard_drivers)
objs=()
for u in "${units[@]}"; do objs+=("$out/obj/$u.o"); done
# The unchanged units get Linux's own signed-arithmetic semantics (Makefile:
# -fno-strict-overflow; yenta_config_init writes 176 << 24), so UBSan's
# shift-base check, which flags exactly that, is left out for them only.
linux_flags=(-fwrapv -fno-sanitize=shift-base)
printf '%s\n' "${units[@]}" | xargs -P 2 -I{} sh -c 'case "$1" in up_*) shift; exec "$@" -fwrapv -fno-sanitize=shift-base;; *) shift; exec "$@";; esac' _ {} \
    nice -n 19 clang "${cflags[@]}" "${port_includes[@]}" -c "$src/{}.c" -o "$out/obj/{}.o"
nice -n 19 clang "${cflags[@]}" "${port_includes[@]}" -c "$out/gen/cis_firmware.c" -o "$out/obj/cis_firmware.o"
nice -n 19 clang "${cflags[@]}" "${port_includes[@]}" -c "$root/tests/host/pcmcia/probe.c" -o "$out/obj/probe.o"
nice -n 19 clang "${cflags[@]}" -c "$root/tests/host/pcmcia/sim.c" -o "$out/obj/sim.o"
nice -n 19 clang "${cflags[@]}" -I "$root/src/kernel/include" -c "$root/tests/host/pcmcia/pcmcia_test.c" -o "$out/obj/pcmcia_test.o"
nice -n 19 clang "${cflags[@]}" "${objs[@]}" "$out/obj/cis_firmware.o" "$out/obj/probe.o" "$out/obj/sim.o" \
    "$out/obj/pcmcia_test.o" -o "$out/pcmcia_test"
cd "$root"
status=0
ASAN_OPTIONS=detect_leaks=0 timeout 300 nice -n 19 "$out/pcmcia_test" >"$out/pcmcia_test.log" 2>&1 || status=$?
tail -c 20000 "$out/pcmcia_test.log"
exit "$status"
