#!/usr/bin/env bash
set -euo pipefail
root="$(cd "$(dirname "${BASH_SOURCE[0]}")/../../.." && pwd)"
out="$root/build/host"
mkdir -p "$out"
source "$root/tests/host/runner.sh"
emu10k1_units="$(python3 - "$root" <<'PYEMU'
from pathlib import Path
import runpy
import sys
recipe = runpy.run_path(str(Path(sys.argv[1]) / 'src/kernel/drivers/emu10k1/build.py'))
print(' '.join(path.stem for path in recipe['sources']()))
PYEMU
)"
read -r -a emu10k1_units <<< "$emu10k1_units"
# The production driver units and their fixture seams that audio_test.c links
# (fx-audiocrystal, fx-audioqual, fx-audiomore, fx-audiotrident,
# fx-audioemu10k1, fx-audioroute). Every builder of audio_test.c takes them
# from here: build_test below, and --objects for the Python builders
# (tests/host/test_play_observer.py, tests/host/irq_work_replay.py,
# tests/host/security/test_devices.py). Fills audio_objects.
build_audio_objects() {
 local objdir="$1"; shift
 mkdir -p "$objdir"
 local -a audioroute_objects=()
 local audioroute_out="$objdir/audioroute"
 mkdir -p "$audioroute_out"
 python3 "$root/src/kernel/drivers/audioroute/build.py" "$audioroute_out/generated"
 for unit in intel8x0 via82xx services codec native; do
  clang -std=gnu17 -g -Wall -Wextra -Werror -fno-sanitize-recover=all "$@" \
   -include "$root/tests/host/audio/crystal_shim.h" -I "$root/src/kernel/include" \
   -I "$root/src/kernel/drivers/audioroute/compat" \
   -DCIUKI_AUDIOROUTE_INTEL_SOURCE=\""$audioroute_out/generated/intel8x0.inc"\" \
   -DCIUKI_AUDIOROUTE_VIA_SOURCE=\""$audioroute_out/generated/via82xx.inc"\" \
   -c "$root/src/kernel/drivers/audioroute/$unit.c" -o "$audioroute_out/$unit.o"
  audioroute_objects+=("$audioroute_out/$unit.o")
 done
 local -a crystal_objects=()
 for unit in native port firmware cs4281 cs46xx probe dsp scb; do
  clang -std=gnu17 -g -Wall -Wextra -Werror -fno-sanitize-recover=all "$@" \
   -DFS_HOST -include "$root/tests/host/audio/crystal_shim.h" -I "$root/src/kernel/include" \
   -I "$root/src/kernel/drivers/crystal/compat" \
   -c "$root/src/kernel/drivers/crystal/$unit.c" -o "$objdir/crystal_$unit.o"
  crystal_objects+=("$objdir/crystal_$unit.o")
 done
 clang -std=gnu17 -g -Wall -Wextra -Werror -fno-sanitize-recover=all "$@" \
  -DFS_HOST -include "$root/tests/host/audio/crystal_shim.h" -I "$root/src/kernel/include" \
  -I "$root/src/kernel/drivers/crystal/compat" \
  -c "$root/tests/host/audio/crystal_test.c" -o "$objdir/crystal_test.o"
 # fx-audioqual: the unmodified Linux Maestro3/Allegro unit over the same seam.
 local -a maestro3_objects=()
 for unit in native port firmware upstream; do
  clang -std=gnu17 -g -Wall -Wextra -Werror -fno-sanitize-recover=all "$@" \
   -DFS_HOST -include "$root/tests/host/audio/crystal_shim.h" -I "$root/src/kernel/include" \
   -I "$root/src/kernel/drivers/maestro3/compat" \
   -c "$root/src/kernel/drivers/maestro3/$unit.c" -o "$objdir/maestro3_$unit.o"
  maestro3_objects+=("$objdir/maestro3_$unit.o")
 done
 clang -std=gnu17 -g -Wall -Wextra -Werror -fno-sanitize-recover=all "$@" \
  -DFS_HOST -include "$root/tests/host/audio/crystal_shim.h" -I "$root/src/kernel/include" \
  -I "$root/src/kernel/drivers/maestro3/compat" \
  -c "$root/tests/host/audio/maestro3_test.c" -o "$objdir/maestro3_test.o"
 local -a audiomore_objects=()
 for unit in $(python3 -c "import runpy; print(' '.join(runpy.run_path('$root/src/kernel/drivers/audiomore/build.py')['UNITS']))"); do
  clang -std=gnu17 -g -Wall -Wextra -Werror -fno-sanitize-recover=all "$@" \
   -DFS_HOST -include "$root/tests/host/audio/crystal_shim.h" -I "$root/src/kernel/include" \
   -I "$root/src/kernel/drivers/audiomore/compat" \
   -c "$root/src/kernel/drivers/audiomore/$unit.c" -o "$objdir/audiomore_$unit.o"
  audiomore_objects+=("$objdir/audiomore_$unit.o")
 done
 clang -std=gnu17 -g -Wall -Wextra -Werror -fno-sanitize-recover=all "$@" \
  -DFS_HOST -include "$root/tests/host/audio/crystal_shim.h" -I "$root/src/kernel/include" \
  -I "$root/src/kernel/drivers/audiomore/compat" \
  -c "$root/tests/host/audio/audiomore_test.c" -o "$objdir/audiomore_test.o"
 clang -std=gnu17 -g -Wall -Wextra -Werror -fno-sanitize-recover=all "$@" \
  -DFS_HOST -include "$root/tests/host/audio/crystal_shim.h" -I "$root/src/kernel/include" \
  -I "$root/src/kernel/drivers/audiomore/compat" \
  -c "$root/tests/host/audio/awe_test.c" -o "$objdir/audiomore_awe_test.o"
 local -a at_objects=()
 for unit in native port trident trident_main trident_memory ens1370 ens1371 ak4531 util_mem; do
  clang -std=gnu17 -g -Wall -Wextra -Werror -fno-sanitize-recover=all "$@" \
   -DCIUKI_AT_HOST -include "$root/tests/host/audio/crystal_shim.h" -I "$root/src/kernel/include" \
   -I "$root/src/kernel/drivers/audiotrident/compat" \
   -c "$root/src/kernel/drivers/audiotrident/$unit.c" -o "$objdir/audiotrident_$unit.o"
  at_objects+=("$objdir/audiotrident_$unit.o")
 done
 clang -std=gnu17 -g -Wall -Wextra -Werror -fno-sanitize-recover=all "$@" \
  -DCIUKI_AT_HOST -include "$root/tests/host/audio/crystal_shim.h" -I "$root/src/kernel/include" \
  -I "$root/src/kernel/drivers/audiotrident/compat" \
  -c "$root/tests/host/audio/audiotrident_test.c" -o "$objdir/audiotrident_test.o"
 local -a emu10k1_objects=()
 for unit in "${emu10k1_units[@]}"; do
  clang -std=gnu17 -g -Wall -Wextra -Werror -fno-sanitize-recover=all "$@" \
   -DFS_HOST -DCIUKI_EMU_HOST -include "$root/tests/host/audio/crystal_shim.h" -I "$root/src/kernel/include" \
   -I "$root/src/kernel/drivers/emu10k1/compat" \
   -c "$root/src/kernel/drivers/emu10k1/$unit.c" -o "$objdir/emu10k1_$unit.o"
  emu10k1_objects+=("$objdir/emu10k1_$unit.o")
 done
 clang -std=gnu17 -g -Wall -Wextra -Werror -fno-sanitize-recover=all "$@" \
  -DFS_HOST -DCIUKI_EMU_HOST -include "$root/tests/host/audio/crystal_shim.h" -I "$root/src/kernel/include" \
  -I "$root/src/kernel/drivers/emu10k1/compat" \
  -c "$root/tests/host/audio/emu10k1_test.c" -o "$objdir/emu10k1_test.o"
 audio_objects=("$objdir/crystal_test.o" "${crystal_objects[@]}" "$objdir/maestro3_test.o" "${maestro3_objects[@]}"
  "$objdir/audiotrident_test.o" "${at_objects[@]}" "${audiomore_objects[@]}" "$objdir/audiomore_test.o"
  "$objdir/audiomore_awe_test.o" "${audioroute_objects[@]}" "$objdir/emu10k1_test.o" "${emu10k1_objects[@]}")
}
# --objects <objdir> <list> <flags...>: build the driver objects with the
# caller's flags into <objdir>, generate the AC97 upstream oracle
# <objdir>/audioroute_ids.inc (audioroute_test.inc includes it) and write
# one object path per line to <list>.
if [[ ${1:-} == --objects ]]; then
 objects_dir="$2"; objects_list="$3"; shift 3
 build_audio_objects "$objects_dir" "$@"
 python3 "$root/tests/host/audio/audioroute_upstream.py" "$objects_dir/audioroute_ids.inc" >/dev/null
 printf '%s\n' "${audio_objects[@]}" > "$objects_list"
 exit 0
fi
host_run_group audio-symbol-namespace python3 -B -m unittest tests.host.audio.test_symbol_namespace
target_flags=(--target=i686-unknown-elf -march=pentiumpro -O2 -ffreestanding
 -fno-pic -fno-pie -fno-builtin -mno-sse -mno-sse2 -mno-mmx -mno-80387
 -fstack-protector-strong -mstack-protector-guard=global -mstack-alignment=4
 -fno-omit-frame-pointer -Wall -Wextra -Werror -Wframe-larger-than=4096
 -I "$root/src/kernel/include")
host_run_group audio-model python3 "$root/tests/host/vm_creation_model.py" "$out/vm_creation_model.inc"
host_run_group audio-route-upstream python3 "$root/tests/host/audio/audioroute_upstream.py" "$out/audioroute_ids.inc"
if [[ ${1:-} == --audioroute ]]; then
 host_run_group audioroute-whole-source bash "$root/tests/host/audio/audioroute_port.sh"
 host_summary audioroute-whole-source
 exit
fi
# Join the production desktop queue/store to the kernel fixture. Isolate SDK
# headers so its libc overlay cannot shadow the host libc headers.
pref_include="$out/audio-preferences-include"
mkdir -p "$pref_include/ciuki"
for header in audio.h display.h font.h registry.h devices.h; do
 cp "$root/sdk/sysroot-overlay/include/ciuki/$header" "$pref_include/ciuki/$header"
done
build_test() {
 local binary="$1"; shift
 build_audio_objects "$out" "$@"
 clang -std=c17 -g -Wall -Wextra -Werror "$@" \
 -include "$root/apps/desktop/master_registry.h" -c "$root/sdk/libreg/transport.c" -o "$out/audio_preference_transport.o"
 clang -std=c17 -g -Wall -Wextra -Werror -Wno-macro-redefined "$@" \
 -D_POSIX_C_SOURCE=200809L -pthread -I "$pref_include" -I "$root/src/kernel/include" \
 -c "$root/apps/desktop/master_storage.c" -o "$out/audio_preference_store.o"
 clang -std=c17 -g -Wall -Wextra -Werror "$@" \
 -ffunction-sections -fdata-sections -Wl,--gc-sections,--wrap=fs_lock_acquired \
 -DFS_HOST -DCIUKI_DEVICE_PREFERENCES_TEST -D_POSIX_C_SOURCE=200809L -pthread -I "$out" -I "$root/src/kernel/include" -I "$root/src/kernel/fs" -I "$pref_include" \
 "$root/apps/desktop/settings_io.c" "$out/audio_preference_store.o" "$out/audio_preference_transport.o" \
 "$root/tests/host/audio/audio_test.c" "${audio_objects[@]}" "$root/tests/host/proc/signal_legacy.c" \
 "$root/src/kernel/audio/registry_master.c" \
 "$root/src/kernel/audio/midi.c" "$root/src/kernel/audio/midi_service.c" "$root/src/kernel/audio/opl3.c" \
 "$root/src/kernel/lib/sha256.c" \
 "$root/tests/host/proc/desktop_legacy.c" "$root/src/kernel/fs/fs_port.c" \
 "$root/src/kernel/fs/blkreq.c" "$root/src/kernel/fs/cache.c" "$root/src/kernel/fs/path.c" "$root/src/kernel/fs/fat.c" \
 "$root/src/kernel/fs/vfs.c" "$root/src/kernel/fs/fs_ro.c" "$root/src/kernel/fs/iso9660.c" "$root/tests/host/fs/fake.c" \
 "$root/src/kernel/probes/f2_probes_files.c" -o "$binary"
}
group_audio() {
build_test "$out/audio_test" -O1 -fsanitize=address,undefined
python3 "$root/tests/host/fs/fixtures.py"
"$out/audio_test" "$out/fs/fat32.img" "$out/fs/fat16.img"

}
if [[ ${1:-} == --dosproof ]]; then
 export CIUKI_AUDIO_DOSPROOF=1
 host_run_group audio-publication group_audio
 host_summary audio-publication
 exit
fi
if [[ ${1:-} == --isodevices ]]; then
 host_run_group isodevices-audio group_audio
 host_summary isodevices-audio
 exit
fi
if [[ ${1:-} == --audiomore ]]; then
 export CIUKI_AUDIOMORE_ONLY=1
 host_run_group audiomore group_audio
 host_run_group isapnp bash "$root/tests/host/audio/isapnp_run.sh"
 host_run_group audiomore-target bash "$root/tests/host/audio/audiomore_target_run.sh"
 host_summary audiomore
 exit
fi
if [[ ${1:-} == --audiotrident ]]; then
 export CIUKI_AUDIOTRIDENT_ONLY=1
 host_run_group audiotrident group_audio
 host_summary audiotrident
 exit
fi
if [[ ${1:-} == --emu10k1 ]]; then
 export CIUKI_EMU10K1_ONLY=1
 host_run_group emu10k1 group_audio
 host_summary emu10k1
 exit
fi
if [[ ${1:-} == --maestro3 ]]; then
 export CIUKI_MAESTRO3_ONLY=1
 host_run_group maestro3 group_audio
 host_summary maestro3
 exit
fi
if [[ ${1:-} == --crystal ]]; then
 export CIUKI_CRYSTAL_ONLY=1
 host_run_group crystal group_audio
 host_summary crystal
 exit
fi
group_emu10k1_target() {
 python3 -B -m unittest tests.host.audio.test_emu10k1_sources
 for unit in "${emu10k1_units[@]}"; do
  clang "${target_flags[@]}" -I "$root/src/kernel/drivers/emu10k1/compat" \
   -c "$root/src/kernel/drivers/emu10k1/$unit.c" -o "$out/emu10k1_${unit}_i686.o"
 done
 for unit in backend voice lines audio_dev; do
  clang "${target_flags[@]}" -Wno-unused-parameter \
   -c "$root/src/kernel/audio/$unit.c" -o "$out/audio_${unit}_i686.o"
 done
 python3 "$root/tests/host/audio/emu10k1_symbols.py" "$out"
}
if [[ ${1:-} == --emu10k1-target ]]; then
 host_run_group emu10k1-target group_emu10k1_target
 host_summary emu10k1-target
 exit
fi
host_run_group audio group_audio
group_recovery() {
clang -std=c17 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
 -ffunction-sections -fdata-sections -Wl,--gc-sections -DCIUKI_HOST_OPL3 \
 -I "$root/src/kernel/include" "$root/tests/host/audio/vm_recovery_test.c" \
 "$root/src/kernel/audio/opl3.c" -o "$out/vm_recovery_test"
"$out/vm_recovery_test"

}
host_run_group recovery group_recovery
group_late_unit() {
clang -std=c17 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
 -ffunction-sections -fdata-sections -Wl,--gc-sections -DCIUKI_HOST_OPL3 \
 -I "$root/src/kernel/include" "$root/tests/host/audio/vm_late_unit_test.c" \
 "$root/src/kernel/audio/opl3.c" -o "$out/vm_late_unit_test"
"$out/vm_late_unit_test"

}
host_run_group late-unit group_late_unit
group_vm_midi_port() {
 clang -std=c17 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
  -fno-sanitize-recover=all -ffunction-sections -fdata-sections -Wl,--gc-sections \
  -DCIUKI_HOST_OPL3 -I "$root/src/kernel/include" \
  "$root/tests/host/audio/vm_midi_port_test.c" "$root/src/kernel/audio/opl3.c" -o "$out/vm_midi_port_test"
 "$out/vm_midi_port_test"
}
host_run_group vm-midi-port group_vm_midi_port
group_audio_cost() {
build_test "$out/audio_cost_test" -O2
CIUKI_AUDIO_COST=1 "$out/audio_cost_test" "$out/fs/fat32.img" "$out/fs/fat16.img"

}
host_run_group audio-cost group_audio_cost
group_arithmetic() {
clang -std=c17 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
 -D_POSIX_C_SOURCE=200809L -ffunction-sections -fdata-sections -Wl,--gc-sections \
 -DCIUKI_HOST_OPL3 -I "$root/src/kernel/include" \
 "$root/tests/host/audio/vm_cost_test.c" "$root/src/kernel/audio/opl3.c" -o "$out/vm_arithmetic_test"
"$out/vm_arithmetic_test"

}
host_run_group arithmetic group_arithmetic
group_vm_cost() {
clang -std=c17 -O2 -g -Wall -Wextra -Werror -D_POSIX_C_SOURCE=200809L \
 -ffunction-sections -fdata-sections -Wl,--gc-sections -DCIUKI_HOST_OPL3 \
 -I "$root/src/kernel/include" "$root/tests/host/audio/vm_cost_test.c" \
 "$root/src/kernel/audio/opl3.c" -o "$out/vm_cost_test"
"$out/vm_cost_test"

}
host_run_group vm-cost group_vm_cost
group_opl3_adaptive() {
# fx-opl3-adaptive: exact mode pinned to the pre-directive output, light mode
# tolerance, glitch-free switching, policy (sanitized), then the cost ratio
# of light against exact (optimized; host timing, three tries).
clang -std=c17 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all \
 -D_POSIX_C_SOURCE=200809L -DCIUKI_HOST_OPL3 -I "$root/src/kernel/include" \
 "$root/tests/host/audio/opl3_adaptive_test.c" "$root/src/kernel/audio/opl3.c" -lm -o "$out/opl3_adaptive_test"
"$out/opl3_adaptive_test" --no-cost
clang -std=c17 -O2 -g -Wall -Wextra -Werror -D_POSIX_C_SOURCE=200809L -DCIUKI_HOST_OPL3 \
 -I "$root/src/kernel/include" "$root/tests/host/audio/opl3_adaptive_test.c" "$root/src/kernel/audio/opl3.c" \
 -lm -o "$out/opl3_adaptive_cost"
"$out/opl3_adaptive_cost" --cost
}
host_run_group opl3-adaptive group_opl3_adaptive
group_midi() {
# G22C bounded native MIDI byte queue and FM synthesis, independent of VMs.
clang -std=c17 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
 -fno-sanitize-recover=all -I "$root/src/kernel/include" \
 "$root/tests/host/audio/midi_test.c" "$root/src/kernel/audio/midi.c" \
 "$root/src/kernel/audio/opl3.c" -o "$out/midi_test"
"$out/midi_test"

}
host_run_group midi group_midi
# Distinct actual OPL register images, independent from the bank's data layout.
group_midi_bank() {
 clang -std=c17 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
  -fno-sanitize-recover=all -I "$root/src/kernel/include" \
  "$root/tests/host/audio/midi_bank_test.c" -o "$out/midi_bank_test"
 "$out/midi_bank_test"
}
host_run_group midi-bank group_midi_bank
host_run_group midi-soundfont python3 -m unittest tests.host.audio.test_midisf
host_run_group midi-custom python3 -m unittest tests.host.audio.test_midicustom
# Inspect the actual kernel target: x86_64 host division timings alone hide
# the i686 runtime-helper overhead that caused the double-refill misses.

group_wide_helpers() {
for unit in mixer vm_source opl3; do
 clang "${target_flags[@]}" -c "$root/src/kernel/audio/$unit.c" -o "$out/audio_${unit}_i686.o"
 if nm -u "$out/audio_${unit}_i686.o" | rg '__[u]?(div|mod)di3|__muldi3'; then
  echo "FAIL: i686 $unit calls wide arithmetic helpers" >&2
  exit 1
 fi
done

}
host_run_group wide-helpers group_wide_helpers
group_maestro() {
# The separately compiled Maestro driver must also satisfy the kernel target
# and bounded stack rules; host inclusion alone would miss target-only errors.
clang "${target_flags[@]}" -c "$root/src/kernel/drivers/maestro.c" -o "$out/audio_maestro_i686.o"

}
host_run_group maestro group_maestro
group_crystal_target() {
 python3 -B -m unittest tests.host.audio.test_crystal_firmware
 python3 "$root/src/kernel/drivers/crystal/firmware.py" --check
 for unit in native port firmware cs4281 cs46xx probe dsp scb; do
  clang "${target_flags[@]}" -I "$root/src/kernel/drivers/crystal/compat" \
   -c "$root/src/kernel/drivers/crystal/$unit.c" -o "$out/crystal_${unit}_i686.o"
 done
 # A linked namespace oracle: the included upstream .c files must not export
 # a second allocator/ALSA/library implementation. Check every global name.
 python3 "$root/tests/host/audio/crystal_symbols.py" "$out"
}
host_run_group crystal-target group_crystal_target
group_maestro3_target() {
 # fx-audioqual: embedded ASSP images equal the pinned linux-firmware bytes;
 # the unmodified upstream unit builds under kernel target/frame rules; and the
 # whole Maestro3 object set exports only maestro3_* names.
 python3 "$root/src/kernel/drivers/maestro3/firmware.py" --check
 for unit in native port firmware upstream; do
  clang "${target_flags[@]}" -I "$root/src/kernel/drivers/maestro3/compat" \
   -c "$root/src/kernel/drivers/maestro3/$unit.c" -o "$out/maestro3_${unit}_i686.o"
 done
 python3 "$root/tests/host/audio/maestro3_symbols.py" "$out"
}
host_run_group maestro3-target group_maestro3_target
host_run_group isapnp bash "$root/tests/host/audio/isapnp_run.sh"
host_run_group audiomore-target bash "$root/tests/host/audio/audiomore_target_run.sh"
host_run_group audioroute-whole-source bash "$root/tests/host/audio/audioroute_port.sh"
host_run_group emu10k1-target group_emu10k1_target

group_audiotrident_target() {
 for unit in native port trident trident_main trident_memory ens1370 ens1371 ak4531 util_mem; do
  clang "${target_flags[@]}" -I "$root/src/kernel/drivers/audiotrident/compat" \
   -c "$root/src/kernel/drivers/audiotrident/$unit.c" -o "$out/audiotrident_${unit}_i686.o"
 done
 python3 "$root/tests/host/audio/audiotrident_symbols.py" "$out"
 python3 -B -m unittest tests.host.audio.test_audiotrident
}
host_run_group audiotrident-target group_audiotrident_target

group_render_codegen() {
# Pin the gain operation's actual lowering, including the high half needed
# by +18 dB. Widening two 32-bit operands must be one native IMUL, no helper.
cat > "$out/audio_gain_i686.c" <<'C'
#include "../../src/kernel/audio/vm_source.c"
int32_t audio_codegen_gain(int32_t sample, uint32_t gain)
{ return gained_sample(sample, gain); }
C
clang "${target_flags[@]}" -S "$out/audio_gain_i686.c" -o "$out/audio_gain_i686.s"
# SB16's separate DSP/DMA clock legitimately divides wide timestamps. Guard
# the queue/mixer snapshot entry points used by the refill worker, without
# widening this directive into virtual-hardware timing changes.
clang "${target_flags[@]}" -S "$root/src/kernel/vm/dosvm_sb16.c" -o "$out/audio_sb16_i686.s"
python3 - "$out/audio_sb16_i686.s" "$out/audio_gain_i686.s" <<'PY'
import re, sys
from pathlib import Path
source = Path(sys.argv[1]).read_text()
for name in ('dosvm_audio_info', 'dosvm_audio_fetch', 'dosvm_audio_events', 'dosvm_audio_opl_registers'):
    body = source.split(name + ':', 1)[1].split('.Lfunc_end', 1)[0]
    assert not re.search(r'__(?:u?(?:div|mod)|mul)di3', body), name + ': wide arithmetic helper'
body = Path(sys.argv[2]).read_text().split('audio_codegen_gain:', 1)[1].split('.Lfunc_end', 1)[0]
assert len(re.findall(r'\bimull\b', body)) == 1, 'Q16 gain must use one native signed multiply'
assert not re.search(r'\bcalll?\b', body), 'Q16 gain must not call a helper'
print('audio i686 VM/native/OPL and SB16 render APIs: no wide arithmetic helpers, 4 KiB frame bound PASS')
PY

}
host_run_group render-codegen group_render_codegen
group_sentry() {
# fx-shell-gaps5 A: queue pressure and full-screen VGA effect register contract.
clang -std=c17 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
 -fno-sanitize-recover=all -I "$root/src/kernel/include" \
 "$root/tests/host/audio/sentry_test.c" -o "$out/sentry_test"
"$out/sentry_test"
}
host_run_group sentry group_sentry
host_summary audio
