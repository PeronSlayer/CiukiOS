"""The Linux stable v6.1.100 radeon KMS units for discrete R100/R200 and
R300/R350/RV350/RV380/R420/R423/RV410 (docs/design/f7-family-radeon-r300.md).

The pinned upstream files remain unchanged; listed error-unwind patches
are applied to generated copies. Round 13 compiles the display units on
the shared KMS/DDC services and the exact upstream pitch and GCD helpers. Round 3: against the shared Linux DRM layer's headers
(src/kernel/drivers/video/linuxdrm/include, <ciuki_linuxdrm.h>, and the
vendored upstream DRM/dma-fence headers of third_party/linux-drm-6.1.100)
with the family overlay include/ (ciuki_radeon_kms_ldrm.h: PCI, the lent
register BAR, contiguous DMA, firmware, the interrupt line, the thin TTM
declarations, the display/I2C declarations radeon_mode.h names), and linked
against the layer's combined object (scripts/linuxdrm_combine.py
combine_module: every Linux name the layer defines is reached in its
linuxdrm__ namespace). The register-safety tables r100/rn50/r200/r300/r420_reg_safe.h are
generated at build time by the upstream host program mkregtable.c from
reg_srcs/<family>, exactly as the upstream Makefile rule
$(obj)/%_reg_safe.h does. port.c implements the platform services the
header declares; excluded.c is the excluded-family trap and the refusals of
the excluded feature paths. Round 2 adds the memory manager and GEM front
end (radeon_object.c, radeon_ttm.c, radeon_gem.c, radeon_prime.c), the KMS
core (radeon_kms.c; radeon_drv.c is included unchanged by device.c for its
static ioctl table and kms_driver), the BIOS-table units of decision D4
(radeon_bios.c, radeon_combios.c, radeon_atombios.c, atom.c,
radeon_clocks.c) and radeon_agp.c (CONFIG_AGP is not set: its entry points
are the empty upstream bodies). Round 3: GEM, the vma offset manager,
dma-fence, dma-resv and the ioctl dispatch are the layer's compiled
upstream units (round 2's thin adapters gem.c and fence.c and device.c's
drm_ioctl copy are gone); device.c is the probe/load/client/map glue on the
layer's seam (linuxdrm.h). Round 4 (design section 12): TTM
(drivers/gpu/drm/ttm), the page/DMA service, the AGP seam, request_irq and
request_firmware are the layer's compiled services (round 3's thin ttm.c
and the family's DMA, firmware and interrupt glue are gone);
drm_gem_ttm_helper.c (Linux's drm_ttm_helper) is the layer's since the
gpuplat round-6 merge (compiled once for every TTM module); CONFIG_AGP is the layer's,
so radeon_agp.c compiles with its upstream body. UNIT_DEFINES lists the
call-site interpositions (no upstream byte changes; PATCHES.md rounds 4
and 5). fx-radeonops final round: radeon_pm.c compiles whole (the profile
power-management path of the pre-R600 boards, PM_METHOD_PROFILE; its device
files reach port.c's registry through UNIT_DEFINES)."""
# SPDX-License-Identifier: GPL-2.0-only
from pathlib import Path
import re
import subprocess

ROOT = Path(__file__).resolve().parents[5]
HERE = Path(__file__).resolve().parent
LAYER = ROOT / "src/kernel/drivers/video/linuxdrm"
LINUX_DRM = ROOT / "third_party/linux-drm-6.1.100"
LINUX = ROOT / "third_party/linux-radeon-6.1.100"
RADEON = LINUX / "drivers/gpu/drm/radeon"
REG_TABLES = ("r100", "rn50", "r200", "r300", "r420")
DRM = LINUX / "drivers/gpu/drm"
UPSTREAM_UNITS = ("r100.c", "r200.c", "r300.c", "r420.c", "radeon_asic.c", "radeon_device.c", "radeon_gart.c",
                  "radeon_irq_kms.c", "radeon_ring.c", "radeon_ib.c", "radeon_fence.c", "radeon_sa.c",
                  "radeon_semaphore.c", "radeon_sync.c", "radeon_cs.c",
                  # round 2: memory manager and GEM front end, KMS core, BIOS tables (D4), AGP stubs
                  "radeon_object.c", "radeon_ttm.c", "radeon_gem.c", "radeon_prime.c", "radeon_kms.c",
                  "radeon_bios.c", "radeon_combios.c", "radeon_atombios.c", "atom.c", "radeon_clocks.c",
                  "radeon_agp.c", "radeon_mn.c", "radeon_benchmark.c", "radeon_test.c",
                  # fx-radeonops final round: the power-management unit, whole
                  "radeon_pm.c")
# Round 13: actual display and DDC implementation on the shared KMS core.
DISPLAY_UNITS = ("radeon_display.c", "radeon_connectors.c", "radeon_encoders.c",
                 "radeon_i2c.c", "radeon_legacy_crtc.c", "radeon_legacy_encoders.c",
                 "radeon_legacy_tv.c", "atombios_crtc.c", "atombios_encoders.c",
                 "atombios_i2c.c", "radeon_cursor.c", "atombios_dp.c")
# Round 4 compiled drivers/gpu/drm/drm_gem_ttm_helper.c (drm_ttm_helper-y
# of drivers/gpu/drm/Makefile) here; since the gpuplat round-6 merge the
# shared layer compiles it once for every TTM module (its TTM_HELPER_UNITS).
HELPER_UNITS = ()
BASE_HELPER_UNITS = ("lib/math/gcd.c",)
GLUE_UNITS = ("port.c", "excluded.c", "device.c", "ddx_transport.c", "front.c")
# Glue that includes an upstream unit (device.c: radeon_drv.c) compiles with
# the upstream warning set of flags().
GLUE_WITH_UPSTREAM = ("device.c",)
# Thin service adapters left (design sections 10.3, 11, 12): none since
# round 4 (TTM, DMA, AGP, IRQ and firmware are the layer's).
ADAPTERS = {}
# Call-site interpositions (design 12.2, PATCHES.md round 4): the upstream
# call is renamed for one unit at compile time and reaches CiukiOS glue that
# calls the layer's upstream function and adds the CiukiOS rule.
#  - radeon_ttm.c's ttm_range_man_init/_fini (radeon_ttm_init_vram,
#    radeon_ttm_fini): the VRAM range manager covers the owner's 3D heap only
#    (gpu-platform-complete.md 12.2), so device.c reserves the VRAM outside
#    the heap with pinned kernel objects before any other VRAM object exists;
#  (round 6: radeon_agp.c's agp_copy_info interposition is gone: the layer
#  fills agp_kern_info.device with the seam's host bridge since gpuplat
#  round 5.)
UNIT_DEFINES = {
    "radeon_ttm.c": ["-Dttm_range_man_init_nocheck=ciuki_radeon_kms_range_man_init",
                     "-Dttm_range_man_fini_nocheck=ciuki_radeon_kms_range_man_fini"],
    # Round 5 (review finding 3): the lockup paths of the ioctls
    # (radeon_cs.c 603/679 radeon_cs_handle_lockup, radeon_gem.c 261
    # radeon_gem_handle_lockup) reach radeon_gpu_reset through device.c's
    # ciuki_radeon_kms_gpu_reset, which refuses once the owner lost the
    # device: radeon_ring_backup indexes the ring with the read-back
    # rptr_save_reg before masking it (radeon_ring.c 304-330), and a lost
    # device reads 0xffffffff.
    "radeon_cs.c": ["-Dradeon_gpu_reset=ciuki_radeon_kms_gpu_reset"],
    "radeon_object.c": ["-Dradeon_ttm_init=ciuki_radeon_kms_ttm_init"],
    "radeon_gem.c": ["-Dradeon_gpu_reset=ciuki_radeon_kms_gpu_reset"],
    # Round 6 (directive item 3): the R420-family CP errata pair of the
    # upstream suspend/resume (r420.c 206-240, static) reached by device.c's
    # CP park/unpark through two wrappers the forced first line declares
    # (include/ciuki_radeon_kms_r420.h); r420.c itself is unchanged.
    "r420.c": ["-include", str(HERE / "include/ciuki_radeon_kms_r420.h")],
    # fx-radeonops final round: radeon_pm.c's power_profile/power_method
    # device files (radeon_pm_late_init) reach port.c's per-device registry
    # instead of the layer's accepted-and-never-shown files, so the native
    # owner reads and writes them (device.c radeon_kms_device_file); the
    # forced first line declares the registry and lib/kstrtox.c's two
    # parsers the sysfs store handlers use.
    "radeon_pm.c": ["-Ddevice_create_file=ciuki_radeon_kms_device_create_file",
                    "-Ddevice_remove_file=ciuki_radeon_kms_device_remove_file",
                    "-include", str(HERE / "include/ciuki_radeon_kms_pm.h")],
}

# Every undefined symbol of the compiled units belongs to exactly one class
# (classify() fails on anything else, so nothing is bound silently):
#  - excluded: functions of the ASIC families/blocks outside the frozen list
#    that radeon_asic.c's tables name; bound to ciuki_radeon_kms_excluded.
#  - not_admitted: Linux PCI/aperture registration and IGP cache changes.
#    Display, power management (radeon_pm.c since the fx-radeonops final
#    round), diagnostics and USERPTR entry points must resolve to real
#    module/shared implementations.
#  - shared: the names the shared Linux DRM layer defines (its combined
#    object's renamed globals, scripts/linuxdrm_combine.py library_symbols,
#    passed to classify() as `shared`) and its seam (linuxdrm_*).
#  - libc: the kernel's own string/stack-protector/64-bit division helpers.
EXCLUDED_FAMILY = re.compile(r"^(r600|rv6xx|rv730|rv740|rv770|r520|rv515|rs400|rs600|rs690|rs780|evergreen|cayman|ni_|"
                             r"si_|cik|ci_|kv_|sumo|trinity|btc_|cypress|uvd_v|vce_v|tn_|dce3_|dce4_|dce6_|dce8_|"
                             r"avivo_|radeon_uvd_|radeon_vce_|radeon_vm_)")
# DP/AUX and the RV515 TV scaler are absent from the frozen R300/R4xx
# silicon. Their references in generic connector/ATOM tables remain traps.
EXCLUDED_DISPLAY = frozenset("""
atom_rv515_force_tv_scaler radeon_dp_aux_transfer_native
""".split()) | frozenset("""
drm_dp_aux_register drm_dp_aux_unregister drm_dp_bw_code_to_link_rate
drm_dp_channel_eq_ok drm_dp_clock_recovery_ok drm_dp_dpcd_read
drm_dp_dpcd_read_link_status drm_dp_dpcd_write drm_dp_get_adjust_request_pre_emphasis
drm_dp_get_adjust_request_voltage drm_dp_link_rate_to_bw_code
drm_dp_link_train_channel_eq_delay drm_dp_link_train_clock_recovery_delay
""".split())
# fx-radeonops final round: radeon_pm.c's hwmon sensors register only for
# the RV6XX-and-later thermal controllers (radeon_hwmon_init: THERMAL_TYPE_
# RV6XX..KV); R100-R4xx report THERMAL_TYPE_NONE, so both calls are traps.
EXCLUDED_SENSOR = frozenset("""
hwmon_device_register_with_groups hwmon_device_unregister
""".split())
NOT_ADMITTED = frozenset("""
drm_aperture_remove_conflicting_pci_framebuffers pci_register_driver pci_unregister_driver
set_memory_uc set_memory_wb
""".split())
# Round 3: the shared services are the layer's (classify's `shared`).
SHARED = frozenset()
LIBC = frozenset("memcpy memset memmove memcmp strlen strcmp strncmp snprintf __stack_chk_fail __stack_chk_guard "
                 "__udivdi3 __umoddi3 __divdi3 __moddi3".split())
TRAPS = {"excluded": "ciuki_radeon_kms_excluded", "not_admitted": "ciuki_radeon_kms_not_admitted"}


def classify(undefined, shared=()):
    """Map each undefined symbol to its class; SystemExit on an unknown one.
    shared: the names the shared layer's combined object defines."""
    out, unknown = {}, []
    shared = set(shared) | SHARED
    for s in sorted(undefined):
        if s in LIBC:
            out[s] = "libc"
        elif s in shared or s.startswith("linuxdrm_"):
            out[s] = "shared"
        elif s in NOT_ADMITTED:
            out[s] = "not_admitted"
        elif s in EXCLUDED_DISPLAY or s in EXCLUDED_SENSOR or EXCLUDED_FAMILY.match(s):
            out[s] = "excluded"
        else:
            unknown.append(s)
    if unknown:
        raise SystemExit(f"radeon KMS port: unclassified undefined symbols {unknown}")
    return out


def trap_symbols(undefined, shared=()):
    """--defsym pairs binding the excluded and not-admitted symbols to their trap."""
    return {s: TRAPS[c] for s, c in classify(undefined, shared).items() if c in TRAPS}


# Listed source patches (third_party/linux-radeon-6.1.100/PATCHES.md): each
# applies with --fuzz=0 to generated copies under build/external; a patch
# may span several units (0003: the predicate in atombios_encoders.c and
# its one caller in radeon_connectors.c).
PATCHES = {"0001-userptr-pin-error.patch": ("radeon_ttm.c",),
           "0002-modeset-errors.patch": ("radeon_display.c",),
           "0003-coherent-encoder-kind.patch": ("atombios_encoders.c", "radeon_connectors.c"),
           "0004-pll-update-deadline.patch": ("radeon_legacy_crtc.c",),
           "0005-suspended-display-pins.patch": ("radeon_device.c", "radeon_legacy_crtc.c", "radeon_cursor.c", "radeon_display.c"),
           "0006-gart-map-lifetime.patch": ("radeon_gart.c",),
           "0007-diagnostic-cleanup.patch": ("radeon_benchmark.c", "radeon_test.c"),
           # fx-radeonops final round: the power states' clock modes are
           # released (radeon_pm_fini_old, the COMBIOS unused/failed states,
           # the ATOM 1-3 table without a valid mode); upstream master
           # still leaks them (PATCHES.md).
           "0008-pm-clock-info-release.patch": ("radeon_pm.c", "radeon_combios.c", "radeon_atombios.c")}
PATCHED_UNITS = {unit: tuple(name for name, units in PATCHES.items() if unit in units)
                 for units in PATCHES.values() for unit in units}


def patch_part(patch_text, rel):
    """The hunks of one file of a unified diff (from its '--- a/<rel>' line
    to the next file header)."""
    lines = patch_text.splitlines(keepends=True)
    start = lines.index(f"--- a/{rel}\n")
    end = next((i for i in range(start + 2, len(lines)) if lines[i].startswith("--- a/")), len(lines))
    return "".join(lines[start:end])


def patched(source):
    """Listed source patches; pinned source bytes stay intact."""
    import hashlib
    import shutil
    patches = [HERE / "patches" / name for name in PATCHED_UNITS[Path(source).name]]
    rel = Path(source).relative_to(LINUX)
    base = ROOT / "build/external/linux-radeon-6.1.100-ciuki"
    dest = base / rel
    parts = [patch_part(patch.read_text(), rel.as_posix()) for patch in patches]
    digest = hashlib.sha256(Path(source).read_bytes() + "".join(parts).encode()).hexdigest()
    stamp = dest.with_suffix('.stamp')
    if not dest.exists() or not stamp.exists() or stamp.read_text() != digest:
        dest.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(source, dest)
        for part in parts:
            subprocess.run(["patch", "--batch", "--fuzz=0", "-p1"], input=part.encode(),
                           cwd=base, check=True, capture_output=True)
        stamp.write_text(digest)
    return dest


def upstream_sources():
    files = ([RADEON / n for n in (*UPSTREAM_UNITS, *DISPLAY_UNITS)] +
             [DRM / n for n in HELPER_UNITS] + [LINUX / n for n in BASE_HELPER_UNITS])
    missing = [str(f) for f in files if not f.is_file()]
    if missing:
        raise SystemExit(f"radeon KMS port: missing {missing}")
    # radeon_align_pitch is shared by fbdev and KMS dumb buffers. Only this
    # exact function is needed without a Linux fbcon provider.
    fb = (RADEON / "radeon_fb.c").read_text()
    marker = "int radeon_align_pitch(struct radeon_device *rdev, int width, int cpp, bool tiled)\n{"
    if fb.count(marker) != 1:
        raise SystemExit("radeon_fb.c: unexpected pitch helper signature")
    start = fb.index(marker)
    end = fb.index("\n}\n", start) + 3
    target = ROOT / "build/external/linux-radeon-6.1.100-ciuki/radeon_pitch.c"
    target.parent.mkdir(parents=True, exist_ok=True)
    generated = fb[:fb.index("#include")] + '#include "radeon.h"\n' + fb[start:end]
    if not target.exists() or target.read_text() != generated:
        target.write_text(generated)
    return [patched(f) if f.name in PATCHED_UNITS else f for f in files] + [target]


def glue_sources():
    return [HERE / n for n in GLUE_UNITS]


def sources():
    return upstream_sources() + glue_sources()


def generate(out: Path, cc=("cc",)):
    """Build mkregtable for the host and write <family>_reg_safe.h into out."""
    out.mkdir(parents=True, exist_ok=True)
    tool = out / "mkregtable"
    subprocess.run([*cc, "-O1", "-o", str(tool), str(RADEON / "mkregtable.c")], check=True)
    for family in REG_TABLES:
        text = subprocess.run([str(tool), str(RADEON / "reg_srcs" / family)], check=True,
                              capture_output=True, text=True).stdout
        target = out / f"{family}_reg_safe.h"
        if not target.exists() or target.read_text() != text:
            target.write_text(text)
    return out


def unit_defines(source) -> list:
    """The call-site interpositions of one unit (UNIT_DEFINES)."""
    return list(UNIT_DEFINES.get(Path(source).name, []))


def includes(generated: Path):
    """The family overlay first, then the shared layer's headers (its
    service header and the vendored upstream DRM/TTM/dma-fence headers),
    then the radeon unit directory and the radeon-only upstream headers
    (drm_pciids.h, drm_fixed.h, radeon_drm.h; drm_gem_ttm_helper.h is the
    layer's)."""
    return ["-I", str(HERE / "include"), "-I", str(LAYER / "include"), "-I", str(LAYER),
            "-I", str(LINUX_DRM / "include"), "-I", str(LINUX_DRM / "include/uapi"), "-I", str(generated),
            "-I", str(RADEON), "-I", str(LINUX / "include"), "-I", str(LINUX / "include/uapi")]


def owner_includes():
    """The include path of the handover owner (owner.c) and of radeon2d's
    backend (radeon2d/kms_owner.c): the port directory and the layer's
    freestanding seam (linuxdrm.h), nothing of Linux (round 6: one list for
    scripts/build_kernel.py stage_radeon_kms and the display model test)."""
    return ["-I", str(HERE), "-I", str(LAYER)]


def base_flags():
    """What the shared layer builds every Linux-side unit with (linuxdrm
    build.py flags(): Linux's gnu11, __KERNEL__, -fno-strict-overflow and
    -fno-delete-null-pointer-checks), for the upstream units and the glue."""
    return ["-std=gnu11", "-D__KERNEL__", "-DCONFIG_MMU_NOTIFIER=1", "-fno-strict-overflow", "-fno-delete-null-pointer-checks"]


def flags():
    """Warnings the unmodified upstream sources do not clear under the
    kernel's -Wall -Wextra -Werror (Linux builds drivers/gpu/drm/radeon with
    -Wall plus its own set, without -Wextra, and with -Wno-sign-compare,
    -Wno-missing-field-initializers and -Wno-unused-parameter in
    scripts/Makefile.extrawarn's default level)."""
    return ["-Wno-unused-parameter", "-Wno-sign-compare", "-Wno-unused-function", "-Wno-unused-variable",
            "-Wno-missing-field-initializers", "-Wno-unused-but-set-variable", "-Wno-implicit-fallthrough",
            "-Wno-pointer-sign", "-Wno-unused-const-variable", "-Wno-unused-label", "-Wno-gnu-variable-sized-type-not-at-end",
            "-Wno-shift-negative-value", "-Wno-address-of-packed-member", "-Wno-type-limits",
            "-Wno-tautological-constant-out-of-range-compare", "-Wno-initializer-overrides",
            "-Wno-default-const-init-field-unsafe", "-fno-strict-aliasing", "-fwrapv",
            # Linux's top-level Makefile builds every unit with this; radeon_cs.c
            # 551-552 forms &fpriv->vm from a NULL driver_priv on pre-Cayman
            # parts before it tests RADEON_CS_USE_VM.
            "-fno-delete-null-pointer-checks"]


# Host-tier sanitizer exemptions for upstream idioms (see flags()): the
# address radeon_cs_ib_vm_chunk (radeon_cs.c 551-552) and
# radeon_gem_object_open/close (radeon_gem.c 203, 233) form from the NULL
# driver_priv of a pre-Cayman file is never used.
# radeon_connectors.c needs no exemption since Continuation 17: the upstream
# "coherent" type confusion on R4xx boards with legacy encoders
# (radeon_connectors.c 538-557 against radeon_legacy_encoders.c 1784-1788)
# is fixed by the listed patch 0003 (f7-family-radeon-r300 21.26).
HOST_SANITIZER_EXEMPTIONS = {"radeon_cs.c": ["-fno-sanitize=null"], "radeon_gem.c": ["-fno-sanitize=null"]}


EXPORTS = ("radeon_kms_*",)
