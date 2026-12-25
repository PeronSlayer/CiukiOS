#!/usr/bin/env bash
# fx-kmod K1: host tests of loadable kernel modules (docs/design/kernel-modules.md
# section 6). Run from scripts/test/host_kernel_tests.sh (--kmod runs only these).
# Each lane owns one section; groups run one at a time.
set -euo pipefail
root="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
# Sandboxed implementers cannot execute i386 host binaries or LeakSanitizer.
# Keep the default complete; explicitly report the omitted upstream adapter
# gates when the lead requests the sandbox subset. Never change sanitizer
# defaults in the tests themselves.
skip_h1=false
if [[ ${CIUKI_SKIP_H1:-0} == 1 || ${CIUKI_SKIP_I386:-0} == 1 ]]; then
    skip_h1=true
    export CIUKI_SKIP_H1=1 CIUKI_SKIP_I386=1
fi
# fx-r300 c24 (lead decision 4 of 2026-11-29 10:52; the script's owner fx-kmod
# is merged and gone): --group PATTERN (repeatable; a bash glob on the group
# name, e.g. 'k2-unbind-*') runs only the matching groups, so a lane can run
# its groups through this script within the 15-minute bound; --list prints
# every group name and runs nothing. A pattern that matches no group fails
# (exit 2). Without either option the whole suite runs, as before.
kmod_patterns=() kmod_list=false
while (($#)); do
    case $1 in
        --skip-h1) skip_h1=true; export CIUKI_SKIP_H1=1 CIUKI_SKIP_I386=1; shift ;;
        --group) (($# >= 2)) || { printf 'usage: %s [--skip-h1] [--list] [--group PATTERN]...\n' "$0" >&2; exit 2; }
                 kmod_patterns+=("$2"); shift 2 ;;
        --group=*) kmod_patterns+=("${1#--group=}"); shift ;;
        --list) kmod_list=true; shift ;;
        *) printf 'usage: %s [--skip-h1] [--list] [--group PATTERN]...\n' "$0" >&2; exit 2 ;;
    esac
done
out="$root/build/host/kmod"
mkdir -p "$out"
export TMPDIR="$out" PYTHONDONTWRITEBYTECODE=1
source "$root/tests/host/runner.sh"
if $kmod_list || ((${#kmod_patterns[@]})); then
    # Every group still goes through runner.sh's host_run_group (unchanged);
    # this wrapper only decides whether it runs.
    eval "$(declare -f host_run_group | sed '1s/^host_run_group/kmod_run_selected_group/')"
    kmod_matched=()
    host_run_group() {
        local name=$1 pattern
        if $kmod_list; then printf '%s\n' "$name"; return 0; fi
        for pattern in "${kmod_patterns[@]}"; do
            # shellcheck disable=SC2053 # the pattern is a glob on purpose
            if [[ $name == $pattern ]]; then
                kmod_matched+=("$pattern")
                kmod_run_selected_group "$@"
                return 0
            fi
        done
    }
fi
SAN=(-fsanitize=address,undefined -fno-sanitize-recover=undefined)
CC=(clang -std=c17 -O1 -g -Wall -Wextra -Werror "${SAN[@]}" -I "$root/src/kernel/include")

# ---- BEGIN lane loader (kmod_elf.c, kmod.c, records, memory band) ----
# The fixture module is built like a real one (kernel CFLAGS, ld.lld -r, one
# global, non-allocated .ckm.meta, stamped .ckm.versions; make_fixture.py).
mkdir -p "$out/loader"
loader_fixture() { python3 -B "$root/tests/host/kmod/make_fixture.py" "$out/loader"; }
# KM2/KM5/KM9 steps 6-11 and the manifest parser: the valid module with an
# independent relocation oracle, every refusal, checked bounds, meta agreement,
# 3200 mutations.
loader_elf() {
    "${CC[@]}" "$root/tests/host/kmod_loader_test.c" -o "$out/loader/kmod_loader_test"
    "$out/loader/kmod_loader_test" "$out/loader/FIXTURE.CKM"
}
# KM6, KM8-KM10, KM12: load sequence and rollback at every step, bindings and
# entries, unbind and release, scans, DEFUNCT, retired runs on mprotect-backed
# fake PTEs, NMI-safe records, control actions.
loader_lifecycle() {
    "${CC[@]}" "$root/tests/host/kmod_unload_test.c" -o "$out/loader/kmod_unload_test"
    "$out/loader/kmod_unload_test" "$out/loader/FIXTURE.CKM"
}
# KM9 step 4 / KM16: the module file reader over a fake VFS.
loader_read() {
    "${CC[@]}" -DFS_HOST -D_POSIX_C_SOURCE=200809L -I "$root/src/kernel/fs" "$root/tests/host/kmod_read_test.c" \
        -o "$out/loader/kmod_read_test"
    "$out/loader/kmod_read_test"
}
loader_kernel_compile() {
    python3 -B "$root/scripts/test/kernel_unit_cc.py" "$root"/src/kernel/core/{kmod,kmod_elf,kmod_manifest,kmod_read,kmod_platform,pmm,vmm,reclaim,ledger,kheap,output,init}.c \
        "$root/src/kernel/probes/probes.c"
}
host_run_group kmod-loader-fixture loader_fixture
host_run_group kmod-loader-elf loader_elf
host_run_group kmod-loader-lifecycle loader_lifecycle
host_run_group kmod-loader-read loader_read
host_run_group kmod-loader-kernel-compile loader_kernel_compile
# The band (ledger_test.c module_band, kernel_pde_test.c) runs in host_kernel_tests.sh.
# ---- END lane loader ----

# ---- BEGIN lane shared (sync, work, registry, task, hangdiag) ----
group_shared_services() {
    # sync.c, work.c, registry.c, task_scan.c: shutdown, cancel/flush, copies, scanners.
    "${CC[@]}" "$root/tests/host/kmod_shared_test.c" "$root/tests/host/entropy/unavailable_stub.c" -o "$out/kmod_shared_test"
    "$out/kmod_shared_test"
}
host_run_group shared-services group_shared_services
group_shared_hangdiag() {
    # event strings are copies, hangdiag_references, stack records name module code (KM12).
    "${CC[@]}" -DNETLOG_HOST -D_POSIX_C_SOURCE=200809L -D_ISOC11_SOURCE -pthread \
        "$root/tests/host/hangdiag_test.c" "$root/src/kernel/core/hangdiag_model.c" "$root/src/kernel/core/netlog.c" \
        -o "$out/hangdiag_test"
    "$out/hangdiag_test"
}
host_run_group shared-hangdiag group_shared_hangdiag
group_shared_dri1() {
    # owner copy and dri1_references over the production kernel platform.
    clang -std=gnu11 -O1 -g -Wall -Wextra -Werror "${SAN[@]}" -I "$root/src/kernel/include" \
        "$root/tests/host/dri1_irq_kernel_test.c" "$root/src/kernel/drivers/video/drm/dri1_irq.c" -o "$out/dri1_irq_kernel_test"
    "$out/dri1_irq_kernel_test"
}
host_run_group shared-dri1 group_shared_dri1
group_shared_gameport() {
    # gameport_references over the production analog port (borrowed audio lease).
    mkdir -p "$out/settings"
    clang -D_POSIX_C_SOURCE=200809L "-DDOSBOX_SETTINGS_DIR=\"$out/settings\"" -std=c17 -O1 -g -Wall -Wextra -Werror \
        -ffunction-sections -fdata-sections -Wl,--gc-sections "${SAN[@]}" \
        -include "$root/tests/host/joystick/shim.h" -I "$root/src/kernel/include" \
        "$root/tests/host/joystick/joystick_test.c" "$root/src/kernel/drivers/gameport.c" \
        "$root/src/kernel/drivers/joystick_virtual.c" "$root/src/kernel/usb/hid_input.c" "$root/src/kernel/lib/sha256.c" \
        "$root/src/kernel/vm/dosvm_joystick.c" "$root/src/kernel/vm/v86.c" "$root/src/kernel/vm/dosvm_pic.c" \
        -o "$out/joystick_test"
    "$out/joystick_test"
}
host_run_group shared-gameport group_shared_gameport
group_shared_kcc() {
    # Every touched kernel unit with the canonical kernel flags (4 KiB frames, -Werror).
    python3 -B "$root/scripts/test/kernel_unit_cc.py" \
        "$root/src/kernel/core/sync.c" "$root/src/kernel/core/work.c" "$root/src/kernel/core/registry.c" \
        "$root/src/kernel/core/task_scan.c" "$root/src/kernel/core/hangdiag.c" "$root/src/kernel/drivers/gameport.c" \
        "$root/src/kernel/drivers/video/drm/dri1_irq_kernel.c"
}
host_run_group shared-kcc group_shared_kcc
# ---- END lane shared ----

# ---- BEGIN lane attempt (keyed_attempt.c, CKA1) ----
# CKA1 store and the shared policy, with the production core/bootstat.c linked.
mkdir -p "$out/attempt"
attempt_store() {
    "${CC[@]}" -DFS_HOST -D_POSIX_C_SOURCE=200809L -pthread -I "$root/src/kernel/fs" \
        "$root/tests/host/kmod_attempt_store_test.c" "$root/src/kernel/core/keyed_attempt.c" \
        "$root/src/kernel/core/bootstat.c" "$root/src/kernel/core/hangdiag_model.c" -o "$out/attempt/store_test"
    "$out/attempt/store_test"
}
host_run_group kmod-attempt-store attempt_store
# DM8 on the shared policy (drivers/video/attempt.c over include/ciuki/keyed_attempt.h): the
# existing tests run unchanged, plus the pure-policy rows of display_attempt_asd_test.c.
attempt_dm8() {
    local dm8=(clang -std=c17 -O1 -g -Wall -Wextra -Werror -fsanitize=undefined -fno-sanitize-recover=undefined
        -ffunction-sections -fdata-sections -Wl,--gc-sections -I "$root/src/kernel/include")
    "${dm8[@]}" "$root/tests/host/display_attempt_test.c" "$root/src/kernel/drivers/video/attempt.c" \
        "$root/src/kernel/lib/fmt.c" -o "$out/attempt/attempt_test"
    "$out/attempt/attempt_test"
    "${dm8[@]}" -DDISPLAY_ATTEMPT_HOST "$root/tests/host/display_attempt_asd_test.c" \
        "$root/src/kernel/drivers/video/attempt.c" "$root/src/kernel/lib/fmt.c" \
        "$root/src/kernel/core/hangdiag_model.c" -o "$out/attempt/attempt_asd_test"
    "$out/attempt/attempt_asd_test"
    "${dm8[@]}" -DDISPLAY_ATTEMPT_HOST -DFS_HOST -D_POSIX_C_SOURCE=200809L -pthread -I "$root/src/kernel/fs" \
        "$root/tests/host/display_asd_boot_test.c" "$root/src/kernel/drivers/video/attempt.c" \
        "$root/src/kernel/drivers/video/registry.c" "$root/src/kernel/core/bootstat.c" \
        "$root/src/kernel/lib/fmt.c" -o "$out/attempt/asd_boot_test"
    "$out/attempt/asd_boot_test"
}
host_run_group kmod-attempt-dm8 attempt_dm8
# The boot-status module on its own (weak links to the CKA1 store stay unresolved).
attempt_bootstat() {
    "${CC[@]}" -DFS_HOST -D_POSIX_C_SOURCE=200809L -pthread -I "$root/src/kernel/fs" \
        "$root/tests/host/bootstat_test.c" "$root/src/kernel/core/bootstat.c" -o "$out/attempt/bootstat_test"
    "$out/attempt/bootstat_test"
}
host_run_group kmod-attempt-bootstat attempt_bootstat
# ---- END lane attempt ----

# ---- BEGIN lane build (exports, manifest, module link, image, update) ----
# KM4: the type-graph versions (callback argument, enum value, member type at
# the same size, schema root; renames do not count), sorted unique exports,
# schemas with the loader's U32 members, and the generator on the real headers.
build_exports() { nice -n 19 python3 -B "$root/tests/host/test_kmod_exports.py"; }
# KM2/KM6/KM7/KM14-KM16: module link and section whitelist, meta records,
# manifest (pack, parse, golden bytes), the .kmod_manifest section under the
# real linker.ld read back with llvm-objcopy --dump-section, band guard, weak
# references, update closure and splitter, image payloads and T1 checks, the
# symbol map, folder ID 90, and the agreement of the loader's own kmod_elf.c.
build_module() { nice -n 19 python3 -B "$root/tests/host/test_kmod_build.py"; }
# Folder ID 90 (Y/Modules) in the native layout contract and its generated tables.
build_folder() {
    nice -n 19 python3 -B "$root/scripts/native_layout_views.py" --check
    nice -n 19 python3 -B -m unittest "$root/tests/host/test_native_layout_contract.py"
    nice -n 19 python3 -B -m unittest "$root/tests/host/desktop/test_native_folders.py"
}
# Every touched kernel unit compiles with the canonical kernel flags.
build_kernel_compile() {
    nice -n 19 python3 -B "$root/scripts/test/kernel_unit_cc.py" "$root/src/kernel/fs/update_manifest.c" \
        "$out/build/e2e-kcc/kmod_exports.c" "$out/build/e2e-kcc/kmod_schemas.c" "$out/build/e2e-kcc/kmod_manifest.c"
}
build_kernel_compile_inputs() {
    # The generated units of a real-tree run (private directory, never build/f0).
    nice -n 19 python3 -B "$root/scripts/kmod_exports.py" --out "$out/build/e2e-kcc" --tsv "$out/build/e2e-kcc/exports.tsv"
    printf '#include <stdint.h>\n__attribute__((used, section(".kmod_manifest"), aligned(4))) const uint8_t kmod_manifest_blob[4] = { 0x4b, 0x4d, 0x4d, 0x31 };\n' \
        > "$out/build/e2e-kcc/kmod_manifest.c"
}
host_run_group kmod-build-exports build_exports
host_run_group kmod-build-module build_module
host_run_group kmod-build-folder build_folder
host_run_group kmod-build-kernel-compile-inputs build_kernel_compile_inputs
host_run_group kmod-build-kernel-compile build_kernel_compile
# fx-kmod K2: every module of the last kernel build (KMOD_BUILD_OUT, default build/f0) through the
# real loader core: size and SHA-256, steps 6-11, and the meta agreement under 6 mutations per provider.
# Skips when no build output exists (run it after make build-full).
build_built_modules() { nice -n 19 python3 -B "$root/tests/host/test_kmod_built_modules.py"; }
host_run_group kmod-build-built-modules build_built_modules
# ---- END lane build ----

# ---- BEGIN lane devmgr (catalogue, control requests, call 106) ----
devmgr_requests() {   # KM13 control requests (call 106), the HWPROF.CFG editor, the privilege check
    mkdir -p "$out/devmgr"
    "${CC[@]}" "$root/tests/host/kmod_request_test.c" -o "$out/devmgr/kmod_request_test"
    "$out/devmgr/kmod_request_test"
}
devmgr_catalogue() {   # KM13 catalogue (call 76 size dispatch) and the unchanged version-3 record
    mkdir -p "$out/devmgr"
    "${CC[@]}" -ffunction-sections -fdata-sections "$root/tests/host/devices_test.c" "$root/src/kernel/drivers/ac97_codec.c" \
        -Wl,--gc-sections -o "$out/devmgr/devices_test"
    "$out/devmgr/devices_test"
}
devmgr_abi() {   # abi.h rows (call 106, ciuki_driver_*), the syscall census and the two enum-pinning tests
    bash "$root/scripts/test/host_abi_tests.sh"
    python3 -B - "$root" <<'PY'
import importlib.util, sys
from pathlib import Path
root = sys.argv[1]
spec = importlib.util.spec_from_file_location('policy_census', Path(root) / 'tests/host/security/policy_census.py')
census = importlib.util.module_from_spec(spec); spec.loader.exec_module(census)
problems = census.check(root, census.derive(root))
assert not problems, problems
assert 'CIUKI_SYS_DRIVER_CONTROL' in census.derive(root)['syscall']
print('policy census: PASS (CIUKI_SYS_DRIVER_CONTROL mapped)')
PY
    python3 -B -m unittest discover -s "$root/tests/host" -p test_thread_priority.py -k test_public_abi
    python3 -B -m unittest discover -s "$root/tests/host" -p test_boot_modes.py -k test_power_call_wiring_and_sdk_wrapper
}
devmgr_kernel_compile() {   # the touched kernel units, with the canonical kernel flags
    nice -n 19 python3 "$root/scripts/test/kernel_unit_cc.py" "$root/src/kernel/core/kmod_request.c" "$root/src/kernel/core/devices.c" "$root/src/kernel/core/syscall.c"
}
host_run_group devmgr-requests devmgr_requests
host_run_group devmgr-catalogue devmgr_catalogue
host_run_group devmgr-abi devmgr_abi
host_run_group devmgr-kernel-compile devmgr_kernel_compile
# ---- END lane devmgr ----

# ---- BEGIN lane display (video registry stubs, hand-back, CIRRUS.CKM) ----
mkdir -p "$out/display"
# Hand-back outcomes, reversible phase, retained strings and slots: production fbdev.c and
# display.c through the display_test.c harness, loader and registry entries faked.
display_handback() {
    "${CC[@]}" "$root/tests/host/kmod_display_handback_test.c" -o "$out/display/handback_test"
    ASAN_OPTIONS=detect_leaks=0 "$out/display/handback_test"
}
host_run_group kmod-display-handback display_handback
# Registry stubs, the marker worker's load, policy/topology, entries and slots (registry.c and
# fbdev.c over the display_driver_test.c harness). Runs from the repo root (reads module.c).
display_registry() {
    (cd "$root" && "${CC[@]}" tests/host/kmod_display_test.c -o "$out/display/registry_test" &&
        ASAN_OPTIONS=detect_leaks=0 "$out/display/registry_test")
}
host_run_group kmod-display-registry display_registry
# ---- END lane display ----

# ---- BEGIN lane k2-families (every graphics family as a module: module.c, exit, lifecycle) ----
# Each family's own host suite on the stub table (fx-kmod K2): the module's records against the
# driver (tests/host/kmod_family_fixture.h kfam_declarations), nomination from the manifest alone,
# the fake load and commit, start on the family's fake hardware, the unload query, stop, exit (what
# the load reserved given back once) and a reload; the family 3D owners' exit releases; the
# stub-table harnesses (display_driver_test.c, display_driver_legacy_fixture.h, vesa_handoff_test.c).
k2_family_suite() { nice -n 19 python3 -B "$root/tests/host/$1.py"; }
for suite in test_chipshiqv test_neomagic test_riva128 test_trident_ddx test_s3legacy \
             test_savage_owner test_savage_shadow test_matrox test_matrox3d test_mach64_ddx test_mach64_3d \
             test_rage128 test_mesa_r128 test_radeon2d test_radeon3d test_nv2d test_sis_ddx test_sis_display \
             test_sis3d test_unichrome test_unichrome3d test_tdfx test_tdfx3d test_intel_legacy_video \
             test_intel2d test_i8103d test_vmwaresvga test_vmwaresvga3d test_mesa_lock test_vesa_ddx \
             test_display_driver_model test_display_driver_names test_splash_progress; do
    host_run_group "k2-families-${suite#test_}" k2_family_suite "$suite"
done
# ---- END lane k2-families ----

# fx-chromeh6: source integrity, matching UAPI and complete upstream shader
# tests (test_chrome9.py). The ported H6 stack has its own suites: the module
# (test_chrome9_port.py), the owner and DDX (test_chrome9_owner.py,
# test_chrome9_ddx.py) and the Gallium driver (test_gallium_chrome9_e2e.py,
# test_chrome9_nir26.py), registered in host_kernel_tests.sh.
k2_unichrome_chrome9_sources() { nice -n 19 python3 -B "$root/tests/host/test_chrome9.py"; }
host_run_group k2-families-unichrome-chrome9-source k2_unichrome_chrome9_sources

# ---- BEGIN lane k2-unbind (3D service, probe workers, shared layers, report3d, reporter, links) ----
# KM10.4/KM10.7/KM10.7.1 at a display module's unbind (docs/validation/fx-kmod-k2-unbind.md).
mkdir -p "$out/k2-unbind"
SRC_VIDEO="$root/src/kernel/drivers/video"
k2u_native_entries() {
    "${CC[@]}" "$root/tests/host/kmod_native_entry_test.c" "$SRC_VIDEO/render3d_native.c" \
        -o "$out/k2-unbind/native_entries_test"
    "$out/k2-unbind/native_entries_test"
}
host_run_group k2-unbind-native-entries k2u_native_entries
# The real render3d service and DRM client: busy_3d, close and free, retained on failure, the scanner.
k2u_render3d() {
    (cd "$root" && "${CC[@]}" -ffunction-sections -fdata-sections -Wl,--gc-sections -I tests/host \
        tests/host/kmod_unbind_render3d_test.c tests/host/render3d_no_drm_lease.c "$SRC_VIDEO/render3d.c" \
        "$SRC_VIDEO/render3d_scalar.c" "$SRC_VIDEO/render3d_transport.c" -lm -o "$out/k2-unbind/render3d_test" &&
        ASAN_OPTIONS=detect_leaks=0 "$out/k2-unbind/render3d_test")
}
host_run_group k2-unbind-render3d k2u_render3d
# fx-r300 c23 (docs/design/f7-family-radeon-r300.md 21.37): a Win32 GL client kept across a display
# generation change by its device's lease epoch, through the real transport, drm.c and opengl32's back-off.
k2u_lease_epoch() {
    (cd "$root" && "${CC[@]}" -ffunction-sections -fdata-sections -Wl,--gc-sections -I tests/host -I . \
        tests/host/render3d_lease_epoch_test.c tests/host/render3d_no_drm_lease.c "$SRC_VIDEO/render3d.c" \
        "$SRC_VIDEO/render3d_scalar.c" "$SRC_VIDEO/render3d_transport.c" -lm -o "$out/k2-unbind/lease_epoch_test" &&
        "$out/k2-unbind/lease_epoch_test")
}
host_run_group c23-lease-epoch k2u_lease_epoch
# fx-chromerec Part 7 (review r4 finding 1): the DRI1 lock holder's own UNLOCK through the real transport
# and drm.c, admitted by file identity ahead of every lease, pause, generation and qualification gate.
k2u_holder_unlock() {
    (cd "$root" && "${CC[@]}" -ffunction-sections -fdata-sections -Wl,--gc-sections -I tests/host -I . \
        tests/host/render3d_unlock_test.c "$SRC_VIDEO/render3d.c" \
        "$SRC_VIDEO/render3d_scalar.c" "$SRC_VIDEO/render3d_transport.c" -lm -o "$out/k2-unbind/holder_unlock_test" &&
        "$out/k2-unbind/holder_unlock_test")
}
host_run_group chromerec-holder-unlock k2u_holder_unlock
# The probe worker's exit request (stop path), withdrawal by the next frame, bounded join (render3d_probe_worker.h).
k2u_probe_worker() {
    "${CC[@]}" "$root/tests/host/kmod_probe_worker_test.c" -o "$out/k2-unbind/probe_worker_test"
    ASAN_OPTIONS=detect_leaks=0 "$out/k2-unbind/probe_worker_test"
}
host_run_group k2-unbind-probe-worker k2u_probe_worker
# The display class at unbind with the 3D service, the shared layers' scanners and the worker join
# (the hand-back test's 3D cases; production fbdev.c and display.c).
k2u_handback() {
    "${CC[@]}" "$root/tests/host/kmod_display_handback_test.c" -o "$out/k2-unbind/handback_test"
    ASAN_OPTIONS=detect_leaks=0 "$out/k2-unbind/handback_test"
}
host_run_group k2-unbind-handback k2u_handback
# The registry's keyed BEGIN adopted by the loaded driver's own attempt_begin (attempt.c).
k2u_attempt_adopt() {
    "${CC[@]}" -DDISPLAY_ATTEMPT_HOST -ffunction-sections -fdata-sections -Wl,--gc-sections \
        "$root/tests/host/kmod_attempt_adopt_test.c" "$SRC_VIDEO/attempt.c" "$root/src/kernel/lib/fmt.c" \
        -o "$out/k2-unbind/attempt_adopt_test"
    "$out/k2-unbind/attempt_adopt_test"
}
host_run_group k2-unbind-attempt-adopt k2u_attempt_adopt
# Savage's lockup reporter withdrawn by the provider's own settled stop (s3savage/owner.c).
k2u_savage_reporter() {
    (cd "$root" && "${CC[@]}" -Wno-unused-function -Wno-unused-parameter -ffunction-sections -fdata-sections \
        -Wl,--gc-sections -I . tests/host/kmod_savage_reporter_test.c "$SRC_VIDEO/s3savage/ddx.c" \
        "$SRC_VIDEO/s3savage/engine_ddx.c" "$SRC_VIDEO/xddx/services.c" "$SRC_VIDEO/xddx/vga_mode.c" \
        "$SRC_VIDEO/xddx/vgahw.c" "$SRC_VIDEO/xddx/dri1.c" src/kernel/vm/vga_hardware.c src/kernel/vm/virtual_vga.c \
        src/kernel/lib/fmt.c -o "$out/k2-unbind/savage_reporter_test" &&
        ASAN_OPTIONS=detect_leaks=0 "$out/k2-unbind/savage_reporter_test")
}
host_run_group k2-unbind-savage-reporter k2u_savage_reporter
# report3d as a provider operation under a binding entry (selftest_checks.c), the H item's entry
# (hardware_check.c), the shared X server's scanner and private slots, the linuxdrm adapter and
# route records, radeon2d's KMS operation table.
k2u_selftest() { nice -n 19 python3 -B "$root/tests/host/test_selftest.py"; }
host_run_group k2-unbind-selftest k2u_selftest
k2u_hardware_check() { (cd "$root/tests/host" && nice -n 19 python3 -B test_hardware_check.py); }
host_run_group k2-unbind-hardware-check k2u_hardware_check
k2u_xddx() { (cd "$root/tests/host" && nice -n 19 python3 -B test_xddx.py SharedServerTests.test_unbind_references_and_private_slots); }
host_run_group k2-unbind-xddx k2u_xddx
k2u_linuxdrm() {
    if $skip_h1; then
        nice -n 19 python3 -B "$root/tests/host/test_linuxdrm.py" --no-personality
    else
        nice -n 19 python3 -B "$root/tests/host/test_linuxdrm.py"
    fi
    nice -n 19 python3 -B "$root/tests/host/test_linuxdrm_kernel.py"
}
host_run_group k2-unbind-linuxdrm k2u_linuxdrm
k2u_radeon_kms() {
    if $skip_h1; then
        nice -n 19 python3 -B "$root/tests/host/test_radeon_kms.py" --skip-h1
    else
        nice -n 19 python3 -B "$root/tests/host/test_radeon_kms.py"
    fi
}
host_run_group k2-unbind-radeon-kms k2u_radeon_kms
# No weak or link-time reference to an optional module part; NVIDIA.CKM links with NOUVEAU61_LINK
# on and off when a kernel build output exists (KMOD_BUILD_OUT, default build/f0; skipped otherwise).
k2u_links() { nice -n 19 python3 -B "$root/tests/host/test_kmod_unbind_links.py"; }
host_run_group k2-unbind-links k2u_links
# Every kernel unit this lane touched, with the canonical kernel flags.
k2u_kernel_compile() {
    nice -n 19 python3 -B "$root/scripts/test/kernel_unit_cc.py" "$root/src/kernel/core/render3d_transport.c" \
        "$root/src/kernel/core/selftest_checks.c" "$root/src/kernel/core/hardware_check.c" \
        "$SRC_VIDEO/attempt.c" "$root/src/kernel/drivers/fbdev.c" "$SRC_VIDEO/drm/drm.c" \
        "$SRC_VIDEO/linuxdrm/adapter.c" "$SRC_VIDEO/linuxdrm/kernel.c" "$SRC_VIDEO/linuxdrm/irq_kernel.c" \
        "$SRC_VIDEO/render3d.c" "$SRC_VIDEO/s3savage/owner.c" "$SRC_VIDEO/s3savage/savage3d_owner.c" \
        "$SRC_VIDEO/s3savage/savage3d.c" "$SRC_VIDEO/s3savage/register.c" "$SRC_VIDEO/radeon2d/kms_host.c" \
        "$SRC_VIDEO/radeon2d/kms_owner.c" "$SRC_VIDEO/nv2d/adapter.c" "$SRC_VIDEO/nv2d/nv61_absent.c" \
        "$SRC_VIDEO/nv2d/nouveau61_platform.c" "$SRC_VIDEO/i810/i8103d_owner.c" \
        "$SRC_VIDEO/mach64/mach64_3d_owner.c" "$SRC_VIDEO/matrox/matrox3d_owner.c" \
        "$SRC_VIDEO/radeon2d/radeon3d_owner.c" "$SRC_VIDEO/sis/sis3d_owner.c" "$SRC_VIDEO/tdfx/tdfx3d_owner.c" \
        "$SRC_VIDEO/unichrome/unichrome3d_owner.c" "$SRC_VIDEO/vmwaresvga/vmwaresvga3d_owner.c"
}
host_run_group k2-unbind-kernel-compile k2u_kernel_compile
# ---- END lane k2-unbind ----

# fx-kmod integration: the real add-in dispatcher and family binding, on
# the native host model (the ILP32 gate remains test_voodoo.py test_binding).
k2_addin() {
    nice -n 19 python3 -B "$root/tests/host/test_voodoo.py" VoodooOwner.test_binding_native
}
host_run_group k2-addin-lifecycle k2_addin

if $kmod_list; then exit 0; fi
for pattern in "${kmod_patterns[@]}"; do
    found=false
    for used in "${kmod_matched[@]}"; do [[ $used == "$pattern" ]] && found=true; done
    if ! $found; then printf 'host_kmod_tests.sh: --group %s matches no group (see --list)\n' "$pattern" >&2; exit 2; fi
done
host_summary kmod
