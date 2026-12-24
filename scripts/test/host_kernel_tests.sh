#!/usr/bin/env bash
# T0: kernel library, boot-info validator and driver services on the host.
set -euo pipefail
root="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
out="$root/build/host"
mkdir -p "$out"
# fx-hostpar: `make test-host` (scripts/test/host_sweep.py) runs every module of
# `unittest discover -s tests/host` as its own unit and the modules of
# tests/host/suite_groups.json as their groups. With this flag (first argument)
# this script leaves those runs to it: the kernel_loader groups are skipped and
# every invocation that only repeats a sweep unit (a whole discovery module or a
# test-name/-k subset of one, loaded as the unit loads it, no mode argument, no
# environment prefix) is a `sweep_unit` call, which prints it instead of running
# it. Without the flag nothing changes: sweep_unit runs the same invocation with the
# same arguments and exit status. tests/host/test_host_sweep.py checks the
# prefixed lines and the allowlist of the discovery-module lines kept here.
suite_groups_external=0
if [[ ${1:-} == --without-suite-groups ]]; then
    suite_groups_external=1
    shift
fi
sweep_unit() { if ((suite_groups_external)); then printf 'SWEEP UNIT %s\n' "$*"; else "$@"; fi; }
if [[ ${1:-} == --storage-transitions ]]; then
    python3 -B "$root/tests/host/fs/storage_transitions.py" "${@:2}"
    exit 0
fi
if [[ ${1:-} == --savage-ddx ]]; then
    python3 -B "$root/tests/host/test_savage_ddx.py" "${@:2}"
    exit 0
fi
export TMPDIR="$out" PYTHONDONTWRITEBYTECODE=1
# Focused ATA gate (does not fall through to the complete kernel suite): the
# native-layout class gate, then every ATA model of tests/host/ata_chipset_run.sh
# (each ata_test family host_ata_run runs below, pccard included, the libata EH
# units, the optical fixture, the setup UI and PC Card callers). Both parts run
# even when the first fails; the status is 1 when either fails.
if [[ ${1:-} == --ata ]]; then
    ata_status=0
    python3 -B "$root/scripts/native_layout_inventory.py" --check-classes --summary || ata_status=1
    bash "$root/tests/host/ata_chipset_run.sh" || ata_status=1
    exit "$ata_status"
fi

source "$root/tests/host/runner.sh"
# Explicit sandbox subset. Defaults still run every gate; callers record the
# printed invocations for the lead to rerun outside the sandbox.
host_h1() {
    if [[ ${CIUKI_SKIP_H1:-0} == 1 || ${CIUKI_SKIP_I386:-0} == 1 ]]; then
        printf 'SKIP sandbox H1/i386:'
        printf ' %q' "$@"
        printf '\n'
    else
        "$@"
    fi
}
host_i8042() {
# Adapt the legacy firmware adapter fakes in build/host. The production
# controller and every decoder/lifecycle test run unchanged from this copy.
python3 - "$root" "$out" <<'PY'
from pathlib import Path
import sys
root, out = map(Path, sys.argv[1:])
source = (root / "tests/host/i8042_test.c").read_text()
old = '!strcmp(name, "firmware-queue") && fn && !arg && prio == P_DEVICE'
assert source.count(old) == 1
source = source.replace(old, old.replace('P_DEVICE', 'P_INTERACTIVE'))
source += '''
bool fwinput_pending(void)
{
    return fw_count || fake_fw_state == BIOSVM_DISABLED_BACKEND;
}
uint64_t biosvm_input_reflections(void) { return 0; }
void biosvm_set_input_wait(struct kwait *q) { CHECK(q != 0); }
void biosvm_input_snapshot(struct biosvm_input_diag *out) { memset(out, 0, sizeof(*out)); }
'''
(out / "fwqueue_i8042_test.c").write_text(source)
PY
clang -std=c17 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
    -I "$root/src/kernel/include" -I "$root/tests/host" "$out/fwqueue_i8042_test.c" \
    "$root/tests/host/entropy/unavailable_stub.c" -o "$out/i8042_test"
"$out/i8042_test"
"$out/i8042_test" power-resume

}
if [[ ${1:-} == --i8042 ]]; then
    host_i8042
    exit 0
fi
if [[ ${1:-} == --isoselftest ]]; then
    nice -n 19 python3 -B "$root/tests/host/test_iso_selftest.py"
    nice -n 19 python3 -B "$root/tests/host/test_setup_install_runner.py"
    nice -n 19 python3 -B "$root/tests/host/test_setup_cd_runner.py"
    nice -n 19 python3 -B "$root/tests/host/test_selftest.py"
    (cd "$root" && nice -n 19 python3 -B -m unittest tests.host.test_acceptance.SelftestAcceptanceTests)
    nice -n 19 python3 -B "$root/tests/host/test_testerlogs.py"
    nice -n 19 python3 -B "$root/tests/host/test_logupload.py"
    nice -n 19 python3 -B "$root/tests/host/test_logupload_tls.py"
    exit 0
fi
if [[ ${1:-} == --updateux ]]; then
    nice -n 19 python3 -B -m unittest discover -s "$root/tests/host" -p test_updateux_reporting.py
    nice -n 19 python3 -B -m unittest discover -s "$root/tests/host" -p test_update_package.py
    nice -n 19 python3 -B "$root/tests/host/test_updateux.py" --group storage
    nice -n 19 python3 -B "$root/tests/host/test_updateux.py" --group proc
    nice -n 19 python3 -B "$root/tests/host/test_updateux.py" --group ui
    exit 0
fi
if [[ ${1:-} == --deskaccel ]]; then
    nice -n 19 python3 -B "$root/tests/host/desktop/test_deskaccel.py"
    (cd "$root" && nice -n 19 python3 -B -m unittest tests.host.desktop.test_animation_trace)
    exit 0
fi
if [[ ${1:-} == --mouseaccel ]]; then
    nice -n 19 python3 -B "$root/tests/host/test_mouseaccel.py"
    exit 0
fi
if [[ ${1:-} == --abi ]]; then
    bash "$root/scripts/test/host_abi_tests.sh"
    exit 0
fi
if [[ ${1:-} == --isomount ]]; then
    python3 -B "$root/tests/host/test_isomount.py"
    python3 -B "$root/tests/host/desktop/test_terminal.py" TerminalTests.test_disk_commands
    # test_isomount also runs AutoPlay with the production media snapshots.
    exit 0
fi
if [[ ${1:-} == --stfiles ]]; then
    (cd "$root" && nice -n 19 python3 -B -m unittest \
        tests.host.test_area_selftest tests.host.test_cxw32zip tests.host.test_stfiles tests.host.test_u13stfiles \
        tests.host.desktop.test_files_keys tests.host.desktop.test_files_explorerperf \
        tests.host.desktop.test_desktop.DesktopTests.test_stfiles_pointer_preparation \
        tests.host.desktop.test_deskui.DeskuiTests.test_area_pointer_geometry \
        tests.host.desktop.test_deskui.DeskuiTests.test_common_controls_and_dialogs)
    exit 0
fi
# fx-kmod K1: loadable kernel modules (loader, shared services, CKA1, build,
# Device Manager, display class and CIRRUS.CKM); docs/design/kernel-modules.md section 6.
if [[ ${1:-} == --kmod ]]; then
    bash "$root/scripts/test/host_kmod_tests.sh" "${@:2}"
    exit $?
fi
if [[ ${1:-} == --bootmap3 ]]; then
    host_run_group bootmap3 python3 -B "$root/tests/host/test_bootmap3.py"
    host_run_group bootmap3-core python3 -B "$root/tests/host/test_bootmap3.py" --core
    host_summary bootmap3
    exit 0
fi
if [[ ${1:-} == --bootmap2 ]]; then
    host_run_group bootmap2 python3 -B "$root/tests/host/test_bootmap2.py"
    host_run_group bootmap2-core python3 -B "$root/tests/host/test_bootmap2.py" --core
    host_summary bootmap2
    exit 0
fi
group_native_layout() {
    sweep_unit nice -n 19 python3 -B "$root/tests/host/test_native_layout_inventory.py"
    sweep_unit nice -n 19 python3 -B "$root/tests/host/test_native_layout_contract.py"
    # fx-folderids: the kernel names its machine folders by folder ID (helper on both layouts, no stray literals).
    sweep_unit nice -n 19 python3 -B "$root/tests/host/test_folder_ids.py"
    sweep_unit nice -n 19 python3 -B "$root/tests/host/test_native_layout_readers.py"
    sweep_unit nice -n 19 python3 -B "$root/tests/host/test_native_layout_matrix_runner.py"
    # fx-layout-exec: the kernel executor on the installed-system fixture.
    # fx-hostred2a: its two cut matrices take about 1040 s each, so the module runs in the groups of
    # tests/host/suite_groups.json (each matrix in four disjoint shards of its cut points), one after another;
    # under the parallel sweep (host_sweep.py) each group is its own unit and this loop is skipped.
    if ((!suite_groups_external)); then
        local executor_groups group
        executor_groups=$(python3 -B "$root/tests/host/suite_groups.py" list |
            awk '$1 == "tests.host.test_native_layout_executor" {print $2}')
        test -n "$executor_groups"
        for group in $executor_groups; do
            nice -n 19 python3 -B "$root/tests/host/suite_groups.py" run tests.host.test_native_layout_executor "$group"
        done
    fi
    sweep_unit nice -n 19 python3 -B "$root/tests/host/test_native_layout_payloads.py"
    # fx-layout round 3: installed view table, boot decision, native policy,
    # account roots, image placement and the L5 consumers.
    sweep_unit nice -n 19 python3 -B "$root/tests/host/security/test_native_namespace.py"
    # fx-deskspin: sealed view table, the listing cost of the shortcut and Start menu scans.
    sweep_unit nice -n 19 python3 -B "$root/tests/host/test_namespace_listing_cost.py"
    sweep_unit nice -n 19 python3 -B "$root/tests/host/test_native_layout_image.py"
    sweep_unit nice -n 19 python3 -B "$root/tests/host/test_native_layout_migrate.py"
    (cd "$root" && sweep_unit nice -n 19 python3 -B -m unittest tests.host.security.test_native_accounts)
    (cd "$root" && sweep_unit nice -n 19 python3 -B -m unittest tests.host.security.test_native_account_rebind)
    (cd "$root" && sweep_unit nice -n 19 python3 -B -m unittest tests.host.win32.test_native_session)
    (cd "$root" && sweep_unit nice -n 19 python3 -B -m unittest tests.host.desktop.test_native_folders)
    (cd "$root" && sweep_unit nice -n 19 python3 -B -m unittest tests.host.desktop.test_link_fixup)
}
if [[ ${1:-} == --native-layout ]]; then
    host_run_group native-layout group_native_layout
    host_summary native-layout
    exit 0
fi
# The ATA build and models of the complete suite; --ata runs the same families
# through tests/host/ata_chipset_run.sh (tests/host/test_host_sweep.py compares them).
host_ata_build() {
python3 "$root/scripts/test/iso_fixtures.py" --out "$out/optical" --joliet > "$out/optical-manifest.json"
clang -std=c17 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
    -DFS_HOST -D_POSIX_C_SOURCE=200809L -pthread -I "$root/src/kernel/include" -I "$root/tests/host/ata_amd_linux" \
    "$root/tests/host/ata_test.c" "$root/tests/host/ata_amd_oracle.c" "$root/src/kernel/fs/partition.c" \
    "$root/src/kernel/fs/fs_port.c" "$root/src/kernel/fs/blkreq.c" "$root/src/kernel/fs/cache.c" \
    "$root/src/kernel/fs/fat.c" "$root/src/kernel/fs/path.c" \
    "$root/src/kernel/fs/vfs.c" "$root/src/kernel/fs/fs_ro.c" "$root/src/kernel/fs/iso9660.c" "$root/src/kernel/fs/ntfs_fs.c" "$root/src/kernel/fs/ntfs_ro.c" "$root/src/kernel/fs/mount.c" "$root/src/kernel/fs/pagefile.c" \
    "$root/src/kernel/core/bootlog.c" "$root/src/kernel/probes/fat_probes.c" \
    "$root/src/kernel/lib/sha256.c" "$root/src/kernel/lib/fmt.c" \
    "$root/tests/host/entropy/unavailable_stub.c" -o "$out/ata_test"

}
host_ata_run() {
"$out/ata_test"
for family in piix vmata vmdma via sis ali nv amd amd-timing amd-power resources transaction power-device addin-promise addin-highpoint addin-resources addin-raid addin-faults addin-transactions ataerr pccard; do
    "$out/ata_test" "$family"
done
# fx-ataerr: the libata EH policy units and the Linux v6.12 donor oracle.
python3 -B "$root/tests/host/ata_eh_sources_test.py"
# fx-piixmwdma: the PIIX/ICH MWDMA path against the Linux v6.12 ata_piix donor.
python3 -B "$root/tests/host/ata_piix_sources_test.py"
clang -std=c17 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -DFS_HOST \
    -I "$root/src/kernel/include" "$root/tests/host/ata_eh_unit_test.c" "$root/src/kernel/drivers/ata_eh.c" \
    -o "$out/ata_eh_unit_test"
"$out/ata_eh_unit_test"

}
dosvm_exceptions=0  # --dosvm-exceptions: shared fixtures, focused exception checks only
dosvm_doswinlag=0
if [[ ${1:-} == --dosvm-doswinlag ]]; then
    dosvm_doswinlag=1
    set -- --dosvm
fi
dosvm_duke3dsvga=0
dosvm_duke3daudio=0
if [[ ${1:-} == --dosvm-duke3daudio ]]; then
    dosvm_duke3daudio=1
    set -- --dosvm
fi
dosvm_dosvideo=0
dosvm_sanitizer=address,undefined
if [[ ${1:-} == --dosvm-dosvideo || ${1:-} == --dosvm-dosvideo-ubsan ]]; then
    dosvm_dosvideo=1
    if [[ $1 == --dosvm-dosvideo-ubsan ]]; then dosvm_sanitizer=undefined; fi
    set -- --dosvm
fi
if [[ ${1:-} == --dosvm-duke3dsvga ]]; then
    dosvm_duke3dsvga=1
    set -- --dosvm
fi
dosvm_keyboard=0
dosvm_cp850=0
if [[ ${1:-} == --dosvm-cp850 ]]; then
    dosvm_cp850=1
    set -- --dosvm
fi
dosvm_adpcm=0
dosvm_t26=0
dosvm_war2lag=0
dosvm_war2b=0
if [[ ${1:-} == --dosvm-war2b ]]; then
    dosvm_war2b=1
    set -- --dosvm
fi
dosvm_edid=0
dosvm_dosvesa=0
if [[ ${1:-} == --dosvm-dosvesa ]]; then
    dosvm_dosvesa=1
    set -- --dosvm
fi
if [[ ${1:-} == --dosvm-edid ]]; then
    dosvm_edid=1
    set -- --dosvm
fi
if [[ ${1:-} == --dosvm-war2lag ]]; then
    dosvm_war2lag=1
    set -- --dosvm
fi
if [[ ${1:-} == --dosvm-t26 ]]; then
    dosvm_t26=1
    set -- --dosvm
fi
if [[ ${1:-} == --dosvm-adpcm ]]; then
    dosvm_adpcm=1
    set -- --dosvm
fi
if [[ ${1:-} == --dosvm-keyboard ]]; then
    dosvm_keyboard=1
    set -- --dosvm
fi
dosvm_dosvga=0
if [[ ${1:-} == --dosvm-dosvga ]]; then
    dosvm_dosvga=1
    set -- --dosvm
fi
if [[ ${1:-} == --dosvm-exceptions ]]; then
    dosvm_exceptions=1
    set -- --dosvm
fi
# fx-stuckfire: mouse/key releases reach the DOS game in order (full screen, relay, 8042 inhibit).
dosvm_stuckfire=0
if [[ ${1:-} == --dosvm-stuckfire ]]; then
    dosvm_stuckfire=1
    set -- --dosvm
fi
# fx-irq5fix: Apogee/DOS/4GW sound test on IRQ 5 and 7 in protected mode only.
dosvm_irq5fix=0
if [[ ${1:-} == --dosvm-irq5fix ]]; then
    dosvm_irq5fix=1
    set -- --dosvm
fi
if [[ ${1:-} != --dosvm ]]; then
host_run_group bootmap2 python3 -B "$root/tests/host/test_bootmap2.py"
# review rv-hostpar-r2: checks that ran only in the --bootmap2/--bootmap3 modes
# (bootmap2 --core; bootmap3's boot-reservation builds, reservations()).
host_run_group bootmap2-core python3 -B "$root/tests/host/test_bootmap2.py" --core
host_run_group bootmap3 python3 -B "$root/tests/host/test_bootmap3.py"
host_run_group native-layout group_native_layout
sweep_unit python3 -B "$root/tests/host/test_play_observer.py"
sweep_unit python3 -B "$root/tests/host/test_kheap_limits.py"
sweep_unit python3 -B "$root/tests/host/test_kernel_boot_memory.py"

# f1-112: real COM arbitration, serial PnP/mouse codecs and virtual UART.
sweep_unit python3 -B "$root/tests/host/test_com.py"
python3 -B "$root/tests/host/test_serial_peripheral.py"

# f1-109: real ACPICA runtime and OSL, synthetic DSDT/SSDT, no guest/image.
python3 -B "$root/tests/host/acpi/run.py"
python3 -B "$root/tests/host/acpi/compile_target.py"
bash "$root/scripts/test/host_floppy_tests.sh"

# f3-49: standalone production DOS bridge/FAT/VFS harness, no guest image.
bash "$root/tests/host/dos/run_file_api.sh"
python3 -B "$root/tests/host/dos/test_cp850.py"
# fx-batchpause: the CiukiDOS shell fork's pins, patch 0003 and what it announces.
python3 -B "$root/tests/host/dos/test_unified_shell.py"
sweep_unit nice -n 19 python3 -B "$root/tests/host/test_batchpause_acceptance.py"
# fx-cfgloss: the candidate restart suite, its Win32 fixture and its overlay staging.
sweep_unit nice -n 19 python3 -B "$root/tests/host/test_cfgloss_acceptance.py"
bash "$root/tests/host/dos/run_persistent_saves.sh"
python3 "$root/tests/host/entropy/run.py"
python3 "$root/tests/host/entropy/run.py" --kernel

python3 "$root/tests/host/record_scope_test.py"
sweep_unit python3 -B -m unittest discover -s "$root/tests/host" -p test_hardware_check.py
# fx-sessionr2: kernel-only worker loops keep their scheduling points.
sweep_unit python3 -B -m unittest discover -s "$root/tests/host" -p test_worker_loops.py
sweep_unit python3 -B -m unittest discover -s "$root/tests/host" -p test_boot_modes.py
sweep_unit python3 -B -m unittest discover -s "$root/tests/host" -p test_splash_progress.py
sweep_unit python3 -B -m unittest discover -s "$root/tests/host" -p test_loader_menu.py
sweep_unit python3 -B -m unittest discover -s "$root/tests/host" -p test_dos_realmode.py
# G14: Startup menu, Step-by-step, ScanDisk message and boot-status sector
# (assembled loader), the kernel's boot-status/ASD module, and Registry
# Checker, System File Checker and the ScanDisk report text.
sweep_unit python3 -B -m unittest discover -s "$root/tests/host" -p test_startup_menu.py
# fx-selftest: model, check table (bare and T23 fakes), parser, loader entry.
sweep_unit python3 -B -m unittest discover -s "$root/tests/host" -p test_selftest.py
sweep_unit python3 -B -m unittest discover -s "$root/tests/host" -p test_accreg.py
clang -std=c17 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=undefined \
    -DFS_HOST -D_POSIX_C_SOURCE=200809L -pthread -I "$root/src/kernel/include" -I "$root/src/kernel/fs" \
    "$root/tests/host/bootstat_test.c" "$root/src/kernel/core/bootstat.c" -o "$out/bootstat_test"
"$out/bootstat_test"
sweep_unit python3 -B -m unittest discover -s "$root/tests/host" -p test_sysrecovery.py
# fx-ota: update packages (make_update.py, the kernel's manifest parser and
# BearSSL verifier with a throwaway key; the storage harness above cuts the apply).
sweep_unit python3 -B -m unittest discover -s "$root/tests/host" -p test_update_package.py
sweep_unit python3 -B -m unittest discover -s "$root/tests/host" -p test_update_layout.py
sweep_unit python3 -B -m unittest discover -s "$root/tests/host" -p test_update_stream.py
sweep_unit python3 -B -m unittest discover -s "$root/tests/host" -p test_updateux_reporting.py
python3 -B -m unittest discover -s "$root/tests/host/reliability" -p 'test_*.py'
sweep_unit nice -n 19 python3 -B "$root/tests/host/test_xddx.py"
sweep_unit nice -n 19 python3 -B "$root/tests/host/test_xddx_drm_legacy.py"
sweep_unit nice -n 19 python3 -B "$root/tests/host/test_xddx_i2c.py"
sweep_unit nice -n 19 python3 -B "$root/tests/host/test_xddx_ddc.py"
# fx-ddxi740: all seven release units on the unified server, source inventory,
# checked register/pixel/lifecycle model and target symbol/size audit.
sweep_unit nice -n 19 python3 -B "$root/tests/host/test_i740_ddx.py"
# fx-i740: i740 3D source census (no public 3D instruction encoding), ledger gap record.
sweep_unit nice -n 19 python3 -B "$root/tests/host/test_i740_3d_sources.py"
# fx-i740 round 2: grammar from the vendor driver (docs/design/i740-3d-commands.md): kernel verifier,
# LP_FIFO executor, 3D owner, chip model, mutation sweep; vendor streams cross-checked when the ignored archive exists.
sweep_unit nice -n 19 python3 -B "$root/tests/host/test_i740_3d.py"
# fx-i740win: the i740 window present on the production owner, the XFree86 DDX register model and the 3D chip
# model (the i740 entry of the per-family window present runner; its WGL path runs in test_i740_3d.py).
nice -n 19 python3 -B "$root/tests/host/test_gpuhist_window_present.py" i740
# fx-ddxchrome: upstream source/admission audit and shared EXA/I2C/arithmetic models.
sweep_unit nice -n 19 python3 -B "$root/tests/host/test_openchrome_ddx.py"
# fx-ddxintel: legacy i810 DDX, AGP ledger, VBE DDC, objects/regions models.
sweep_unit nice -n 19 python3 -B "$root/tests/host/test_intel_ddx.py"
sweep_unit nice -n 19 python3 -B "$root/tests/host/test_intel_bufmgr.py"
nice -n 19 python3 -B "$root/tests/host/test_vesa_ddx.py"
sweep_unit python3 -B "$root/tests/host/test_gpu_admission.py"
sweep_unit python3 -B "$root/tests/host/test_display_driver_model.py"
sweep_unit python3 -B "$root/tests/host/test_accellost.py"
sweep_unit python3 -B "$root/tests/host/test_radeon2d.py"
sweep_unit python3 -B "$root/tests/host/test_radeon3d.py"
sweep_unit python3 -B "$root/tests/host/test_nv2d.py"
# fx-gpunv render minor: NV04/NV20 capability screens on render files of the retained v3.3 device (drm.c,
# nv2d/mesa_owner.c, the Linux v3.3 nouveau port and Mesa 7.11.2 nouveau_vieux).
nice -n 19 python3 -B "$root/tests/host/test_nv2d_render.py"
sweep_unit nice -n 19 python3 -B "$root/tests/host/test_nv2d_rom.py"
# Nouveau DDX source inventory and driver-owned EXA pixmap prerequisites.
sweep_unit nice -n 19 python3 -B "$root/tests/host/test_nouveau_ddx.py"
sweep_unit python3 -B "$root/tests/host/test_riva128.py"
sweep_unit nice -n 19 python3 -B "$root/tests/host/test_riva_ddx.py"
sweep_unit python3 -B "$root/tests/host/test_intel2d.py"
# fx-i915 round 2: the port plus Mesa 7.11.2 i830 end to end through the
# intel2d DRM driver (tests/host/mesa_i915_kernel_test.c).
nice -n 19 python3 -B "$root/tests/host/test_i915_port.py" --mesa --freestanding-bufmgr
sweep_unit nice -n 19 python3 -B "$root/tests/host/test_i915_native_vm.py"
sweep_unit python3 -B "$root/tests/host/test_unichrome.py"
sweep_unit python3 -B "$root/tests/host/test_unichrome3d.py"
# Whole SiS DDX includes the production owner/resource gate.
sweep_unit nice -n 19 python3 -B "$root/tests/host/test_sis_ddx.py"
sweep_unit python3 -B "$root/tests/host/test_matrox.py"
sweep_unit nice -n 19 python3 -B "$root/tests/host/test_mga_ddx.py"
sweep_unit python3 -B "$root/tests/host/test_vmwaresvga.py"
sweep_unit python3 -B "$root/tests/host/test_trident_blade.py"
sweep_unit python3 -B "$root/tests/host/test_trident_ddx.py"
sweep_unit python3 -B "$root/tests/host/test_mach64.py"
sweep_unit python3 -B "$root/tests/host/test_rage128.py"
sweep_unit nice -n 19 python3 -B "$root/tests/host/test_r128_ddx.py"
sweep_unit python3 -B "$root/tests/host/test_rage3d.py"
sweep_unit python3 -B "$root/tests/host/test_cirrus_ddx.py"
sweep_unit python3 -B "$root/tests/host/test_cirrus.py"
sweep_unit python3 -B "$root/tests/host/test_tdfx.py"
# FIFO ownership at OPEN/submit and bounded polling on a stalled clock/bus.
sweep_unit nice -n 19 python3 -B "$root/tests/host/test_tdfx_mesa_platform.py"
# Complete original VSA-100 slave/SLI/AA programming and kernel compilation view.
sweep_unit nice -n 19 python3 -B "$root/tests/host/test_tdfx_napalm.py"
sweep_unit python3 -B "$root/tests/host/test_tdfx3d.py"
# fx-voodoo12: kernel owner of the Voodoo Graphics / Voodoo2 add-in boards (chip model).
sweep_unit nice -n 19 python3 -B "$root/tests/host/test_voodoo_ini.py"
python3 -B "$root/tests/host/test_voodoo.py"
# fx-voodoo12 round 2: Glide3x sst1/cvg client builds (store seam, glue) in real sessions on the chip model;
# round 4: the Glide game DLLs' window copy.
sweep_unit python3 -B "$root/tests/host/test_voodoo_glide.py"
# fx-voodoo12 round 2: the boards' GL provider and opengl32's selection; round 3: the Mesa 6.2.1 core with fxMesa.
sweep_unit python3 -B "$root/tests/host/test_voodoo_mesa.py"
# fx-voodoo12 round 3: the 3D add-in board's Display Properties tab and its 3dfx registry values.
sweep_unit python3 -B "$root/tests/host/test_voodoo_page.py"
# fx-voodoo12 round 3: the board as Direct3D's secondary adapter (opengl32 per adapter, DirectDraw, WineD3D patch).
sweep_unit python3 -B "$root/tests/host/test_voodoo_d3d.py"
# fx-voodoo12 round 4: the image payload (two GL modules, six Glide DLLs in C:\WINDOWS\SYSTEM, Mesa 6.2.1 notices).
sweep_unit python3 -B "$root/tests/host/test_voodoo_image.py"
sweep_unit python3 -B "$root/tests/host/test_s3legacy.py"
sweep_unit python3 -B "$root/tests/host/test_s3virge_ddx.py"
# fx-gpuhist: original sources, whole matching clients/core, shared DRI lifetime,
# complete-constructor OOM, CPU extent guards, record oracles and ViRGE GL model draws;
# complete original ViRGE DMA on shared ownership/copy/quarantine services;
# Trident colour decoding/shared-core submission and matching Mesa fallback.
sweep_unit python3 -B "$root/tests/host/test_gpuhist.py"
sweep_unit python3 -B "$root/tests/host/test_gpuhist_utah.py"
# fx-gpuhist round 17: ciukigl-riva128.dll behind opengl32's module selection (cm_* boundary, family 16,
# 5:5:5 lease admission, optional cm_flipped, production WGL front end, i686)
sweep_unit python3 -B "$root/tests/host/test_riva_module.py"
sweep_unit python3 -B "$root/tests/host/test_glmodules_image.py"
sweep_unit python3 -B "$root/tests/host/test_gpuhist_s3v3d.py"
# fx-gpuhist round 20: the ViRGE GL module (ciukigl-s3v) over the original Mesa 6.5.3 s3v client: cm_* boundary,
# client library, X-less DRI loader, kernel wire numbers and frontend compile (family 20); the PE link is test_glmodules_image.py
sweep_unit python3 -B "$root/tests/host/test_gpuhist_s3v_module.py"
# fx-tridentxp round 3: one Trident DRM frontend (private id 21) for the Blade and XP engines on the real transport,
# the ciukigl-trident module (cm_* boundary, client library, X-less loader) against the real owner/verifiers with the
# Blade and XP chip models; the PE link and staging are test_glmodules_image.py
sweep_unit nice -n 19 python3 -B "$root/tests/host/test_trident_module.py"
sweep_unit python3 -B "$root/tests/host/test_intel_legacy_video.py"
sweep_unit python3 -B "$root/tests/host/test_neomagic.py"
sweep_unit python3 -B "$root/tests/host/test_chipshiqv.py"
sweep_unit python3 -B "$root/tests/host/test_display_commands.py"
sweep_unit python3 -B "$root/tests/host/test_display_driver_names.py"
sweep_unit python3 -B "$root/tests/host/test_savage_family.py"
python3 -B "$root/tests/host/test_savage_ddx.py"
sweep_unit python3 -B "$root/tests/host/test_savage_reset.py"
# fx-followups7: the 3D service suite takes about 88 minutes whole and two single
# tests exceed 15 minutes, so it runs in the parts of tests/host/test_render3d.py
# (--check-parts verifies that they cover every test and call exactly once).
# fx-hostred2b: the parts are the groups of tests.host.test_render3d in
# tests/host/suite_groups.json; under --without-suite-groups the sweep runs them.
python3 -B "$root/tests/host/test_render3d.py" --check-parts
if ((!suite_groups_external)); then
    for part in $(python3 -B "$root/tests/host/test_render3d.py" --list-parts | cut -d' ' -f1); do
        python3 -B "$root/tests/host/test_render3d.py" --part "$part"
    done
fi
sweep_unit python3 -B "$root/tests/host/test_mesa_savage.py"
sweep_unit python3 -B "$root/tests/host/test_q3perf3.py"
# fx-q3cpu round 5/6: the Savage DRI shadow status page on the production
# owner and DDX; CONTROL_REF of rage128/radeon/unichrome/nouveau (i686).
python3 -B "$root/tests/host/test_savage_shadow.py"
# fx-bciwc: the write-combining BCI store on a reordering bus model and its
# word-order qualification on the production owner.
python3 -B "$root/tests/host/test_savage_bciwc.py"
sweep_unit python3 -B "$root/tests/host/test_mesa_ref_wire.py"
sweep_unit python3 -B "$root/tests/host/test_mesa_wgl.py"
sweep_unit python3 -B "$root/tests/host/test_mesa_mga.py"
sweep_unit python3 -B "$root/tests/host/test_mesa_mga_wgl.py"
sweep_unit python3 -B "$root/tests/host/test_mesa_sis.py"
sweep_unit python3 -B "$root/tests/host/test_mesa_sis_wgl.py"
sweep_unit python3 -B "$root/tests/host/test_mesa_i810.py"
sweep_unit python3 -B "$root/tests/host/test_mesa_i810_wgl.py"
sweep_unit python3 -B "$root/tests/host/test_mesa_unichrome.py"
sweep_unit python3 -B "$root/tests/host/test_mesa_unichrome_wgl.py"
# fx-viadrm: the whole Linux v6.1.100 VIA DRM module (AGP ring, IRQ/vblank,
# PCI DMA blit, XvMC futex) against a VIA hardware model; i686 objects.
python3 -B "$root/tests/host/test_via_drm.py"
# fx-intelops round 3 item 3: the whole Linux v6.1.100 i810 DRM module
# against an i810 model (ring executor, status page); i686 objects.
python3 -B "$root/tests/host/test_i810_drm.py"
# fx-legacydrm: the shared DRI1 interrupt and vblank core (radeon, r128 interrupts).
sweep_unit python3 -B "$root/tests/host/test_dri1_irq.py"
sweep_unit python3 -B "$root/tests/host/test_mesa_r128.py"
sweep_unit python3 -B "$root/tests/host/test_mesa_r128_wgl.py"
sweep_unit python3 -B "$root/tests/host/test_mesa_radeon.py"
sweep_unit python3 -B "$root/tests/host/test_mesa_radeon_wgl.py"
sweep_unit python3 -B "$root/tests/host/test_mesa_radeon_gem.py"
# rv-hostred2b: under the parallel sweep the module's own unit runs the native tier (main(argv), one TestCase).
if ((!suite_groups_external)); then
    nice -n 19 python3 -B "$root/tests/host/test_mesa_radeon_kms_wgl.py"
fi
if [[ ${CIUKI_SKIP_I386:-0} != 1 ]]; then
    nice -n 19 python3 -B "$root/tests/host/test_mesa_radeon_kms_wgl.py" --i386
fi
if [[ ${CIUKI_SKIP_H1:-0} == 1 || ${CIUKI_SKIP_I386:-0} == 1 ]]; then
    python3 -B "$root/tests/host/test_radeon_kms.py" --skip-h1
else
    sweep_unit python3 -B "$root/tests/host/test_radeon_kms.py"
fi
python3 -B "$root/tests/host/test_gallium_r300.py"
sweep_unit python3 -B "$root/tests/host/test_mesa_tdfx.py"
python3 -B "$root/tests/host/test_mesa_tdfx.py" --sli
python3 -B "$root/tests/host/test_mesa_tdfx_wgl.py" --sli
sweep_unit python3 -B "$root/tests/host/test_mesa_tdfx_wgl.py"
sweep_unit python3 -B "$root/tests/host/test_mesa_mach64.py"
sweep_unit python3 -B "$root/tests/host/test_mesa_mach64_wgl.py"
sweep_unit python3 -B "$root/tests/host/test_savage_qualification.py"
sweep_unit python3 -B "$root/tests/host/test_i8103d.py"
sweep_unit python3 -B "$root/tests/host/test_matrox3d.py"
sweep_unit python3 -B "$root/tests/host/test_mach64_3d.py"
sweep_unit python3 -B "$root/tests/host/test_vmwaresvga3d.py"
sweep_unit host_h1 python3 -B "$root/tests/host/test_vmwaresvga3d_h1.py"
# fx-svga: the Linux 6.1.100 vmwgfx module (transport, TTM/GMR/MOB, resources,
# execbuf verifier, clients through vmw_ioctls[]) against the SVGA II model.
python3 -B "$root/tests/host/test_vmwgfx_port.py"
host_h1 python3 -B "$root/tests/host/test_vmwgfx_port.py" --m32
# fx-chromeh6 part 2: the whole VIA Chrome9 module (rxrbln/via-chrome9 f27a5925) on the Linux 6.1.100
# layer against the VX900 model: sources, parameters, patches, i686 objects, ring/marker/IRQ scenarios.
python3 -B "$root/tests/host/test_chrome9_port.py"
host_h1 python3 -B "$root/tests/host/test_chrome9_port.py" --m32
# fx-chromeh6 part 3: the kernel owner of 1106:7122 (unichrome/chrome9_owner.c, UNICHROM.CKM provider 1)
# binding that module: claims, windows, accessors, lease, render3d/adapter, stop and hand-back, i686 imports;
# xf86-video-modesetting 0.9.0 on xddx driving the module's fixed_iga1 KMS (DVI, clone, cursor), i686 exports.
python3 -B "$root/tests/host/test_chrome9_ddx.py"
host_h1 python3 -B "$root/tests/host/test_chrome9_ddx.py" --m32
python3 -B "$root/tests/host/test_chrome9_owner.py"
# fx-chromeh6 part 6 (review r1 finding 19): the owner under UBSan alone and the UNICHROM.CKM module stage
# (every import of the staged module in the kernel's export table), as the validation record cites them.
python3 -B "$root/tests/host/test_chrome9_owner.py" --ubsan
python3 -B "$root/tests/host/test_chrome9_owner.py" --module-stage
host_h1 python3 -B "$root/tests/host/test_chrome9_owner.py" --m32
# fx-chromeh6 part 4: the Mesa 26.2.2 Chrome9 Gallium driver back-ported onto the 21.3.9 core -> the WGL
# bridge -> the owner's render3d layout/validate/execute -> the Chrome9 module -> VX900 model, all sanitized
# (clear, texture, readback, fixed-function, window present, control flow).
python3 -B "$root/tests/host/test_gallium_chrome9_e2e.py"
# fx-chromeh6 part 5: the Mesa 26.2.2 nir_opt_shrink_vectors back-ported as the fourth 26.2.2 NIR unit:
# the upstream unit tests translated onto the 21.3.9 core plus the back-port's own cases (leading components,
# offsets, sparse, phis, the driver's fixpoint), each against the 21.3.9 pass, nir_validate on, sanitized.
python3 -B "$root/tests/host/test_chrome9_nir26.py"
# fx-svga round 2: xf86-video-vmware 13.4.0 legacy path on xddx against the SVGA II 2D model;
# round 3: the 2D owner glue (vmwaresvga/ddx.c) on it and the owner measurement (test_owner_glue).
sweep_unit nice -n 19 python3 -B "$root/tests/host/test_vmware_ddx.py"
# fx-svga round 2: the svga Gallium family on the MG21 module and its libdrm personality (builds the Gallium core).
python3 -B "$root/tests/host/test_gallium_svga.py"
# fx-svga round 2: Mesa svga -> libdrm personality -> Linux 6.1.100 vmwgfx port -> SVGA II model, all sanitized.
python3 -B "$root/tests/host/test_gallium_svga_e2e.py"
sweep_unit python3 -B "$root/tests/host/test_sis3d.py"
sweep_unit host_h1 python3 -B "$root/tests/host/test_sis3d_h1.py"
python3 -B -m unittest discover -s "$root/tests/host/ndis" -p test_package.py
nice -n 19 python3 -B -m unittest discover -s "$root/tests/host/ndis" -p test_admission.py
nice -n 19 python3 -B -m unittest discover -s "$root/tests/host/ndis" -p test_reg_effects.py
nice -n 19 python3 -B -m unittest discover -s "$root/tests/host/ndis" -p test_registry_participant.py
nice -n 19 python3 -B -m unittest discover -s "$root/tests/host/ndis" -p test_ansi.py
# fx-followups9: as a module from the repo root, so its in-test imports (tests.host.*) resolve as they do for a
# direct `python3 -m unittest tests.host.test_presenter_display`; run as a script, sys.path[0] is tests/host.
(cd "$root" && sweep_unit python3 -B -m unittest tests.host.test_presenter_display \
  tests.host.test_modeseam.ModeseamTests.test_boot162_sequences_and_parent \
  tests.host.test_modeseam.ModeseamTests.test_desktop_sequences \
  tests.host.test_modeseam.ModeseamTests.test_resource_join \
  tests.host.test_modeseam.ModeseamTests.test_round3_rejects_round2 \
  tests.host.test_modeseam.ModeseamTests.test_round3_chain \
  tests.host.test_modeseam.ModeseamTests.test_round3_records \
  tests.host.test_hlmenu5 tests.host.test_hlmenu6 tests.host.test_hlmenu7)
sweep_unit python3 -B "$root/tests/host/test_display_fallback.py"
sweep_unit python3 -B "$root/tests/host/test_display_modes.py" DisplayTests.test_kernel_switch
python3 -B "$root/tests/host/test_edid.py"
python3 -B "$root/tests/host/test_edid.py" --loader
python3 -B "$root/tests/host/test_edid.py" --boot-fallback
python3 -B "$root/tests/host/test_edid.py" --indexed
sweep_unit python3 -B "$root/tests/host/test_display_modes.py" DisplayTests.test_checkpoint_queue
# fx-trust-hw: DOS full-screen VGA readback is diagnostics; a floating bus refuses.
clang -std=c17 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
    -I "$root/src/kernel/include" "$root/tests/host/vga_readback_test.c" \
    "$root/src/kernel/vm/vga_hardware.c" "$root/src/kernel/vm/virtual_vga.c" -o "$out/vga_readback_test"
ASAN_OPTIONS=detect_leaks=0 "$out/vga_readback_test"
clang -std=c17 -O1 -g -Wall -Wextra -Werror -ffunction-sections -fdata-sections \
    -Wl,--gc-sections -fsanitize=address,undefined -I "$root/src/kernel/include" \
    "$root/tests/host/record_runtime_test.c" "$root/src/kernel/lib/fmt.c" -o "$out/record_runtime_test"
"$out/record_runtime_test"
clang -std=c17 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -pthread \
    -I "$root/src/kernel/include" "$root/tests/host/serial_audio_test.c" "$root/src/kernel/lib/fmt.c" -o "$out/serial_audio_test"
sweep_unit python3 -B -m unittest discover -s "$root/tests/host" -p test_kernel_latency.py
# fx-kstart: every created kernel task is started or handed to a documented starter.
sweep_unit python3 -B "$root/tests/host/test_kernel_task_start.py"
sweep_unit python3 -B "$root/tests/host/test_general_speed.py"
"$out/serial_audio_test"
# fx-acc2-safe: production reset entry points must drain the software queue
# before inspecting TEMT or touching the reset hardware.
clang -std=c17 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -pthread \
    -I "$root/src/kernel/include" "$root/tests/host/reboot_serial_test.c" \
    "$root/src/kernel/lib/fmt.c" -o "$out/reboot_serial_test"
"$out/reboot_serial_test"
# fx-reboot43: production reset port writes and the bounded fallback chain.
clang -std=c17 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
    -I "$root/src/kernel/include" "$root/tests/host/reboot43_test.c" -o "$out/reboot43_test"
"$out/reboot43_test"
clang -std=c17 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -pthread \
    -ffunction-sections -fdata-sections -Wl,--gc-sections \
    -I "$root/src/kernel/include" "$root/tests/host/serial_record_test.c" "$root/src/kernel/lib/fmt.c" -o "$out/serial_record_test"
"$out/serial_record_test"
clang -std=c17 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
    -DFS_HOST -D_POSIX_C_SOURCE=200809L -pthread -I "$root/src/kernel/include" \
    "$root/tests/host/bootlog_test.c" -o "$out/bootlog_test"
clang -std=c17 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
    -DFS_HOST -D_POSIX_C_SOURCE=200809L -pthread -I "$root/src/kernel/include" \
    "$root/tests/host/blackbox_test.c" -o "$out/blackbox_test"
"$out/blackbox_test"
"$out/bootlog_test"
sweep_unit nice -n 19 python3 -B "$root/tests/host/test_shutdown_layout.py"
# fx-ota netlog: queue, settings, RFC 5424/5426 format, frames, panic path,
# and the development-PC receiver (its real-stack case: tests/host/lwip/run.py).
clang -std=c17 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
    -DNETLOG_HOST -D_POSIX_C_SOURCE=200809L -D_ISOC11_SOURCE -pthread -I "$root/src/kernel/include" \
    "$root/tests/host/netlog_test.c" "$root/src/kernel/core/netlog.c" -o "$out/netlog_test"
"$out/netlog_test"
sweep_unit python3 -B "$root/tests/host/test_netlog_recv.py"
# fx-ota ssh: port layer, pinned Dropbear patch, kernel hooks, key provisioning
# (wired by the lead at the img34 integration; the lane left it unwired).
sweep_unit python3 -B -m unittest discover -s "$root/tests/host" -p test_sshd.py
# fx-t31-ui: the motion-time hardware pointer's tracker core.
clang -std=c17 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
    -I "$root/src/kernel/include" "$root/tests/host/pointer_track_core_test.c" -o "$out/pointer_track_core_test"
"$out/pointer_track_core_test"
sweep_unit nice -n 19 python3 -B "$root/tests/host/test_mouseaccel.py"
# G13 (ER-2): the fatal-error screen text and its restart choice.
clang -std=c17 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
    -I "$root/src/kernel/include" "$root/tests/host/fatal_test.c" \
    "$root/src/kernel/lib/fmt.c" "$root/src/kernel/lib/string.c" -o "$out/fatal_test"
"$out/fatal_test"
sweep_unit python3 "$root/tests/host/test_system_stalls.py"
python3 "$root/tests/host/fbdev_fixture_size_test.py"

bash "$root/scripts/test/host_abi_tests.sh"

# f1-114: physical LPT register/8237, native and INT17 models.
sweep_unit python3 "$root/tests/host/test_lpt.py"

# fx-sbirq5: one SB16 IRQ (5) across the model, BLASTER, generated game files and title plans.
sweep_unit python3 -B "$root/tests/host/test_sbirq5.py"
# fx-irq5fix: staged installed trees carry the VM card's IRQ in each SETUP's own field.
sweep_unit python3 -B "$root/tests/host/test_irq5fix.py"

# f2-41: exact production snapshot and read-only user marshalling.
clang -std=c17 -O1 -g -Wall -Wextra -Werror -ffunction-sections -fdata-sections \
    -fsanitize=address,undefined -fno-sanitize-recover=undefined -I "$root/src/kernel/include" \
    "$root/tests/host/devices_test.c" "$root/src/kernel/drivers/ac97_codec.c" \
    -Wl,--gc-sections -o "$out/devices_test"
# fx-aboutui: CPUID cache descriptor decoding.
clang -std=c17 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=undefined \
    -I "$root/src/kernel/include" "$root/tests/host/cpuid_cache_test.c" -o "$out/cpuid_cache_test"
"$out/cpuid_cache_test"
sweep_unit python3 -B -m unittest discover -s "$root/tests/host" -p test_hwreport.py
sweep_unit nice -n 19 python3 -B -m unittest discover -s "$root/tests/host" -p test_logupload.py
sweep_unit nice -n 19 python3 -B -m unittest discover -s "$root/tests/host" -p test_logupload_tls.py
# fx-reportdest: the manual upload destination and bilingual collector frames.
sweep_unit nice -n 19 python3 -B -m unittest discover -s "$root/tests/host" -p test_reportdest.py
"$out/devices_test"
# fx-ndis round 17: CardBus buses behind PCI-to-CardBus bridges (registry.c pci_scan).
clang -std=gnu11 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all \
    -ffunction-sections -fdata-sections -Wl,--gc-sections -I "$root/src/kernel/include" \
    "$root/tests/host/registry_cardbus_test.c" -o "$out/registry_cardbus_test"
ASAN_OPTIONS=detect_leaks=0 "$out/registry_cardbus_test"
# fx-gpuplat round 5: BAR sizes measured once at enumeration (registry.c pci_size_bars).
clang -std=gnu11 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all \
    -ffunction-sections -fdata-sections -Wl,--gc-sections -I "$root/src/kernel/include" \
    "$root/tests/host/registry_bar_size_test.c" -o "$out/registry_bar_size_test"
"$out/registry_bar_size_test"
# fx-cardbus: the registry's hot-plug inventory (CardBus functions come and go
# with their card) and the Linux v6.12 PC Card port on the simulated laptop
# (tests/host/pcmcia/run.sh: i386 build, ASan/UBSan, two compile jobs, bounded run).
clang -std=gnu11 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all \
    -ffunction-sections -fdata-sections -Wl,--gc-sections -I "$root/src/kernel/include" \
    "$root/tests/host/registry_hotplug_test.c" -o "$out/registry_hotplug_test"
ASAN_OPTIONS=detect_leaks=0 "$out/registry_hotplug_test"
# fx-cardbus round 2: Linux's ISA autoprobe states on the 8259A (arch/irq_autoprobe.c).
clang -std=gnu11 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all \
    -I "$root/src/kernel/include" "$root/tests/host/irq_autoprobe_test.c" -o "$out/irq_autoprobe_test"
"$out/irq_autoprobe_test"
nice -n 19 bash "$root/tests/host/pcmcia/run.sh"

clang -std=c17 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
    -I "$root/src/kernel/include" "$root/tests/host/kernel_lib_test.c" -o "$out/kernel_lib_test"
"$out/kernel_lib_test"
# fx-q3io round 2: the i686 kernel memcpy/memmove/memset (string
# instructions) against the former byte loops, built for i386 so the
# kernel's own code runs: alignments, sizes, overlap, DF clear.
clang -m32 -std=c17 -D_POSIX_C_SOURCE=200809L -O2 -g -fno-builtin -mno-sse -mno-mmx -Wall -Wextra -Werror \
    -fsanitize=address,undefined -fno-sanitize-recover=all \
    -I "$root/src/kernel/include" "$root/tests/host/kernel_string_test.c" -o "$out/kernel_string_test"
host_h1 "$out/kernel_string_test"
# fx-q3dm17: TSC cycles to microseconds by multiply and shift (ciuki/tsc_scale.h,
# the Savage owner's clock) against the exact division, built for i386.
clang -m32 -std=c17 -D_POSIX_C_SOURCE=200809L -O2 -g -Wall -Wextra -Werror \
    -fsanitize=address,undefined -fno-sanitize-recover=all \
    -I "$root/src/kernel/include" "$root/tests/host/tsc_scale_test.c" -o "$out/tsc_scale_test"
host_h1 "$out/tsc_scale_test"

clang -std=c17 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
    -I "$root/src/kernel/include" "$root/tests/host/runtime_init_test.c" -o "$out/runtime_init_test"

clang -std=c17 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
    -I "$root/src/kernel/include" "$root/tests/host/record_guard_test.c" -o "$out/record_guard_test"
"$out/record_guard_test"
"$out/runtime_init_test"
# fx-hlpanic: every panic path writes its context and EBP caller chain
# before the PANIC record, on the serial, black-box and network-log sinks.
clang -std=c17 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -fno-omit-frame-pointer \
    -I "$root/src/kernel/include" "$root/tests/host/panic_records_test.c" -o "$out/panic_records_test"
"$out/panic_records_test"

clang -std=c17 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
    -I "$root/src/kernel/include" "$root/tests/host/record_guard_test.c" -o "$out/record_guard_test"
"$out/record_guard_test"

clang -std=c17 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
    -DFS_HOST -D_POSIX_C_SOURCE=200809L -pthread -I "$root/src/kernel/include" \
    "$root/tests/host/rtc_test.c" "$root/src/kernel/fs/fs_port.c" -o "$out/rtc_test"
"$out/rtc_test"

# G1: POSIX TZ rules and the bundled zone table against the host C library,
# and libciuki's localtime/mktime/tzset over the same evaluator.
clang -std=c17 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=undefined \
    -I "$root/src/kernel/include" "$root/tests/host/tzrule_test.c" "$root/src/kernel/lib/tzrule.c" -o "$out/tzrule_test"
"$out/tzrule_test"
clang -std=c17 -O1 -g -Wall -Wextra -Werror -Wno-macro-redefined -fsanitize=address,undefined -fno-sanitize-recover=undefined \
    -I "$root/tests/host/libciuki_tz" -I "$root/src/kernel/include" -idirafter "$root/sdk/sysroot-overlay/include" \
    "$root/tests/host/libciuki_tz/tz_test.c" -o "$out/libciuki_tz_test"
"$out/libciuki_tz_test"

clang -std=c17 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
    -I "$root/src/kernel/include" "$root/tests/host/kernel_sync_test.c" \
    "$root/tests/host/entropy/unavailable_stub.c" -o "$out/kernel_sync_test"
"$out/kernel_sync_test"

# fx-irqchain round 3: the reader of `[irq] quarantined` (mode=poll = line
# disabled, devices polled; mode=masked / no mode = devices lost) and the
# kernel's record formats it reads.
sweep_unit python3 -B "$root/tests/host/test_irq_records.py"
sweep_unit python3 -B "$root/tests/host/test_registry_rollback.py"
# fx-5 follow-up: cross-object kmutex nestings keep their explicit levels.
sweep_unit python3 -B -m unittest discover -s "$root/tests/host" -p test_lock_levels.py
clang -std=c17 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=undefined \
    -I "$root/src/kernel/include" "$root/tests/host/pci_irq_test.c" -o "$out/pci_irq_test"
"$out/pci_irq_test"
# fx-pirq round 3: the resume call sites (ACPI and APM) in source order.
python3 -B "$root/tests/host/pci_irq_sources_test.py"

host_i8042

host_ata_build

# M1: production PMM/VMM/user mappings, ledger and generation-safe pins.
# Context violations are diagnostic in production; strictness is opt-in here.
for ledger_mode in normal strict; do
    ledger_flags=()
    if [[ "$ledger_mode" == strict ]]; then ledger_flags+=(-DCIUKI_LEDGER_STRICT); fi
    clang -std=c17 -O1 -g -Wall -Wextra -Werror -ffunction-sections -fdata-sections \
        -Wl,--gc-sections -fsanitize=address,undefined "${ledger_flags[@]}" -I "$root/src/kernel/include" \
        "$root/tests/host/ledger_test.c" -o "$out/ledger_test_$ledger_mode"
    "$out/ledger_test_$ledger_mode"
done

# M3: actual global sampler/scanner with controlled accessed-bit traces.
clang -std=c17 -O1 -g -Wall -Wextra -Werror -ffunction-sections -fdata-sections \
    -Wl,--gc-sections -fsanitize=address,undefined -I "$root/src/kernel/include" \
    "$root/tests/host/reclaim_test.c" -o "$out/reclaim_test"
"$out/reclaim_test"

# M4 (f0-49): pager, backing slots, page-out/page-in, prewrite, lock order,
# on the production PMM/ledger/VMM/uaddr/reclaim with a host storage model.
clang -std=c17 -O1 -g -Wall -Wextra -Werror -ffunction-sections -fdata-sections \
    -Wl,--gc-sections -fsanitize=address,undefined -I "$root/src/kernel/include" \
    "$root/tests/host/pager_test.c" -o "$out/pager_test"
"$out/pager_test"
# fx-commitwait: every task-context commit admission goes through ledger_admit
# (waits for the pagefile to grow before it refuses, Windows 98 dynamic swap file).
sweep_unit python3 -B -m unittest discover -s "$root/tests/host" -p test_commit_admission.py

# fx-q3kernel: the kernel formatter (flags, width, precision, '*') against
# libc, and every format string in src/kernel uses only what it implements.
sweep_unit python3 -B "$root/tests/host/test_klog_formats.py"

# f4-04: the physical allocator's contiguous run behind the NTFS mount workspace.
# fx-q3kernel: runs start at the zone hint (no IF-clear section per word).
clang -std=c17 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
    -I "$root/src/kernel/include" "$root/tests/host/pmm_contig_test.c" -o "$out/pmm_contig_test"
"$out/pmm_contig_test"
host_ata_run

# fx-sata: real register/packet engines, native ownership and pinned donor tables.
bash "$root/tests/host/sata_run.sh"

clang -std=c17 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
    -I "$root/src/kernel/include" "$root/tests/host/sha256_test.c" \
    "$root/src/kernel/lib/sha256.c" -o "$out/sha256_test"
"$out/sha256_test"

# Call 73: ACPI soft-off discovery (RSDP/RSDT/XSDT/FADT/DSDT and \_S5).
clang -std=c17 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
    -I "$root/src/kernel/include" "$root/tests/host/power_test.c" -o "$out/power_test"
"$out/power_test"
clang -std=c17 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
    -ffunction-sections -fdata-sections -Wl,--gc-sections \
    -I "$root/src/kernel/include" "$root/tests/host/power_runtime_test.c" \
    "$root/tests/host/security/subject_fixture.c" -o "$out/power_runtime_test"
"$out/power_runtime_test"
# fx-t34-reboot: the previous-shutdown reading of the black-box replay and
# the restart watchdog of call 73.
clang -std=c17 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
    -I "$root/src/kernel/include" "$root/tests/host/power_stage_test.c" -o "$out/power_stage_test"
"$out/power_stage_test"
# fx-acpioff: the ACPI S5 register fallback (SCI_EN handshake, status/GPE
# clearing, PM1a/PM1b writes, bounds, registry owner refusal, hint states).
clang -std=c17 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
    -I "$root/src/kernel/include" "$root/tests/host/power_s5_test.c" -o "$out/power_s5_test"
"$out/power_s5_test"
clang -std=c17 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
    -I "$root/sdk/sysroot-overlay/include" -I "$root/src/kernel/include" \
    "$root/tests/host/power_sdk_test.c" -o "$out/power_sdk_test"
"$out/power_sdk_test"

# f1-121: real-mode APM BIOS model and exclusive production provider.
clang -std=c17 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
    -I "$root/src/kernel/include" -D_POSIX_C_SOURCE=200809L "$root/tests/host/apm_test.c" \
    "$root/src/kernel/core/apm.c" -o "$out/apm_test"
"$out/apm_test"
clang -std=c17 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
    -I "$root/src/kernel/include" "$root/tests/host/apm_platform_test.c" \
    "$root/src/kernel/core/apm.c" "$root/src/kernel/core/apm_ports.c" -o "$out/apm_platform_test"
"$out/apm_platform_test"
# fx-18: T23-shaped APM BIOS on firmware-owned ACPI (port window, EC hold,
# battery units, events, soft-off, ACPI handoff, OS-owned exclusion).
clang -std=c17 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
    -I "$root/src/kernel/include" "$root/tests/host/apm_t23_test.c" \
    "$root/src/kernel/core/apm.c" "$root/src/kernel/core/apm_ports.c" -o "$out/apm_t23_test"
"$out/apm_t23_test"
# fx-powerdisp: backlight model (Linux acpi_video.c/thinkpad_acpi.c sequences) and the call-73 record.
clang -std=c17 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
    -I "$root/src/kernel/include" "$root/tests/host/backlight_test.c" \
    "$root/src/kernel/core/backlight_model.c" -o "$out/backlight_test"
"$out/backlight_test"
# fx-idlework2: the /dev/session power serial on the production arbiter (moves only for the facts the desktop acts on).
clang -std=c17 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
    -I "$root/src/kernel/include" "$root/tests/host/session_power_test.c" -o "$out/session_power_test"
"$out/session_power_test"
# fx-brightset: ThinkPad \CMOS brightness (T23 DSDT AML signature, SMI mailbox, read-back proof, UCMS steps).
clang -std=c17 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
    -I "$root/src/kernel/include" "$root/tests/host/thinkpad_cmos_test.c" \
    "$root/src/kernel/drivers/thinkpad_cmos.c" -o "$out/thinkpad_cmos_test"
"$out/thinkpad_cmos_test"
# fx-sessionr2: scheduler stall watchdog (timer IRQ names the task that holds the CPU; PID 1 livelock schedule).
clang -std=c17 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=undefined \
    -I "$root/src/kernel/include" "$root/tests/host/sched_watchdog_test.c" -o "$out/sched_watchdog_test"
"$out/sched_watchdog_test"
# fx-hangdiag: NMI hard-lockup detector, soft-lockup push, ICH TCO reset of
# last resort and the next boot's report, on a simulated T23 (ICH3-M, P6).
clang -std=c17 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=undefined \
    -DNETLOG_HOST -D_POSIX_C_SOURCE=200809L -D_ISOC11_SOURCE -pthread -I "$root/src/kernel/include" \
    "$root/tests/host/hangdiag_test.c" "$root/src/kernel/core/hangdiag_model.c" "$root/src/kernel/core/netlog.c" \
    -o "$out/hangdiag_test"
"$out/hangdiag_test"
# fx-hungdump: hung-task detector (dependent waits, polling edges), desktop
# liveness, Alt+SysRq+T/W and the task-state dump, on fake tasks and stacks.
clang -std=c17 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=undefined \
    -D_GNU_SOURCE -I "$root/src/kernel/include" "$root/tests/host/hungtask_test.c" -o "$out/hungtask_test"
"$out/hungtask_test"
# APM suspend-service owner: call-73 stop path as quiesce_dma, PIC/PIT/RTC resume.
clang -std=c17 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
    -I "$root/src/kernel/include" "$root/tests/host/power_platform_test.c" \
    "$root/src/kernel/core/apm.c" "$root/src/kernel/core/apm_ports.c" -o "$out/power_platform_test"
"$out/power_platform_test"
clang -std=c17 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
    -I "$root/src/kernel/include" "$root/tests/host/storage_power_test.c" -o "$out/storage_power_test"
"$out/storage_power_test"
clang -std=c17 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
    -I "$root/src/kernel/include" "$root/tests/host/power_sleep_test.c" -o "$out/power_sleep_test"
"$out/power_sleep_test"
# fx-cardbus round 2: the standby transaction with the PC Card stage.
clang -std=c17 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
    -I "$root/src/kernel/include" "$root/tests/host/power_pccard_test.c" -o "$out/power_pccard_test"
"$out/power_pccard_test"
clang -std=c17 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
    -I "$root/src/kernel/include" "$root/tests/host/sleep_context_test.c" -o "$out/sleep_context_test"
"$out/sleep_context_test"

# FPU/SIMD audit classifier: a fixture with x87, MMX and SSE instructions
# must be flagged; integer code must not.
fx="$out/audit_fixture.asm"
cat > "$fx" <<'ASM'
bits 32
section .text
global simd_fixture, integer_fixture
simd_fixture:
    fld1
    addss xmm0, xmm1
    pxor mm0, mm1
    paddd mm0, mm1
    movaps xmm0, xmm1
    cvtsi2ss xmm0, eax
    movss xmm0, xmm1
    cmpsd xmm0, xmm1, 0
    ret
integer_fixture:
    push eax
    pop eax
    pause
    add eax, ebx
    movsb
    movsd
    cmpsb
    ret
ASM
nasm -f elf32 "$fx" -o "$out/audit_fixture.o"
python3 - "$out/audit_fixture.o" "$root" <<'PY'
import subprocess, sys, importlib.util
spec = importlib.util.spec_from_file_location("bk", sys.argv[2] + "/scripts/build_kernel.py")
bk = importlib.util.module_from_spec(spec); spec.loader.exec_module(bk)
dis = subprocess.run(["llvm-objdump", "-d", "--no-show-raw-insn", sys.argv[1]], capture_output=True, text=True, check=True).stdout
bad = bk.audit_disassembly(dis, {})
simd = [b for b in bad if b.startswith("simd_fixture")]
integer = [b for b in bad if b.startswith("integer_fixture")]
assert len(simd) == 8, simd
assert not integer, integer
assert "-fstack-protector-strong" in bk.CFLAGS
assert "-fno-stack-protector" not in bk.CFLAGS
assert "-mstack-protector-guard=global" in bk.CFLAGS
out = bk.ROOT / "build/host"
source = out / "stackprot_fixture.c"
source.write_text("extern void consume(char *); void guarded(void) { char b[64]; consume(b); }\n")
obj = out / "stackprot_fixture.o"
subprocess.run(["clang", *bk.CFLAGS, "-c", str(source), "-o", str(obj)], check=True)
fixture = subprocess.run(["llvm-objdump", "-dr", "--no-show-raw-insn", str(obj)], capture_output=True, text=True, check=True).stdout
assert "__stack_chk_guard" in fixture and "__stack_chk_fail" in fixture, fixture
assert not bk.audit_disassembly(fixture, {}), fixture
print("audit classifier fixture: PASS")
print("stack protector build flag/instrumentation/integer audit: PASS")
PY

# F1 framebuffer presenter and probe with heap-backed LFB fixtures.
clang -std=c17 -O1 -g -Wall -Wextra -Werror -Wno-pointer-to-int-cast \
    -ffunction-sections -fdata-sections -Wl,--gc-sections -fsanitize=address,undefined \
    -I "$root/src/kernel/include" "$root/tests/host/mtrr_test.c" -o "$out/mtrr_test"
"$out/mtrr_test"
# f6-21b: kernel PDEs identical in every directory across runtime allocations.
clang -std=c17 -O1 -g -Wall -Wextra -Werror -Wno-pointer-to-int-cast \
    -ffunction-sections -fdata-sections -Wl,--gc-sections -fsanitize=address,undefined \
    -I "$root/src/kernel/include" "$root/tests/host/kernel_pde_test.c" -o "$out/kernel_pde_test"
"$out/kernel_pde_test"
clang -std=c17 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
    -I "$root/src/kernel/include" "$root/tests/host/fbdev_test.c" -o "$out/fbdev_test"
"$out/fbdev_test"
# fx-vesaddx: the same fbdev on an adapter without a linear frame buffer.
clang -std=c17 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
    -I "$root/src/kernel/include" "$root/tests/host/fbdev_windowed_test.c" -o "$out/fbdev_windowed_test"
"$out/fbdev_windowed_test"
# fx-revokebusy: a mode change waits (bounded) for the DRM client transaction in flight.
clang -std=c17 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
    -I "$root/src/kernel/include" "$root/tests/host/fbdev_revokebusy_test.c" -o "$out/fbdev_revokebusy_test"
"$out/fbdev_revokebusy_test"
# Native aperture retirement/atomic transfer/confirmed return, real registry.
sweep_unit python3 -B "$root/tests/host/test_fbdev_aperture.py"

# X.Org DDX through the production resource owner and framebuffer renderer.
python3 -B "$root/tests/host/test_savage_owner.py"
# fx-deskaccel: desktop composited through the EXA hooks (engine model, banded
# moves, scroll hints, cache slots, fallbacks); also alone with --deskaccel.
sweep_unit nice -n 19 python3 -B "$root/tests/host/desktop/test_deskaccel.py"
# AWL1 format/cap/default-off and the captured-operation host replay.
(cd "$root" && sweep_unit nice -n 19 python3 -B -m unittest tests.host.desktop.test_animation_trace)
# fx-w32gaps: desktop-owned input attachments, native delivery and peer exit.
(cd "$root" && sweep_unit nice -n 19 python3 -B -m unittest tests.host.desktop.test_thread_input)

# fx-area-shell filesperf: Files folder-change/animation T23 twin (budgets and guards), and the equivalence
# tests of its fast paths (ASCII text, extension lookup, folder-cache adoption).
sweep_unit nice -n 19 python3 -B "$root/tests/host/desktop/test_files_perf.py"
sweep_unit nice -n 19 python3 -B "$root/tests/host/desktop/test_files_perf_units.py"

# f2-125: per-game controller/COM/LPT panel, persistence and launch services.
python3 -B "$root/tests/host/desktop/test_game_properties.py"

# G30: system tools models (System Information, Monitor, Resource Meter, device actions, Add New Hardware, Scheduler).
sweep_unit nice -n 19 python3 -B "$root/tests/host/desktop/test_systools.py"
sweep_unit nice -n 19 python3 -B "$root/tests/host/desktop/test_g30b_runtime.py"
sweep_unit nice -n 19 python3 -B "$root/tests/host/test_hwprofiles_boot.py"
nice -n 19 python3 -B "$root/tests/host/desktop/test_control_system_tools.py"
nice -n 19 python3 -B "$root/tests/host/desktop/test_control_completion.py"
nice -n 19 python3 -B "$root/tests/host/desktop/test_control_ui.py"
sweep_unit nice -n 19 python3 -B "$root/tests/host/desktop/test_control_preferences.py"
sweep_unit nice -n 19 python3 -B "$root/tests/host/desktop/test_cxdeskicons.py"
sweep_unit nice -n 19 python3 -B "$root/tests/host/desktop/test_control_background.py"
sweep_unit nice -n 19 python3 -B "$root/tests/host/desktop/test_control_taxonomy.py"
sweep_unit nice -n 19 python3 -B "$root/tests/host/desktop/test_startup_disk.py"
nice -n 19 python3 -B "$root/tests/host/desktop/control_completion_target.py"
sweep_unit nice -n 19 python3 -B "$root/tests/host/desktop/test_setup_components.py"
sweep_unit nice -n 19 python3 -B "$root/tests/host/desktop/test_systools_ui.py"
sweep_unit nice -n 19 python3 -B "$root/tests/host/desktop/test_schedtask.py"
sweep_unit nice -n 19 python3 -B "$root/tests/host/desktop/test_schedsvc.py"
sweep_unit nice -n 19 python3 -B "$root/tests/host/desktop/test_resources.py"

# f1-113: RC jitter/calibration, real HID state and V86 polling loop/BIOS.
bash "$root/tests/host/joystick/run.sh"

# F1 V86 decoder, device models, worker aborts and firmware event adapter.
clang -std=c17 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
    -I "$root/src/kernel/include" "$root/tests/host/v86_test.c" \
    "$root/src/kernel/core/apm.c" "$root/src/kernel/drivers/video/vesa/ddx.c" -o "$out/v86_test"
"$out/v86_test"

else
    group_profile_build() {
        rm -f "$out/ledger_test_normal"
        clang -std=c17 -O1 -g -Wall -Wextra -Werror -ffunction-sections -fdata-sections \
            -Wl,--gc-sections -fsanitize=address,undefined -I "$root/src/kernel/include" \
            "$root/tests/host/ledger_test.c" -o "$out/ledger_test_normal"
    }
    if ((!dosvm_exceptions && !dosvm_dosvga && !dosvm_t26 && !dosvm_dosvideo)); then host_run_group dosvm-profile-build group_profile_build; fi
fi
# fx-vme: CPU gating belongs to both full and DOS-only canonical runs.
group_cpu_vme() {
    clang -std=c17 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
        -I "$root/src/kernel/include" "$root/tests/host/cpu_vme_test.c" -o "$out/cpu_vme_test"
    "$out/cpu_vme_test"
}
if ((!dosvm_dosvideo)); then host_run_group cpu-vme group_cpu_vme; fi
group_vme_arch() { sweep_unit python3 -B "$root/tests/host/test_vme_arch.py"; }
if ((!dosvm_dosvideo)); then host_run_group vme-arch group_vme_arch; fi
network_sources=("$root/src/kernel/net/ipx_config.c" "$root/src/kernel/net/bridge.c" "$root/src/kernel/vm/dosvm_ipx.c" "$root/src/kernel/vm/dosvm_ne2000.c")
guest_cpu=()
if [[ -f /usr/include/x86emu.h ]]; then
    guest_cpu=(-DCIUKI_DOSVM_GUEST_CPU "$root/tests/host/dosvm_guest_cpu.c" -lx86emu)
fi
pool="$out/vm/pool-asan/pool.a"
plain_pool="$out/vm/pool-plain/pool.a"
group_dosvm_setup() {
# F3 lifecycle, BIOS/disk preflight and record channel. Keep paging production
# functions unchanged; replace only PMM and architectural hardware operations.
python3 "$root/tests/host/vm/prepare_lifecycle.py" "$root" "$out"
# dosvm_test.c supplies the bounded program-provider fixture.
# The VGA models and the retained presenter (reference oracle) are separate
# translation units, exactly as the kernel links them.
# f4-05: the VM audio sources, the integer OPL3 port and the f4-01 mixer are
# their own units, as in the kernel; the shim shares the harness's physical IF.
for unit in vm_source opl3 mixer; do
    clang -std=c17 -O1 -g -Wall -Wextra -Werror -fsanitize="$dosvm_sanitizer" \
        -include "$root/tests/host/vm_audio_shim.h" -I "$root/src/kernel/include" \
        -c "$root/src/kernel/audio/$unit.c" -o "$out/dosvm_audio_$unit.o"
done
built_pool="$(python3 "$root/tests/host/vm/pool_build.py" "$root" "$out/vm")"
built_plain_pool="$(python3 "$root/tests/host/vm/pool_build.py" "$root" "$out/vm" --plain)"

}
host_run_group dosvm-setup group_dosvm_setup
group_dosvm_default() {
rm -f "$out/dosvm_test"
local test_pool="$pool"
if [[ $dosvm_sanitizer == undefined ]]; then test_pool="$plain_pool"; fi
clang -std=c17 -O1 -g -Wall -Wextra -Werror -Wno-pointer-to-int-cast -fsanitize="$dosvm_sanitizer" \
    -ffunction-sections -fdata-sections -Wl,--gc-sections \
    -I "$root/src/kernel/include" -I "$out" "$root/tests/host/dosvm_test.c" \
    "$root/tests/host/dosvm_uaddr_model.c" "${network_sources[@]}" \
    "$root/src/kernel/lib/fmt.c" "$root/src/kernel/lib/sha256.c" \
    "$root/src/kernel/vm/virtual_vga.c" "$root/src/kernel/vm/virtual_vga_bios.c" \
    "$root/src/kernel/vm/vga_x86.c" "$root/src/kernel/vm/vga_presenter.c" \
    "$out/dosvm_audio_vm_source.o" "$out/dosvm_audio_opl3.o" "$out/dosvm_audio_mixer.o" \
    "${guest_cpu[@]}" "$test_pool" -pthread -Wl,-u,pool_fixture_start -o "$out/dosvm_test"
if ((dosvm_duke3daudio)); then
    CIUKI_VM_DUKE3DAUDIO=1 "$out/dosvm_test"
elif ((dosvm_doswinlag)); then
    CIUKI_VM_DOSWINLAG=1 "$out/dosvm_test"
elif ((dosvm_dosvideo)); then
    CIUKI_VM_DOSVIDEO=1 "$out/dosvm_test"
elif ((dosvm_duke3dsvga)); then
    CIUKI_VM_DUKE3DSVGA=1 "$out/dosvm_test"
elif ((dosvm_war2b)); then
    CIUKI_VM_WAR2B=1 "$out/dosvm_test"
elif ((dosvm_war2lag)); then
    CIUKI_VM_WAR2LAG=all "$out/dosvm_test"
elif ((dosvm_t26)); then
    CIUKI_VM_T26=all "$out/dosvm_test"
elif ((dosvm_adpcm)); then
    CIUKI_VM_ACC18_AUDIO=1 "$out/dosvm_test"
elif ((dosvm_cp850)); then
    CIUKI_VM_CP850=1 "$out/dosvm_test"
elif ((dosvm_keyboard)); then
    CIUKI_VM_KEYBOARD=1 "$out/dosvm_test"
elif ((dosvm_edid)); then
    CIUKI_VM_EDID=1 "$out/dosvm_test"
elif ((dosvm_dosvesa)); then
    python3 -B "$root/tests/host/test_dosvesa_pm.py"
    python3 -B "$root/tests/host/test_dosvesa_titles.py"
    CIUKI_VM_DOSVESA=1 "$out/dosvm_test"
elif ((dosvm_dosvga)); then
    CIUKI_VM_DOSVGA=1 "$out/dosvm_test"
elif ((dosvm_exceptions)); then
    CIUKI_VM_EXCEPTIONS=1 "$out/dosvm_test"
elif ((dosvm_irq5fix)); then
    CIUKI_VM_IRQ5FIX=all "$out/dosvm_test"
elif ((dosvm_stuckfire)); then
    CIUKI_VM_STUCKFIRE=1 "$out/dosvm_test"
else
    "$out/dosvm_test"
fi

}
if ((dosvm_duke3daudio)); then
    host_run_group dosvm-duke3daudio group_dosvm_default
    host_summary dosvm-duke3daudio
    exit 0
fi
if ((dosvm_dosvideo)); then
    host_run_group dosvm-dosvideo group_dosvm_default
    host_summary dosvm-dosvideo
    exit 0
fi
if ((dosvm_duke3dsvga)); then
    host_run_group dosvm-duke3dsvga group_dosvm_default
    host_summary dosvm-duke3dsvga
    exit 0
fi
if ((dosvm_war2b)); then
    host_run_group dosvm-war2b group_dosvm_default
    host_summary dosvm-war2b
    exit
fi
if ((dosvm_war2lag)); then
    host_run_group dosvm-war2lag group_dosvm_default
    host_summary dosvm-war2lag
    exit
fi
if ((dosvm_t26)); then
    host_run_group dosvm-t26 group_dosvm_default
    host_summary dosvm-t26
    exit 0
fi
if ((dosvm_adpcm)); then
    host_run_group dosvm-adpcm group_dosvm_default
    host_summary dosvm-adpcm
    exit
fi
if ((dosvm_cp850)); then
    host_run_group dosvm-cp850 group_dosvm_default
    host_summary dosvm-cp850
    exit
fi
if ((dosvm_keyboard)); then
    host_run_group dosvm-keyboard group_dosvm_default
    host_summary dosvm-keyboard
    exit
fi
if ((dosvm_dosvesa)); then
    host_run_group dosvm-dosvesa group_dosvm_default
    host_summary dosvm-dosvesa
    exit
fi
if ((dosvm_edid)); then
    host_run_group dosvm-edid group_dosvm_default
    host_summary dosvm-edid
    exit
fi
if ((dosvm_dosvga)); then
    host_run_group dosvm-dosvga group_dosvm_default
    host_summary dosvm-dosvga
    exit
fi
if ((dosvm_exceptions)); then
    host_run_group dosvm-exceptions group_dosvm_default
    host_summary dosvm-exceptions
    exit
fi
if ((dosvm_doswinlag)); then
    host_run_group dosvm-doswinlag group_dosvm_default
    host_summary dosvm-doswinlag
    exit
fi
if ((dosvm_irq5fix)); then
    host_run_group dosvm-irq5fix group_dosvm_default
    host_summary dosvm-irq5fix
    exit
fi
if ((dosvm_stuckfire)); then
    host_run_group dosvm-stuckfire group_dosvm_default
    host_summary dosvm-stuckfire
    exit
fi
host_run_group dosvm-default group_dosvm_default
group_dosvm_dossched() {
CIUKI_VM_DOSSCHED=1 "$out/dosvm_test"
}
host_run_group dosvm-dossched group_dosvm_dossched
group_dosvm_dosvga() {
CIUKI_VM_DOSVGA=1 "$out/dosvm_test"
}
host_run_group dosvm-dosvga group_dosvm_dosvga
group_dosvm_trace() {
CIUKI_VM_DISK_TRACE=1 "$out/dosvm_test"

}
host_run_group dosvm-trace group_dosvm_trace
group_dosvm_scheduler() {
# fx-gameport amendment 4: production scheduler with two timer-heavy VMs,
# real focus/IRQ hints, asymmetric ISR costs and bounded foreground progress.
clang -std=c17 -O1 -g -Wall -Wextra -Werror -Wno-pointer-to-int-cast -fsanitize=address,undefined \
    -ffunction-sections -fdata-sections -Wl,--gc-sections \
    -I "$root/src/kernel/include" -I "$out" "$root/tests/host/dosvm_scheduler_replay.c" \
    "$root/tests/host/dosvm_uaddr_model.c" "${network_sources[@]}" \
    "$root/src/kernel/lib/fmt.c" "$root/src/kernel/lib/sha256.c" \
    "$root/src/kernel/vm/virtual_vga.c" "$root/src/kernel/vm/virtual_vga_bios.c" \
    "$root/src/kernel/vm/vga_x86.c" "$root/src/kernel/vm/vga_presenter.c" \
    "$out/dosvm_audio_vm_source.o" "$out/dosvm_audio_opl3.o" "$out/dosvm_audio_mixer.o" \
    "${guest_cpu[@]}" "$pool" -pthread -Wl,-u,pool_fixture_start -o "$out/dosvm_scheduler_replay"
"$out/dosvm_scheduler_replay"
CIUKI_VM_DOSSCHED=1 "$out/dosvm_scheduler_replay"

}
host_run_group dosvm-scheduler group_dosvm_scheduler
group_dosvm_profile() {
# Replay the actual default maximum-cache VM's charges through production
# PMM/ledger profiles at 128/256/512 MiB; no VM/image or parallel test run.
vm_profile="$(CIUKI_VM_MEMORY_CHARGE=1 "$out/dosvm_test")"
read -r -a vm_profile_args <<< "$vm_profile"
"$out/ledger_test_normal" --dosvm-profile "${vm_profile_args[@]}"


}
host_run_group dosvm-profile group_dosvm_profile
group_dosvm_launch() {
# A DOS game launched as the desktop launches it: the production
# /Programs/dosbox (tests/host/dos/game_launch_app.c) over the production
# client boundary, lifecycle, launch gate, presenter and destroy of
# dosvm_test.c (game_launch_kernel.c), with a scripted DOS guest. Modes:
# the first DOOM frame reaches the window; DOOM quits to DOS and "Close on
# exit" closes the window; the desktop closes a plain DOS Box at C:\>.
# fx-dosfull: frame and exit refuse full screen (QEMU, f3-29: one request,
# the game continues in its window); fullscreen accepts it (the game enters
# at mode 13h, the user's Alt+Enter returns and is remembered as Window).
launch="$out/game-launch"
rm -f "$launch/game-launch"
mkdir -p "$launch/include/ciuki"
for name in dosvm.h channel.h surface.h font.h; do cp "$root/sdk/sysroot-overlay/include/ciuki/$name" "$launch/include/ciuki/"; done
cp "$root/apps/desktop/protocol.h" "$launch/include/ciuki/desktop.h"
clang -std=c17 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -D_POSIX_C_SOURCE=200809L \
    "-DDOSBOX_SETTINGS_DIR=\"$launch/prefs\"" -I "$launch/include" -I "$root/src/kernel/include" \
    -c "$root/tests/host/dos/game_launch_app.c" -o "$launch/app.o"
clang -std=c17 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -I "$root/src/kernel/include" \
    -c "$root/apps/desktop/protocol.c" -o "$launch/protocol.o"
clang -std=c17 -O1 -g -Wall -Wextra -Werror -Wno-pointer-to-int-cast -fsanitize=address,undefined \
    -ffunction-sections -fdata-sections -Wl,--gc-sections \
    -I "$root/src/kernel/include" -I "$out" -I "$root/tests/host" "$root/tests/host/dos/game_launch_kernel.c" \
    "$root/tests/host/dosvm_uaddr_model.c" "${network_sources[@]}" \
    "$root/src/kernel/lib/fmt.c" "$root/src/kernel/lib/sha256.c" \
    "$root/src/kernel/vm/virtual_vga.c" "$root/src/kernel/vm/virtual_vga_bios.c" \
    "$root/src/kernel/vm/vga_x86.c" "$root/src/kernel/vm/vga_presenter.c" \
    "$out/dosvm_audio_vm_source.o" "$out/dosvm_audio_opl3.o" "$out/dosvm_audio_mixer.o" \
    "$launch/app.o" "$launch/protocol.o" "$pool" -pthread -Wl,-u,pool_fixture_start -o "$launch/game-launch"



}
host_run_group dosvm-launch group_dosvm_launch
group_launch_mode() {
    local mode=$1
    rm -rf "$launch/prefs"
    result="$(ASAN_OPTIONS=detect_leaks=0 "$launch/game-launch" "$mode")" || { printf '%s\n' "$result"; exit 1; }
    grep -E '^PASS DOS (game launch|game exit|Box close|game full screen|game refused full screen|game PIF settings)' <<< "$result"
}
launch="$out/game-launch"
for mode in frame exit close fullscreen pif; do
    host_run_group "dosvm-launch-$mode" group_launch_mode "$mode"
done
group_dosvm_audio_cost() {
# F4-28: optimized VM-source callback cost (the sanitized full suite above
# also runs it). Host-only, sequential, with the production audio units.
for unit in vm_source opl3 mixer; do
    clang -std=c17 -O2 -g -Wall -Wextra -Werror \
        -include "$root/tests/host/vm_audio_shim.h" -I "$root/src/kernel/include" \
        -c "$root/src/kernel/audio/$unit.c" -o "$out/dosvm_cost_$unit.o"
done
clang -std=c17 -O2 -g -Wall -Wextra -Werror -Wno-pointer-to-int-cast \
    -ffunction-sections -fdata-sections -Wl,--gc-sections \
    -I "$root/src/kernel/include" -I "$out" "$root/tests/host/dosvm_test.c" \
    "$root/tests/host/dosvm_uaddr_model.c" "${network_sources[@]}" \
    "$root/src/kernel/lib/fmt.c" "$root/src/kernel/lib/sha256.c" \
    "$root/src/kernel/vm/virtual_vga.c" "$root/src/kernel/vm/virtual_vga_bios.c" \
    "$root/src/kernel/vm/vga_x86.c" "$root/src/kernel/vm/vga_presenter.c" \
    "$out/dosvm_cost_vm_source.o" "$out/dosvm_cost_opl3.o" "$out/dosvm_cost_mixer.o" \
    "${guest_cpu[@]}" "$plain_pool" -pthread -Wl,-u,pool_fixture_start -o "$out/dosvm_audio_cost_test"
CIUKI_VM_AUDIO_COST=1 "$out/dosvm_audio_cost_test"


}
host_run_group dosvm-audio-cost group_dosvm_audio_cost
group_dosvm_exit() {
# f3-33: aggregate production exit costs with fake CPU trap transport.
# Both benchmarks include dosvm_test.c and need its real-uaddr model too.
clang -std=c17 -O2 -g -Wall -Wextra -Werror -Wno-pointer-to-int-cast \
    -ffunction-sections -fdata-sections -Wl,--gc-sections \
    -I "$root/src/kernel/include" -I "$out" "$root/tests/host/dosvm_exit_bench.c" \
    "$root/tests/host/dosvm_uaddr_model.c" "$root/tests/host/dosvm_touch.c" "${network_sources[@]}" \
    "$root/src/kernel/lib/fmt.c" "$root/src/kernel/lib/sha256.c" \
    "$root/src/kernel/vm/virtual_vga.c" "$root/src/kernel/vm/virtual_vga_bios.c" \
    "$root/src/kernel/vm/vga_x86.c" "$root/src/kernel/vm/vga_presenter.c" \
    "$out/dosvm_cost_vm_source.o" "$out/dosvm_cost_opl3.o" "$out/dosvm_cost_mixer.o" \
    "$plain_pool" -pthread -Wl,-u,pool_fixture_start -o "$out/dosvm_exit_bench"
"$out/dosvm_exit_bench"


}
host_run_group dosvm-exit group_dosvm_exit
group_dosvm_present() {
# f3-16: production window/dirty-page replay and presenter costs. Sequential
# with every other host suite; synthetic frames, no image rebuild or QEMU.
clang -std=c17 -O2 -g -Wall -Wextra -Werror -Wno-pointer-to-int-cast -fsanitize=address,undefined \
    -ffunction-sections -fdata-sections -Wl,--gc-sections \
    -I "$root/src/kernel/include" -I "$out" "$root/tests/host/dosvm_present_bench.c" \
    "$root/tests/host/dosvm_uaddr_model.c" "${network_sources[@]}" \
    "$root/src/kernel/lib/fmt.c" "$root/src/kernel/lib/sha256.c" \
    "$root/src/kernel/vm/virtual_vga.c" "$root/src/kernel/vm/virtual_vga_bios.c" \
    "$root/src/kernel/vm/vga_x86.c" "$root/src/kernel/vm/vga_presenter.c" \
    "$out/dosvm_audio_vm_source.o" "$out/dosvm_audio_opl3.o" "$out/dosvm_audio_mixer.o" \
    "$pool" -pthread -Wl,-u,pool_fixture_start -o "$out/dosvm_present_bench"
"$out/dosvm_present_bench"


}
host_run_group dosvm-present group_dosvm_present
group_virtual_vga() {
# f3-02 migrated VGA model vectors (legacy test_virtual_vga.c, unchanged).
clang -std=c17 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
    -I "$root/src/kernel/include" -I "$root/src/kernel/vm" "$root/tests/host/test_virtual_vga.c" \
    "$root/src/kernel/vm/virtual_vga.c" "$root/src/kernel/vm/virtual_vga_bios.c" \
    "$root/src/kernel/vm/vga_presenter.c" -o "$out/test_virtual_vga"
"$out/test_virtual_vga"

}
host_run_group virtual-vga group_virtual_vga
group_ega_reference() {
# fx-egavideo: the VGA model's 16-colour planar pipeline (write modes 0-3,
# read modes, fast paths, scanout with start/offset/pel and byte pan/split,
# CRTC latch) against the independent IBM-reference model ega_reference.h.
clang -std=c17 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
    -I "$root/src/kernel/include" -I "$root/src/kernel/vm" "$root/tests/host/test_ega_reference.c" \
    "$root/src/kernel/vm/virtual_vga.c" -o "$out/test_ega_reference"
"$out/test_ega_reference"
}
host_run_group ega-reference group_ega_reference
group_guest_step() {
# Host CPU instruction stepping and synthetic EXEC models. The canonical
# unified guest's production boot/IFS tests are H56/H57 below.
if [[ -f /usr/include/x86emu.h ]]; then
    clang -std=c17 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
        "$root/tests/host/dosvm_guest_step_test.c" "$root/tests/host/dosvm_guest_cpu.c" -lx86emu -o "$out/dosvm_guest_step_test"
    "$out/dosvm_guest_step_test"
else
    echo "guest CPU single step: SKIP (no libx86emu headers)"
fi

}
host_run_group guest-step group_guest_step
group_guest_exec() {
if [[ -f /usr/include/x86emu.h ]]; then
    clang -std=c17 -O2 -g -Wall -Wextra -Werror -Wno-pointer-to-int-cast \
        -I "$root/src/kernel/include" -I "$out" "$root/tests/host/dosvm_guest.c" \
        "$root/tests/host/dosvm_guest_cpu.c" "$root/src/kernel/lib/fmt.c" "$root/src/kernel/lib/sha256.c" \
        "$root/src/kernel/vm/virtual_vga.c" "$root/src/kernel/vm/virtual_vga_bios.c" \
        "$root/src/kernel/vm/vga_x86.c" "$root/src/kernel/vm/vga_presenter.c" -lx86emu -o "$out/dosvm_guest"
    # F3-28: always replay EXEC of the hash-pinned Quake executable in a
    # temporary sparse FAT fixture, without building a DOS kernel.
    python3 -B "$root/tests/host/dosvm_exec_test.py" "$out/dosvm_guest"
fi
# Canonical unified boot/IFS evidence is run by H57 below. The retired
# DOSBOOT image and its classic-kernel optional boot cases are no longer built.



}
host_run_group guest-exec group_guest_exec
group_dpmi16() {
if [[ -f /usr/include/x86emu.h ]]; then
    python3 -B "$root/tests/host/dos/dpmi16.py" "$out/dosvm_guest"
fi
}
host_run_group dpmi16 group_dpmi16
# fx-biomquit: the EMS page frame after AH=45h (Bio Menace's quit), unmapped
# windows and the EMS/A20 state a program leaves at INT 21h 4Ch, on the
# pinned FreeDOS 1.3 reference base (no game bytes).
group_emsquit() {
if [[ -f /usr/include/x86emu.h ]]; then
    python3 -B "$root/tests/host/dos/emsquit.py" "$out/dosvm_guest"
fi
}
host_run_group emsquit group_emsquit
dosvm_status=0
host_summary dosvm || dosvm_status=$?
if [[ ${1:-} == --dosvm ]]; then exit "$dosvm_status"; fi

# F1 firmware queue: fake-time scheduler and the existing production VM fakes.
clang -std=c17 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
    -I "$root/src/kernel/include" "$root/tests/host/fwqueue_test.c" \
    "$root/src/kernel/core/apm.c" "$root/src/kernel/drivers/video/vesa/ddx.c" -o "$out/fwqueue_test"
"$out/fwqueue_test"
clang -std=c17 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
    -DFWQUEUE_FIRMWARE_TEST -I "$root/src/kernel/include" \
    "$root/tests/host/fwqueue_test.c" "$root/src/kernel/core/apm.c" \
    "$root/src/kernel/drivers/video/vesa/ddx.c" -o "$out/fwqueue_firmware_test"
"$out/fwqueue_firmware_test"
clang -std=c17 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
    -DFWQUEUE_SERVICE_TEST -I "$root/src/kernel/include" \
    "$root/tests/host/fwqueue_test.c" "$root/src/kernel/core/apm.c" \
    "$root/src/kernel/drivers/video/vesa/ddx.c" -o "$out/fwqueue_service_test"
"$out/fwqueue_service_test"

# sec-k01 H01: immutable production subjects and call-101 transactions.
sweep_unit python3 -B -m unittest discover -s "$root/tests/host/security" -p test_credentials.py
# sec-k04 H05: production device/admin authority, raw disk and dispatch.
sweep_unit python3 -B -m unittest discover -s "$root/tests/host/security" -p test_devices.py
# end sec-k04 registration
# sec-k02 H02: OWNER batches/checkpoints and resolved FAT path policy.
sweep_unit python3 -B -m unittest discover -s "$root/tests/host/security" -p test_owner_policy.py
# ---- sec-k03 H04 (one block): every native/Win32/legacy-table file, handle,
# exec and mapping entry point enforces the retained subject; frontend census.
sweep_unit python3 -B -m unittest discover -s "$root/tests/host/security" -p test_file_enforcement.py
# ---- end sec-k03 ----
# --- sec-k05 block (begin) ---
# H06: DOS VM identity, credential-filtered D:/E: through the live IFS and
# per-user stores. Its VM-lifecycle/INT 13h and title-store cases run in
# this suite's dosvm_test (default sequence) and run_persistent_saves.sh.
sweep_unit python3 -B -m unittest discover -s "$root/tests/host/security" -p test_dos_identity.py -k test_identity_views_and_stores
# --- sec-k05 block (end) ---
# ---- sec-own H15 (one block): system-volume OWNER binding, gated first-boot
# store, kernel OWNER queries, ready-seed publication through the production
# ACCOUNT service, bound policy, reboot and SID-without-store refusal.
sweep_unit python3 -B -m unittest discover -s "$root/tests/host/security" -p test_system_owner.py
# ---- end sec-own ----
# --- sec-k07 block (begin) ---
# H09: trusted gate with the real secure-console backend, physical secure
# attention through the production merged input queue (PS/2, USB, firmware),
# session drain/teardown and the real session console on the fd table.
sweep_unit python3 -B -m unittest discover -s "$root/tests/host/security" -p test_secure_gate.py
# --- sec-k07 block (end) ---
# --- sec-user-03 block: H10, the production LOGON coordinator and the
# account service on the k01/k07 kernel harness (ready autologon, Welcome,
# lock/unlock, secure attention menu, Log Off/shutdown collection, Safe Mode
# recovery account, service restarts) and the LOGON_UI model/view goldens. ---
sweep_unit python3 -B -m unittest discover -s "$root/tests/host/security" -p test_logon.py
# fx-logoncursor: system scenes on the production desktop renderer, the
# native presenter loop, pointer DEVCTL dispatch and the i686 LOGON_UI link
# (never wired into a suite before fx-t29-suite, so it rotted unnoticed).
sweep_unit python3 -B -m unittest discover -s "$root/tests/host/security" -p test_logon_frames.py
# --- sec-user-03 block (end) ---
# ---- sec-sysvc H16 (one block): SYSTEM services of call 99 (boot
# configuration, system/user logs, driver packs) for administrator, standard
# user and Guest, with the direct routes refused by the bound policy.
sweep_unit python3 -B -m unittest discover -s "$root/tests/host/security" -p test_system_services.py
# fx-ndis round 12 (decision 4): the driver-pack destination-file cases of
# H16 in their own runner (each stays under its 300 s limit).
sweep_unit python3 -B -m unittest discover -s "$root/tests/host/security" -p test_driver_pack_files.py
# ---- end sec-sysvc ----
# ---- sec-sysvc2 (one block): H16 above also covers the SYSTEM jobs and the
# sealed boot settings; H07 Registry Checker in the SYSTEM registry broker
# (administrator-only tools, the daily SYSTEM job, the next-start restore).
sweep_unit python3 -B -m unittest discover -s "$root/tests/host/security" -p test_registry_checker.py
sweep_unit python3 -B -m unittest discover -s "$root/tests/host" -p test_recovery_set.py
# ---- end sec-sysvc2 ----
# --- sec-user-04 block: H12, User Accounts (Control Panel client against the
# production account service), saver/resume locks, an administrator's log-off
# of a locked session and the G32 upgrade enrollment, on H10's harness. ---
sweep_unit python3 -B -m unittest discover -s "$root/tests/host/security" -p test_account_controls.py
# --- sec-user-04 block (end) ---

# F2 production parser, mappings, wait queues, stack and lifecycle with fake
# physical memory/scheduling; no guest execution or host runner lock.
clang -std=c17 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
    -I "$root/src/kernel/include" "$root/tests/host/proc/limits_test.c" \
    "$root/tests/host/proc/signal_legacy.c" "$root/tests/host/proc/desktop_legacy.c" -o "$out/classaudit_limits_test"
"$out/classaudit_limits_test"
python3 -B "$root/tests/host/vm/test_pmm_bounds.py"
clang -std=c17 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
    -I "$root/src/kernel/include" "$root/tests/host/proc/proc_test.c" \
    "$root/tests/host/proc/signal_legacy.c" "$root/tests/host/proc/desktop_legacy.c" -o "$out/proc_test"
"$out/proc_test"
# fx-threadprio: SDK priority wrappers on the public headers, call 104 ABI and the shared table.
sweep_unit python3 -B "$root/tests/host/test_thread_priority.py"

# fx-uafind: real extent mutations/index invariants and user-copy/fault costs.
clang -std=c17 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
    -I "$root/src/kernel/include" "$root/tests/host/proc/uaddr_index_test.c" \
    "$root/tests/host/proc/signal_legacy.c" "$root/tests/host/proc/desktop_legacy.c" -o "$out/uaddr_index_test"
"$out/uaddr_index_test"
# Timing uses an optimized unsanitized executable for comparable host costs.
clang -std=c17 -O2 -g -Wall -Wextra -Werror \
    -I "$root/src/kernel/include" "$root/tests/host/proc/uaddr_bench.c" \
    "$root/tests/host/proc/signal_legacy.c" "$root/tests/host/proc/desktop_legacy.c" -o "$out/uaddr_bench"
"$out/uaddr_bench"
# fx-hlplay round 3: spares of decommitted Win32 pages (checks, then -O2 costs).
clang -std=c17 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
    -I "$root/src/kernel/include" "$root/tests/host/proc/w32_spare_test.c" \
    "$root/tests/host/proc/signal_legacy.c" "$root/tests/host/proc/desktop_legacy.c" -o "$out/w32_spare_test"
"$out/w32_spare_test"
clang -std=c17 -O2 -g -Wall -Wextra -Werror \
    -I "$root/src/kernel/include" "$root/tests/host/proc/w32_spare_test.c" \
    "$root/tests/host/proc/signal_legacy.c" "$root/tests/host/proc/desktop_legacy.c" -o "$out/w32_spare_bench"
"$out/w32_spare_bench"
# fx-gpuplat round 4: device areas (a DRM buffer object's client mapping):
# memory types, absent pages faulted through the owner, revoke, no pins.
clang -std=c17 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
    -I "$root/src/kernel/include" "$root/tests/host/proc/ua_device_test.c" \
    "$root/tests/host/proc/signal_legacy.c" "$root/tests/host/proc/desktop_legacy.c" -o "$out/ua_device_test"
"$out/ua_device_test"
# fx-i915 round 9: long-lived pins of user memory (USERPTR, pin_user_pages)
# and the memory-change notifier (mmu notifiers) of the production uaddr.c.
clang -std=c17 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
    -I "$root/src/kernel/include" "$root/tests/host/proc/ua_user_pin_test.c" \
    "$root/tests/host/proc/signal_legacy.c" "$root/tests/host/proc/desktop_legacy.c" -o "$out/ua_user_pin_test"
"$out/ua_user_pin_test"
# fx-i740 rounds 6-7: sdk/mesa/device.c's sparse AGP image (PROT_NONE
# reservation, mprotect-grown prefix) answered by the production uaddr.c and
# the commit ledger; device.c unchanged, its mmap/mprotect/munmap renamed.
clang -std=c17 -O1 -g -Wall -Wextra -Werror -Wno-macro-redefined -D_DEFAULT_SOURCE \
    -fsanitize=address,undefined -fno-sanitize-recover=all \
    -I "$root/sdk/mesa" -I "$root/src/kernel/include" \
    -Dmmap=agp_test_mmap -Dmprotect=agp_test_mprotect -Dmunmap=agp_test_munmap \
    -c "$root/sdk/mesa/device.c" -o "$out/agp_sparse_device.o"
clang -std=c17 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all \
    -c "$root/tests/host/proc/agp_sparse_host.c" -o "$out/agp_sparse_host.o"
clang -std=c17 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all \
    -I "$root/src/kernel/include" "$root/tests/host/proc/agp_sparse_native_test.c" \
    "$root/tests/host/proc/signal_legacy.c" "$root/tests/host/proc/desktop_legacy.c" \
    "$out/agp_sparse_device.o" "$out/agp_sparse_host.o" -o "$out/agp_sparse_native_test"
"$out/agp_sparse_native_test"

# f2-39: production launch markers and ELF batches, fake monotonic clock/I/O.
clang -std=c17 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
    -I "$root/src/kernel/include" "$root/tests/host/proc/launch_test.c" \
    "$root/tests/host/proc/signal_legacy.c" "$root/tests/host/proc/desktop_legacy.c" -o "$out/launch_test"
"$out/launch_test"

# Replay signal-probe timing with the production run queues/dispatch/timer.
# Extract only these functions: architectural stack creation cannot run on
# the host. No scheduler policy or function body is replaced by a test model.
python3 - "$root" "$out" <<'PY'
from pathlib import Path
import re, sys
root, out = map(Path, sys.argv[1:])
source = (root / "src/kernel/core/task.c").read_text()
declarations = source[source.index("static struct task *rq_head"):
                      source.index("void task_stack_init")]
functions = []
for name in ("schedule", "sched_tick", "task_sleep_ms", "task_start"):
    match = re.search(r"^(?:static )?[^\n]+\b" + name + r"\([^\n]*\)\n\{", source, re.M)
    assert match, name
    depth = 1
    end = match.end()
    while depth:
        depth += (source[end] == "{") - (source[end] == "}")
        end += 1
    functions.append(source[match.start():end] + "\n")
timers = (root / "src/kernel/core/sync.c").read_text()
(out / "deadline_timers.inc").write_text(timers[timers.index("/* F0-46 timers:"):timers.index("/* End F0-46 timers. */")])
# f6-05/f6-06: task.c's scheduler calls the weak NDIS user-host hooks and the
# TSS I/O-bitmap installer, defined outside this slice.
ndis_hooks = ("extern void ndis_user_switch(const struct task *) __attribute__((weak));\n"
              "extern void ndis_user_task_stopping(struct task *,int) __attribute__((weak));\n"
              "extern void ndis_user_reaped(struct task *) __attribute__((weak));\n"
              "struct arch_io_range;\n"
              "__attribute__((weak)) void arch_io_install(const struct arch_io_range *r, unsigned n)"
              " { (void)r; (void)n; }\n")
(out / "signal_scheduler.inc").write_text("void task_start(struct task *);\n" + ndis_hooks + declarations + "\n".join(functions))
PY
clang -std=c17 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
    -I "$root/src/kernel/include" -I "$out" \
    "$root/tests/host/proc/signal_test.c" "$root/tests/host/proc/desktop_legacy.c" -o "$out/signal_test"
# Assemble the new fixture even before the lead integrates its canonical
# build hook. Values are target-generated from the one public ABI header.
python3 - "$out" <<'PY'
import json, re, sys
from pathlib import Path
out = Path(sys.argv[1])
definitions = []
for key, value in json.loads((out / "abi-layout.json").read_text()).items():
    if key.startswith("constant."):
        name = key.removeprefix("constant.")
    elif key.startswith(("sizeof.ciuki_", "offsetof.ciuki_")):
        name = "ABI_" + re.sub(r"[^A-Za-z0-9_]", "_", key).upper()
    else:
        continue
    definitions.append(f"%define {name} {value}\n")
(out / "proc_abi.inc").write_text("".join(definitions))
PY
nasm -f bin -I "$out/" "$root/tests/host/proc/signal_payload.asm" -o "$out/signal-payload.elf"
"$out/signal_test" "$out/signal-payload.elf"

# F2 desktop objects and supervisor. The same standalone NASM ELF is handed
# to the lead's canonical build hook; host validation does not execute it.
nasm -f bin -I "$out/" "$root/tests/host/proc/desktop_payload.asm" -o "$out/desktop-payload.elf"
clang -std=c17 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
    -ffunction-sections -fdata-sections -Wl,--gc-sections \
    -I "$root/src/kernel/include" "$root/tests/host/proc/desktop_test.c" \
    "$root/tests/host/proc/signal_legacy.c" "$root/src/kernel/lib/sha256.c" \
    "$root/src/kernel/lib/fmt.c" \
    "$root/src/kernel/probes/selector.c" \
    "-DCIUKI_DESKTOP_PAYLOAD_BIN=\"$out/desktop-payload.elf\"" -o "$out/desktop_test"
"$out/desktop_test" "$out/desktop-payload.elf"


# F2 native files use the same mkfs/mtools fixtures and fake block layer as
# the independent F1 harness. Fail-closed integration gaps are reported by name.
python3 "$root/tests/host/fs/fixtures.py"
python3 -B "$root/tests/host/fs/test_scandisk_skip.py"
# F1 shutdown with F2's production bootstrap/path/fd namespace linked. Also
# retain the weak-hook-only storage harness as a separate regression check.
storage_sources=(
    "$root/src/kernel/fs/fs_port.c" "$root/src/kernel/fs/blkreq.c" "$root/src/kernel/fs/cache.c"
    "$root/src/kernel/fs/partition.c" "$root/src/kernel/fs/path.c"
    "$root/src/kernel/fs/fat.c" "$root/src/kernel/fs/vfs.c" "$root/src/kernel/fs/fs_ro.c" "$root/src/kernel/fs/iso9660.c"
    "$root/src/kernel/fs/ntfs_fs.c" "$root/src/kernel/fs/ntfs_ro.c"
    "$root/src/kernel/fs/mount.c" "$root/src/kernel/core/bootlog.c" "$root/src/kernel/core/blackbox.c"
    "$root/src/kernel/drivers/blkpart.c" "$root/src/kernel/probes/fat_probes.c"
    "$root/src/kernel/lib/sha256.c" "$root/src/kernel/lib/fmt.c"
    "$root/tests/host/fs/fake.c" "$root/tests/host/fs/scan.c"
)
# Bounded suspend flush uses the sparse FAT model, no disk-image fixture.
clang -std=c17 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
    -ffunction-sections -fdata-sections -Wl,--gc-sections \
    -DFS_HOST -D_POSIX_C_SOURCE=200809L -pthread \
    -I "$root/src/kernel/include" -I "$root/src/kernel/fs" \
    "$root/src/kernel/fs/fs_port.c" "$root/src/kernel/fs/blkreq.c" "$root/src/kernel/fs/cache.c" \
    "$root/src/kernel/fs/partition.c" "$root/src/kernel/fs/path.c" "$root/src/kernel/fs/fat.c" \
    "$root/src/kernel/fs/vfs.c" "$root/src/kernel/fs/fs_ro.c" "$root/src/kernel/fs/iso9660.c" \
    "$root/src/kernel/fs/ntfs_fs.c" "$root/src/kernel/fs/ntfs_ro.c" "$root/src/kernel/fs/mount.c" \
    "$root/src/kernel/drivers/blkpart.c" "$root/src/kernel/lib/fmt.c" \
    "$root/tests/host/fs/test_storage_power_flush.c" \
    -o "$out/fs/test_storage_power_flush"
"$out/fs/test_storage_power_flush"
# fx-quiesce: the storage writer's "[storage] writeback drained" record on the
# same sparse model, checked at publication against the media behind the cache.
clang -std=c17 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
    -ffunction-sections -fdata-sections -Wl,--gc-sections \
    -DFS_HOST -D_POSIX_C_SOURCE=200809L -pthread \
    -I "$root/src/kernel/include" -I "$root/src/kernel/fs" \
    "$root/src/kernel/fs/fs_port.c" "$root/src/kernel/fs/blkreq.c" "$root/src/kernel/fs/cache.c" \
    "$root/src/kernel/fs/partition.c" "$root/src/kernel/fs/path.c" "$root/src/kernel/fs/fat.c" \
    "$root/src/kernel/fs/vfs.c" "$root/src/kernel/fs/fs_ro.c" "$root/src/kernel/fs/iso9660.c" \
    "$root/src/kernel/fs/ntfs_fs.c" "$root/src/kernel/fs/ntfs_ro.c" "$root/src/kernel/fs/mount.c" \
    "$root/src/kernel/drivers/blkpart.c" "$root/src/kernel/lib/fmt.c" \
    "$root/tests/host/fs/test_writeback_drained.c" \
    -o "$out/fs/test_writeback_drained"
"$out/fs/test_writeback_drained"
# fx-quiesce2: a probe (test-selector) boot starts storage without the writer;
# a probe's write gate starts it, so its write-behind is written and the
# drained record is published as in ordinary boots (acc-t23 B10 downloads).
clang -std=c17 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
    -ffunction-sections -fdata-sections -Wl,--gc-sections \
    -DFS_HOST -D_POSIX_C_SOURCE=200809L -pthread \
    -I "$root/src/kernel/include" -I "$root/src/kernel/fs" \
    "$root/src/kernel/fs/fs_port.c" "$root/src/kernel/fs/blkreq.c" "$root/src/kernel/fs/cache.c" \
    "$root/src/kernel/fs/partition.c" "$root/src/kernel/fs/path.c" "$root/src/kernel/fs/fat.c" \
    "$root/src/kernel/fs/vfs.c" "$root/src/kernel/fs/fs_ro.c" "$root/src/kernel/fs/iso9660.c" \
    "$root/src/kernel/fs/ntfs_fs.c" "$root/src/kernel/fs/ntfs_ro.c" "$root/src/kernel/fs/mount.c" \
    "$root/src/kernel/drivers/blkpart.c" "$root/src/kernel/lib/fmt.c" \
    "$root/tests/host/fs/test_probe_writer.c" \
    -o "$out/fs/test_probe_writer"
"$out/fs/test_probe_writer"
# fx-ota: the update agent over interrupted media (staging, apply, rollback).
# fx-reboot-busy: the reboot's end stage (proc/power_end.c) over the production
# storage, namespace, credentials and update staging (a remote shell's reboot).
# fx-updatedist: the download cache and the accepted feeds (fs/update_cache.c).
for storage_test in test_storage_namespace test_storage test_log_recovery test_powercuts test_update_apply test_update_cache test_power_end; do
    # sec-k04: the namespace harness links media_dev.c, which asks the
    # production credential predicates (proc/security.c via the subject fixture).
    storage_extra=()
    if [[ $storage_test == test_storage_namespace ]]; then
        storage_extra=("$root/tests/host/security/subject_fixture.c")
    fi
    if [[ $storage_test == test_update_apply ]]; then
        storage_extra=("$root/src/kernel/fs/update.c" "$root/src/kernel/fs/update_manifest.c" "$root/src/kernel/fs/update_delta.c")
    fi
    if [[ $storage_test == test_update_cache ]]; then
        # fx-updatedist round 8: the harness injects a read-only bit before a rename and a failing stat
        storage_extra=("$root/src/kernel/fs/update_cache.c" "$root/src/kernel/fs/update.c" "$root/src/kernel/fs/update_manifest.c" "$root/src/kernel/fs/update_delta.c"
                       -Wl,--wrap=vfs_rename,--wrap=vfs_stat)
    fi
    if [[ $storage_test == test_power_end ]]; then
        storage_extra=("$root/tests/host/security/subject_fixture.c" "$root/src/kernel/fs/update.c" "$root/src/kernel/fs/update_manifest.c" "$root/src/kernel/fs/update_delta.c")
    fi
    clang -std=c17 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
        -ffunction-sections -fdata-sections -Wl,--gc-sections \
        -DFS_HOST -D_POSIX_C_SOURCE=200809L -pthread \
        -I "$root/src/kernel/include" -I "$root/src/kernel/fs" \
        "${storage_sources[@]}" "${storage_extra[@]}" "$root/tests/host/fs/$storage_test.c" \
        -o "$out/fs/$storage_test"
    "$out/fs/$storage_test" "$out/fs/fat32.img" "$out/fs/fat12.img" "$out/fs/fat16.img"
    # The storage fixture's baseline SYSTEM directory is intentionally
    # durable; rebuild the small host fixtures before the next harness.
    python3 "$root/tests/host/fs/fixtures.py"
done
nasm -f bin -I "$out/" "$root/tests/host/proc/files_payload.asm" -o "$out/files-payload.elf"
clang -std=c17 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
    -ffunction-sections -fdata-sections -Wl,--gc-sections \
    -DFS_HOST -D_POSIX_C_SOURCE=200809L -pthread -I "$root/src/kernel/include" -I "$root/src/kernel/fs" \
    "$root/tests/host/proc/files_test.c" "$root/tests/host/proc/signal_legacy.c" \
    "$root/tests/host/proc/media_legacy.c" \
    "$root/tests/host/proc/desktop_legacy.c" "$root/src/kernel/fs/fs_port.c" \
    "$root/src/kernel/fs/blkreq.c" "$root/src/kernel/fs/cache.c" "$root/src/kernel/fs/path.c" "$root/src/kernel/fs/fat.c" \
    "$root/src/kernel/fs/vfs.c" "$root/src/kernel/fs/fs_ro.c" "$root/src/kernel/fs/iso9660.c" "$root/tests/host/fs/fake.c" \
    "$root/src/kernel/probes/f2_probes_files.c" -o "$out/files_test"
"$out/files_test" "$out/fs/fat32.img" "$out/fs/fat16.img" "$out/files-payload.elf" "$out/fs/fat12.img"
# G1: the time-zone service, the RTC in local time and FAT stamps on the
# same production FAT/VFS/posix path (fresh fixtures: files_test writes them).
python3 "$root/tests/host/fs/fixtures.py"
clang -std=c17 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
    -ffunction-sections -fdata-sections -Wl,--gc-sections \
    -DFS_HOST -D_POSIX_C_SOURCE=200809L -pthread -I "$root/src/kernel/include" -I "$root/src/kernel/fs" \
    "$root/tests/host/proc/localtime_test.c" "$root/tests/host/proc/signal_legacy.c" \
    "$root/tests/host/proc/media_legacy.c" \
    "$root/tests/host/proc/desktop_legacy.c" "$root/src/kernel/fs/fs_port.c" \
    "$root/src/kernel/fs/blkreq.c" "$root/src/kernel/fs/cache.c" "$root/src/kernel/fs/path.c" "$root/src/kernel/fs/fat.c" \
    "$root/src/kernel/fs/vfs.c" "$root/src/kernel/fs/fs_ro.c" "$root/src/kernel/fs/iso9660.c" "$root/tests/host/fs/fake.c" \
    "$root/src/kernel/probes/f2_probes_files.c" -o "$out/localtime_test"
"$out/localtime_test" "$out/fs/fat32.img" "$out/fs/fat16.img" "$root/config/desktop-defaults.cfg"

# f9-01: Setup CD media (boot image, ISO, eligibility, manifest) and the
# kernel model (cdview, boot-CD identification, Setup-mode storage start).
python3 "$root/scripts/test/cd_media_tests.py"

# f9-03: production Setup pages, keyboard flow, strict INF and fake transaction.
python3 "$root/tests/host/setup/run.py"
nice -n 19 python3 "$root/tests/host/setup/run.py" --reportdest

# F2 app controller: sanitized records/captures plus an exact 8 KiB guarded
# stack regression, and negative controls for the stack and compiler guards.
sweep_unit python3 -m unittest discover -s "$root/tests/host" -p test_app_gate.py

# F4: production mixer, stream syscalls, persistent settings and mock AC97.
bash "$root/tests/host/audio/run.sh"

# F1 USB: production UHCI/OHCI/EHCI register/DMA models.
bash "$root/tests/host/usb/run.sh"
bash "$root/tests/host/usb/storage_run.sh"
bash "$root/tests/host/usb/ehci_run.sh"

# F6: production ownership/queues and three register-level NIC models.
bash "$root/tests/host/net/run.sh"
# fx-dukeirq r2: DOS VM side of F6 (bridge, NE2000 and its level IRQ line,
# IPX, tap, ports, NETID, virtual IRQ, MSCDEX, lifecycle, process exit).
# Not run here before, it went stale after fx-bootmap and fx-folderids.
bash "$root/tests/host/vm/run.sh"
python3 "$root/tests/host/lwip/workspace_run.py"
python3 "$root/tests/host/lwip/run.py" --case fx-bootmap
python3 "$root/tests/host/lwip/fd_run.py" --frame
python3 -B "$root/tests/host/net/test_ipx.py"
python3 "$root/tests/host/lwip/run.py"
python3 "$root/tests/host/lwip/run.py" --case fx-sntp
python3 "$root/tests/host/lwip/run.py" --case fx-beta-winsock
python3 "$root/tests/host/lwip/fd_run.py"
python3 "$root/tests/host/lwip/run.py" --kernel
python3 "$root/tests/host/net/test_user_tools.py"
python3 -B "$root/tests/host/net/test_netshare.py"
python3 -B "$root/tests/host/net/netshare_target.py"
nice -n 19 python3 -B "$root/tests/host/net/test_smb.py"
nice -n 19 python3 -B "$root/tests/host/net/test_network_integration.py"
# fx-netprint: spooler -> provider -> kernel router/SMB client -> nw2 server.
nice -n 19 python3 -B "$root/tests/host/net/test_netprint.py"
# fx-pointprint: bounded discovery and attempt-owned staging components.
nice -n 19 python3 -B "$root/tests/host/net/test_pointprint.py"
# fx-peerqual: CiukiOS SMB client/server, names, passwords and LPT capture
# against Samba in an isolated namespace (skips without Samba or namespaces).
nice -n 19 python3 -B "$root/tests/host/net/test_peerqual.py"
# fx-pppqual: Dial-Up client/server, Direct Cable Connection and PPTP against
# pppd/chat 2.5.4 and pptpd 1.5.0 in an isolated namespace (skips without
# pppd, chat or namespaces; PPTP needs the recorded pptpd tarball).
nice -n 19 python3 -B "$root/tests/host/lwip/test_pppqual.py"


# f4-05: the kernel's integer OPL3 port sample for sample against the pinned
# upstream DBOPL C++ (third_party/vsbhda, archive hash checked first), and
# its generated tables against their floating-point formulas.
python3 - "$root" <<'PY'
import hashlib, json, sys
from pathlib import Path
pin = Path(sys.argv[1]) / "third_party/vsbhda"
meta = json.loads((pin / "UPSTREAM.json").read_text())
assert hashlib.sha256((pin / meta["archive"]).read_bytes()).hexdigest() == meta["sha256"], "VSBHDA archive hash"
PY
rm -rf "$out/dbopl" && mkdir -p "$out/dbopl"
tar -xzf "$root/third_party/vsbhda/source-75fa4bb.tar.gz" -C "$out/dbopl" --strip-components=2 \
    --wildcards '*/src/DBOPL.CPP' '*/src/DBOPL.H' '*/src/CONFIG.HPP'
clang++ -std=c++17 -O1 -g -w -fsanitize=address -I "$out/dbopl" -c "$out/dbopl/DBOPL.CPP" -o "$out/dbopl/dbopl.o"
clang -std=c17 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -DCIUKI_HOST_OPL3 \
    -I "$root/src/kernel/include" -c "$root/src/kernel/audio/opl3.c" -o "$out/dbopl/opl3_port.o"
clang++ -std=c++17 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -I "$out/dbopl" -I "$root/src/kernel/include" \
    "$root/tests/host/opl3_ref_test.cpp" "$out/dbopl/dbopl.o" "$out/dbopl/opl3_port.o" -o "$out/opl3_ref_test"
"$out/opl3_ref_test"
python3 "$root/tests/host/test_opl3_tables.py"

# sec-k06: production Win32 isolation, SYSTEM registry and restart journals.
sweep_unit python3 -B -m unittest discover -s "$root/tests/host/security" -p test_win32_broker.py
# end sec-k06
# --- sec-user-05 block (begin) ---
# H11: ADVAPI32 token/SID/name/privilege facade over the kernel token objects,
# Win32 profile environment/console/shell folders, native passwd adapters and
# per-user mixer preferences (the per-session joystick store runs in the
# joystick runner above).
sweep_unit python3 -B -m unittest discover -s "$root/tests/host/security" -p test_identity_facades.py
# --- sec-user-05 block (end) ---

# F5 personality mechanisms, fixture parity and core selector wiring.
sweep_unit python3 -B -m unittest discover -s "$root/tests/host/win32" -p test_kernel_core.py
sweep_unit python3 -B -m unittest discover -s "$root/tests/host/win32" -p test_registry.py
# fx-stockapps: authored Windows-path launchers, App Paths and Read Me icons (H0 only).
sweep_unit nice -n 19 python3 -B -m unittest discover -s "$root/tests/host/win32" -p test_stockapps.py
python3 -B -m unittest discover -s "$root/tests/host/proc" -p test_w32srv.py

# F0-46: instrument executed production IRQ and deferred paths.
python3 -B "$root/tests/host/irq_work_replay.py"
# fx-pollherd round 2: the input poll's wake latency under a busy device worker.
sweep_unit python3 -B -m unittest discover -s "$root/tests/host" -p test_pollherd_latency.py

# f5-05B real CIUKI_SYS_W32 backend over production VM/sections, H0 only.
# fx-hostred2: about 1030 s whole, so it runs in the groups of
# tests/host/suite_groups.json (check: every test in exactly one group), one
# after another: they share one build folder.
# fx-hostpar: under --without-suite-groups the sweep runs these groups itself.
python3 -B "$root/tests/host/suite_groups.py" check
if ((!suite_groups_external)); then
    kernel_loader_groups=$(python3 -B "$root/tests/host/suite_groups.py" list |
        awk '$1 == "tests.host.win32.test_kernel_loader" {print $2}')
    test -n "$kernel_loader_groups"
    for group in $kernel_loader_groups; do
        python3 -B "$root/tests/host/suite_groups.py" run tests.host.win32.test_kernel_loader "$group"
    done
fi

# f5-06 kernel32 production VFS endpoints and direct-file INI parity.
sweep_unit python3 -B -m unittest discover -s "$root/tests/host/win32" -p test_kernel32.py
# fx-gtaheap: resident heap observations and the exact IA-32 layout replay.
nice -n 19 python3 -B -m unittest discover -s "$root/tests/host/win32" -p test_heap_observation.py
host_h1 nice -n 19 "$root/build/host/win32/heap-wine/observation-layout32"
sweep_unit python3 -B "$root/tests/host/win32/test_winsock.py"
sweep_unit python3 -B "$root/tests/host/test_winsock_probe.py"
# f3-63: the classic-kernel H50 CPU boot is retired. Native DOS file API
# tests above and unified H56/H57 below retain the supported coverage.

# f3-56: unified CiukiDOS DFV2 binding (fork build, native matrix, CPU boots).
bash "$root/tests/host/dos/run_unified_binding.sh"
# f3-57: unified CiukiDOS local IFS (live VFS backend, critical errors,
# activation barrier, kernel=unified installation record).
bash "$root/tests/host/dos/run_unified_file.sh"
# fx-quakepak: archive-independent DPMI pak opens, host/caller RM stacks.
python3 -B "$root/tests/host/dos/quakepak.py"
# DOS Box memory: XMS visible in front of the guest INT 2Fh chain, FreeCOM's
# XMS swap, free conventional memory against Wolfenstein 3-D 1.4's own check
# and the game itself on the production VM code (uses the H57 qualification).
bash "$root/tests/host/dos/run_dos_memory.sh"
# DOS extenders: a DOS/4GW 1.97 client and the Warcraft II demo under DOS/4GW
# Professional 1.97 (selector 40h, nested saved flags images), with and
# without the EMMXXXX0 device (needs Open Watcom; uses the H57 qualification).
bash "$root/tests/host/dos/run_dos_extenders.sh"
# fx-batchpause: batches that wait for a key (PAUSE, CHOICE, a CALLed batch, a
# program reading the keyboard) keep their "close on exit" DOS Box until the
# shell's announced prompt (the CiukiDOS shell fork; uses the H57 qualification).
bash "$root/tests/host/dos/run_batchpause.sh"
# fx-beta-dosproof: exact supplemental clients; no QEMU or canonical build.
bash "$root/tests/host/dos/run_dosproof_serial.sh"
python3 -B "$root/tests/host/dos/dosproof.py"
sweep_unit python3 -B -m unittest discover -s "$root/tests/host" -p test_dosproof.py
# File-backed optical media: the same runtime suite as --isomount.
sweep_unit python3 -B "$root/tests/host/test_isomount.py"
# fx-kmod K1 (also alone with --kmod).
bash "$root/scripts/test/host_kmod_tests.sh"

exit "$dosvm_status"
