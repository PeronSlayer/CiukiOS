"""fx-r300 round 1: the Linux stable v6.1.100 radeon KMS units for
R300/R350/RV350/RV380 and R420/R423/RV410 (docs/design/f7-family-radeon-r300.md).

The upstream files in third_party/linux-radeon-6.1.100 are compiled
unmodified against the Linux service headers of include/
(ciuki_radeon_kms_linux.h, family-local until fx-gpuplat publishes the shared
ones). The register-safety tables r100/rn50/r200/r300/r420_reg_safe.h are
generated at build time by the upstream host program mkregtable.c from
reg_srcs/<family>, exactly as the upstream Makefile rule
$(obj)/%_reg_safe.h does. port.c implements the platform services the
header declares; excluded.c is the excluded-family trap and the refusals of
the excluded feature paths. Round 1 builds the objects only (no kernel
link: the TTM/GEM/dma-fence/dma-resv services are fx-gpuplat's)."""
# SPDX-License-Identifier: GPL-2.0-only
from pathlib import Path
import re
import subprocess

ROOT = Path(__file__).resolve().parents[5]
HERE = Path(__file__).resolve().parent
LINUX = ROOT / "third_party/linux-radeon-6.1.100"
RADEON = LINUX / "drivers/gpu/drm/radeon"
REG_TABLES = ("r100", "rn50", "r200", "r300", "r420")
UPSTREAM_UNITS = ("r100.c", "r200.c", "r300.c", "r420.c", "radeon_asic.c", "radeon_device.c", "radeon_gart.c",
                  "radeon_irq_kms.c", "radeon_ring.c", "radeon_ib.c", "radeon_fence.c", "radeon_sa.c",
                  "radeon_semaphore.c", "radeon_sync.c", "radeon_cs.c")
GLUE_UNITS = ("port.c", "params.c", "excluded.c")

# Every undefined symbol of the compiled units belongs to exactly one class
# (classify() fails on anything else, so nothing is bound silently):
#  - excluded: functions of the ASIC families/blocks outside the frozen list
#    that radeon_asic.c's tables name; bound to ciuki_radeon_kms_excluded.
#  - not_admitted: radeon units of later rounds (BIOS tables, display, power
#    management, AGP, GEM front end, self-tests); bound to
#    ciuki_radeon_kms_not_admitted until each unit is compiled.
#  - shared: fx-gpuplat's TTM/GEM/dma-fence/dma-resv services and the
#    radeon_object.c/radeon_ttm.c API over them (round 2); the host tests
#    link a double (tests/host/radeon_kms_harness.c).
#  - libc: the kernel's own string/stack-protector/64-bit division helpers.
EXCLUDED_FAMILY = re.compile(r"^(r600|rv6xx|rv730|rv740|rv770|r520|rv515|rs400|rs600|rs690|rs780|evergreen|cayman|ni_|"
                             r"si_|cik|ci_|kv_|sumo|trinity|btc_|cypress|uvd_v|vce_v|tn_|dce3_|dce4_|dce6_|dce8_|"
                             r"avivo_|radeon_uvd_|radeon_vce_|radeon_vm_)")
NOT_ADMITTED = frozenset("""
radeon_agp_fini radeon_agp_init radeon_agp_resume radeon_agp_suspend
atom_allocate_fb_scratch atom_asic_init atom_parse atombios_get_backlight_level atombios_set_backlight_level
radeon_atom_disp_eng_pll_init radeon_atom_encoder_init radeon_atom_get_engine_clock radeon_atom_get_memory_clock
radeon_atom_initialize_bios_scratch_regs radeon_atom_set_clock_gating radeon_atom_set_engine_clock
radeon_atom_set_memory_clock radeon_benchmark radeon_test_moves radeon_test_syncing
radeon_combios_asic_init radeon_combios_initialize_bios_scratch_regs radeon_save_bios_scratch_regs
radeon_restore_bios_scratch_regs radeon_get_bios radeon_get_clock_info radeon_connector_hotplug
radeon_crtc_handle_vblank radeon_update_display_priority radeon_fbdev_robj_is_fb radeon_fbdev_set_suspend
radeon_legacy_get_backlight_level radeon_legacy_get_engine_clock radeon_legacy_get_memory_clock
radeon_legacy_set_backlight_level radeon_legacy_set_clock_gating radeon_legacy_set_engine_clock
radeon_pm_compute_clocks radeon_pm_fini radeon_pm_init radeon_pm_late_init radeon_pm_resume radeon_pm_suspend
radeon_gem_debugfs_init radeon_gem_fini radeon_gem_init
""".split())
SHARED = frozenset("""
radeon_bo_create radeon_bo_evict_vram radeon_bo_fini radeon_bo_get_surface_reg radeon_bo_init radeon_bo_kmap
radeon_bo_kunmap radeon_bo_list_validate radeon_bo_pin radeon_bo_pin_restricted radeon_bo_unpin radeon_bo_unref
radeon_ttm_set_active_vram_size radeon_ttm_tt_has_userptr
dma_fence_add_callback dma_fence_context_alloc dma_fence_init dma_fence_release dma_fence_remove_callback
dma_fence_signal dma_fence_signal_locked dma_fence_wait_timeout dma_resv_iter_first dma_resv_iter_next
dma_resv_reserve_fences drm_gem_object_free drm_gem_object_lookup ttm_bo_reserve ttm_bo_unreserve
ttm_eu_backoff_reservation ttm_eu_fence_buffer_objects ttm_eu_reserve_buffers ttm_bo_lock_delayed_workqueue
ttm_bo_unlock_delayed_workqueue
""".split())
LIBC = frozenset("memcpy memset memmove memcmp strlen strcmp strncmp snprintf __stack_chk_fail __stack_chk_guard "
                 "__udivdi3 __umoddi3 __divdi3 __moddi3".split())
TRAPS = {"excluded": "ciuki_radeon_kms_excluded", "not_admitted": "ciuki_radeon_kms_not_admitted"}


def classify(undefined):
    """Map each undefined symbol to its class; SystemExit on an unknown one."""
    out, unknown = {}, []
    for s in sorted(undefined):
        if s in LIBC:
            out[s] = "libc"
        elif s in SHARED:
            out[s] = "shared"
        elif s in NOT_ADMITTED:
            out[s] = "not_admitted"
        elif EXCLUDED_FAMILY.match(s):
            out[s] = "excluded"
        else:
            unknown.append(s)
    if unknown:
        raise SystemExit(f"radeon KMS port: unclassified undefined symbols {unknown}")
    return out


def trap_symbols(undefined):
    """--defsym pairs binding the excluded and not-admitted symbols to their trap."""
    return {s: TRAPS[c] for s, c in classify(undefined).items() if c in TRAPS}


def upstream_sources():
    files = [RADEON / n for n in UPSTREAM_UNITS]
    missing = [str(f) for f in files if not f.is_file()]
    if missing:
        raise SystemExit(f"radeon KMS port: missing {missing}")
    return files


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


def includes(generated: Path):
    return ["-I", str(HERE / "include"), "-I", str(generated), "-I", str(RADEON),
            "-I", str(LINUX / "include"), "-I", str(LINUX / "include/uapi")]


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


# Host-tier sanitizer exemptions for upstream idioms (see flags()); the
# address radeon_cs_ib_vm_chunk forms from the NULL fpriv is never used.
HOST_SANITIZER_EXEMPTIONS = {"radeon_cs.c": ["-fno-sanitize=null"]}


EXPORTS = ("radeon_kms_*",)
