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
# Supplemental model execution for sandboxes that block i386 syscalls.
# The default remains the required i386 gate; this cannot replace it.
if [[ ${1:-} == --native-model ]]; then
    out="$root/build/host/pcmcia-native"
    mkdir -p "$out/obj"
    python3 -B -c "import runpy,sys; runpy.run_path('$src/build.py')['prepare'](sys.argv[1])" "$out/gen"
    cflags=("${cflags[@]:1}" -Wno-constant-conversion)
    # rsrc_nonstatic.c passes ~0UL to the i386 resource_size_t limit;
    # native long is wider but that conversion still gives the same limit.
elif [[ $# != 0 ]]; then
    echo "usage: $0 [--native-model]" >&2
    exit 2
fi
port_includes=(-ffreestanding -fno-builtin -I "$src/compat" -I "$root/third_party/linux-pcmcia-6.12/include"
               -I "$out/gen" -I "$root/src/kernel/include")
units=(up_cs up_cardbus up_socket_sysfs up_rsrc_nonstatic up_rsrc_mgr up_pcmcia_resource up_cistpl up_ds
       up_pcmcia_cis up_yenta_socket linux_core pci_core pccard)
# round 2: the 16-bit client drivers and their glue (drivers_test only)
drivers=(pccard_drivers up_serial_cs serial8250 pccard_client up_pata_pcmcia libata)
objs=()
for u in "${units[@]}"; do objs+=("$out/obj/$u.o"); done
dobjs=()
for u in "${drivers[@]}"; do dobjs+=("$out/obj/$u.o"); done
# The unchanged units get Linux's own signed-arithmetic semantics (Makefile:
# -fno-strict-overflow; yenta_config_init writes 176 << 24), so UBSan's
# shift-base check, which flags exactly that, is left out for them only.
linux_flags=(-fwrapv -fno-sanitize=shift-base)
printf '%s\n' "${units[@]}" "${drivers[@]}" | xargs -P 2 -I{} sh -c 'case "$1" in up_*) shift; exec "$@" -fwrapv -fno-sanitize=shift-base;; *) shift; exec "$@";; esac' _ {} \
    nice -n 19 clang "${cflags[@]}" "${port_includes[@]}" -c "$src/{}.c" -o "$out/obj/{}.o"
nice -n 19 clang "${cflags[@]}" "${port_includes[@]}" -c "$out/gen/cis_firmware.c" -o "$out/obj/cis_firmware.o"
nice -n 19 clang "${cflags[@]}" "${port_includes[@]}" -c "$root/tests/host/pcmcia/probe.c" -o "$out/obj/probe.o"
nice -n 19 clang "${cflags[@]}" -c "$root/tests/host/pcmcia/sim.c" -o "$out/obj/sim.o"
nice -n 19 clang "${cflags[@]}" -I "$root/src/kernel/include" -c "$root/tests/host/pcmcia/pcmcia_test.c" -o "$out/obj/pcmcia_test.o"
nice -n 19 clang "${cflags[@]}" -I "$root/src/kernel/include" -c "$root/tests/host/pcmcia/drivers_test.c" -o "$out/obj/drivers_test.o"
nice -n 19 clang "${cflags[@]}" -c "$root/tests/host/pcmcia/no_drivers.c" -o "$out/obj/no_drivers.o"
nice -n 19 clang "${cflags[@]}" "${objs[@]}" "$out/obj/cis_firmware.o" "$out/obj/probe.o" "$out/obj/sim.o" \
    "$out/obj/no_drivers.o" "$out/obj/pcmcia_test.o" -o "$out/pcmcia_test"
nice -n 19 clang "${cflags[@]}" "${objs[@]}" "${dobjs[@]}" "$out/obj/cis_firmware.o" "$out/obj/probe.o" "$out/obj/sim.o" \
    "$out/obj/drivers_test.o" -o "$out/drivers_test"
cd "$root"
if [[ ${1:-} != --native-model && ( ${CIUKI_SKIP_H1:-0} == 1 || ${CIUKI_SKIP_I386:-0} == 1 ) ]]; then
    printf 'SKIP sandbox H1/i386: %q and %q; supplemental native model follows\n' "$out/pcmcia_test" "$out/drivers_test"
    exec nice -n 19 bash "$root/tests/host/pcmcia/run.sh" --native-model
fi
status=0
timeout 300 nice -n 19 "$out/pcmcia_test" >"$out/pcmcia_test.log" 2>&1 || status=$?
tail -c 20000 "$out/pcmcia_test.log"
[ "$status" = 0 ] || exit "$status"
timeout 300 nice -n 19 "$out/drivers_test" >"$out/drivers_test.log" 2>&1 || status=$?
tail -c 20000 "$out/drivers_test.log"
[ "$status" = 0 ] || exit "$status"
# round 2: call 107's caller rules (kernel_syscall.c) on the production
# credential predicates (security.c through the subject fixture)
nice -n 19 clang -std=c17 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
    -ffunction-sections -fdata-sections -Wl,--gc-sections -I "$root/src/kernel/include" \
    "$root/tests/host/pcmcia/syscall_test.c" "$src/kernel_syscall.c" \
    "$root/tests/host/security/subject_fixture.c" -o "$out/syscall_test"
timeout 300 nice -n 19 "$out/syscall_test" >"$out/syscall_test.log" 2>&1 || status=$?
tail -c 2000 "$out/syscall_test.log"
[ "$status" = 0 ] || exit "$status"
nice -n 19 python3 -B "$root/tests/host/pcmcia/test_kernel_ata.py"
exit "$status"
