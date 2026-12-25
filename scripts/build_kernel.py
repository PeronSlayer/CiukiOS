#!/usr/bin/env python3
"""Build Ciuki VMM (build/f0/VMM.ELF) with the pinned toolchain.

Checks config/toolchain.json, compiles with the flags of
docs/design/execution-abi.md, links with src/kernel/linker.ld, fails on
undefined symbols, and audits the kernel for x87/MMX/SSE instructions
outside the FPU state-management routines.
"""
from __future__ import annotations

import json
import os
import re
import runpy
import subprocess
import sys
import hashlib
import importlib.util
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "scripts"))
SRC = ROOT / "src" / "kernel"
OUT = ROOT / "build" / "f0"
OBJ = OUT / "obj"

# arch/entry.asm maps four 4 MiB regions. core/vmm.c needs a directory and
# every PDE 768..1022 in the non-PSE worst case. Static entry/descriptor/DF
# tables and stacks are already in __kernel_end. Reserve another nine ISA
# DMA pages for early drivers (ledger_test.c trial_zone_profiles), then keep
# 2 MiB spare. See docs/validation/fx-lowmem.md before changing this budget.
BOOT_MAP_LIMIT = 16 * 1024 * 1024
BOOT_TABLE_PAGES = 1 + (1023 - 768)
BOOT_OTHER_DMA_PAGES = 9
BOOT_MIN_HEADROOM = 2 * 1024 * 1024
KERNEL_VBASE = 0xC0000000

# Keep the 4 KiB single-frame bound after f2-20's increase to 16 KiB task
# stacks. The app controller and supervisor keep a stricter 1 KiB bound for
# the existing storage frames, formatters and interrupt frames.
# Clang measures optimized frames, including inlined callees:
# https://clang.llvm.org/docs/DiagnosticsReference.html#wframe-larger-than
KERNEL_FRAME_LIMIT = 4096
APP_GATE_FRAME_LIMIT = 1024
CFLAGS = [
    f"-ffile-prefix-map={ROOT}=.",
    "--target=i686-unknown-elf", "-march=pentiumpro", "-ffreestanding", "-fno-pic",
    "-fno-pie", "-fno-builtin", "-nostdlib", "-mno-sse", "-mno-sse2", "-mno-mmx",
    "-mno-80387", "-mno-red-zone", "-fno-omit-frame-pointer", "-fno-strict-aliasing",
    "-fstack-protector-strong", "-mstack-protector-guard=global",
    "-mstack-alignment=4", "-std=c17", "-O2", "-g",
    "-Wall", "-Wextra", "-Werror", "-Wno-unused-parameter",
    f"-Wframe-larger-than={KERNEL_FRAME_LIMIT}",
]
# Only these routines may contain FPU/SIMD instructions.
FPU_ALLOWED = {"fpu_fxsave", "fpu_fxrstor", "fpu_fnsave", "fpu_frstor", "fpu_reset_state", "trap_dispatch"}
FPU_ALLOWED_MNEMONICS = {"fxsave", "fxrstor", "fnsave", "frstor", "fninit", "ldmxcsr", "xorps", "fnclex"}
# Per-function admissions outside the FPU context switch. intel2d flushes CPU
# cache lines only after its probe saw CPUID.1:EDX[19] (CLFSH); no other
# function may contain CLFLUSH. fx-bciwc round 2: the Savage store into the
# write-combining BCI alias (SAVAGE.CKM, s3savage/owner.c hw_write_bci_wc,
# bci_wc.h bci_wc_fence always_inline) drains each WC line with SFENCE only
# where CPUID.1:EDX[26] (SSE2) is set, as Linux v6.1 wmb() on 32-bit x86;
# every other CPU takes the locked add.
# fx-chromeh6 part 3: the Chrome9 owner's clflush_cache_range for the module's
# non-snooped GART pages (unichrome/chrome9_owner.c, after its CPUID.1:EDX[19]
# check; WBINVD otherwise), one noinline function as intel2d's.
FPU_ALLOWED_PER_FUNCTION = {"intel2d_clflush_range": {"clflush"}, "hw_write_bci_wc": {"sfence"},
                            "chrome9_clflush_range": {"clflush"}}
# The isolated x87 store evaluator is the only additional x87 boundary.
# Each assembly label is restricted to its own opcode; no driver code runs
# here, and SSE/MMX remain forbidden. FISTTP is reached only after SSE3 CPUID.
FPU_ALLOWED_PER_FUNCTION.update({
    "fpu_x87_store_eval": {"fnsave", "frstor"},
    "fpu_x87_store_eval.done": {"fnsave", "frstor"},
})
for _x87_index, _x87_opcode in enumerate(("fsts", "fstps", "fstl", "fstpl", "fstpt", "fists", "fistps",
                                         "fistl", "fistpl", "fistpll", "fbstp", "fnstcw", "fnstsw", "fnstenv",
                                         "fnsave", "fnstenv", "fnsave", "fisttps", "fisttpl", "fisttpll")):
    FPU_ALLOWED_PER_FUNCTION[f"fpu_x87_store_eval.op{_x87_index}"] = {_x87_opcode}
# fx-tdfxfin Part 11: the memory-source twin (arch/x87_load.asm) for the
# trapped user windows of vm/user_trap.c, admitted label by label in the
# same way; SSE/MMX stay forbidden there too.
FPU_ALLOWED_PER_FUNCTION.update({
    "fpu_x87_load_eval": {"fnsave", "frstor"},
    "fpu_x87_load_eval.done": {"fnsave", "frstor"},
})
for _x87_index, _x87_opcode in enumerate(("fadds", "fmuls", "fcoms", "fcomps", "fsubs", "fsubrs", "fdivs", "fdivrs",
                                         "faddl", "fmull", "fcoml", "fcompl", "fsubl", "fsubrl", "fdivl", "fdivrl",
                                         "fiaddl", "fimull", "ficoml", "ficompl", "fisubl", "fisubrl", "fidivl",
                                         "fidivrl", "fiadds", "fimuls", "ficoms", "ficomps", "fisubs", "fisubrs",
                                         "fidivs", "fidivrs", "flds", "fldl", "fldt", "fildl", "filds", "fildll",
                                         "fbld", "fldcw", "fldenv", "fldenv", "frstor", "frstor")):
    FPU_ALLOWED_PER_FUNCTION[f"fpu_x87_load_eval.op{_x87_index}"] = {_x87_opcode}


def frame_flags(source: Path) -> list[str]:
    if source in (SRC / "probes" / "f2_probes_app.c", SRC / "proc" / "supervisor.c"):
        return [f"-Wframe-larger-than={APP_GATE_FRAME_LIMIT}"]
    return []


def run(cmd: list[str], **kw) -> subprocess.CompletedProcess:
    print("+", " ".join(str(c) for c in cmd), flush=True)
    return subprocess.run(cmd, check=True, **kw)


def major(cmd: list[str], pattern: str) -> int:
    out = subprocess.run(cmd, capture_output=True, text=True).stdout
    m = re.search(pattern, out)
    if not m:
        raise SystemExit(f"cannot read version from {' '.join(cmd)}")
    return int(m.group(1))


def check_toolchain() -> None:
    pins = json.loads((ROOT / "config" / "toolchain.json").read_text())
    found = {
        "clang_major": major(["clang", "--version"], r"clang version (\d+)"),
        "ld_lld_major": major(["ld.lld", "--version"], r"LLD (\d+)"),
        "nasm_major": major(["nasm", "-v"], r"NASM version (\d+)"),
    }
    for key, value in found.items():
        if pins[key] != value:
            raise SystemExit(f"toolchain mismatch: {key} is {value}, pinned {pins[key]}")


def read_version() -> dict:
    """SemVer identity (version, core, stage, number, display) from config/version.json (the single
    source; scripts/ciuki_version.py validates it)."""
    sys.dont_write_bytecode = True
    spec = importlib.util.spec_from_file_location("ciuki_version", ROOT / "scripts" / "ciuki_version.py")
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module.load()


def build_id() -> tuple[str, str, int]:
    """(human id, first 8 hex digits of the commit, dirty flag)."""
    from build_source_identity import rebuild_identity
    restored = rebuild_identity()
    if restored is not None:
        rev = restored[0][:12]
        return rev, rev[:8], 0
    try:
        rev = subprocess.run(["git", "-C", str(ROOT), "rev-parse", "--short=12", "HEAD"],
                             capture_output=True, text=True, check=True).stdout.strip()
        # Untracked sources count as dirty: the build must not look clean
        # while new files are not yet committed.
        dirty = subprocess.run(["git", "-C", str(ROOT), "status", "--porcelain", "--untracked-files=all",
                                "--", "src", "scripts", "config", "tests", "Makefile"],
                               capture_output=True, text=True, check=True).stdout.strip()
        return rev + ("-dirty" if dirty else ""), rev[:8], 1 if dirty else 0
    except subprocess.CalledProcessError:
        return "unknown", "00000000", 1


def build_number() -> int:
    """fx-aboutui: the build number users read (Windows' "build 2222"): the number of commits in the history of the
    built source. Deterministic for a source state and increasing; not derived from the hash. 0 when unknown."""
    from build_source_identity import rebuild_identity
    restored = rebuild_identity()
    if restored is not None:
        return restored[1]
    try:
        return int(subprocess.run(["git", "-C", str(ROOT), "rev-list", "--count", "HEAD"],
                                  capture_output=True, text=True, check=True).stdout.strip())
    except (subprocess.CalledProcessError, ValueError):
        return 0


FPU_SIMD_PREFIXES = ("f", "cvt", "ucomis", "comis", "sqrt", "rsqrt", "rcp", "shuf", "unpck",
                     "movap", "movup", "movhp", "movlp", "movhlp", "movlhp", "movmsk", "movnt",
                     "ldmxcsr", "stmxcsr", "emms", "movd", "movq", "maskmov", "pshuf", "clflush",
                     "sfence", "lfence", "mfence", "prefetch")
INTEGER_P_MNEMONICS = ("push", "pop", "pause", "popcnt")


def is_fpu_or_simd(mnemonic: str) -> bool:
    """Classify an AT&T mnemonic as x87/MMX/SSE. Conservative: any unknown
    'f'/'p' family or ps/pd/ss/sd suffix counts, so an omission fails the
    build instead of passing silently."""
    if mnemonic.startswith(INTEGER_P_MNEMONICS):
        return False
    if mnemonic.startswith("p") and len(mnemonic) > 2:
        return True                     # packed integer (MMX/SSE2): pxor, paddd, pand, ...
    if mnemonic.startswith(FPU_SIMD_PREFIXES):
        return True
    string_ops = {f"{op}{sz}" for op in ("lods", "stos", "movs", "cmps", "scas", "ins", "outs") for sz in "bwlq"}
    if mnemonic in string_ops:
        return False
    if mnemonic.endswith(("ps", "pd", "ss", "sd")) and len(mnemonic) > 3:
        return True                     # movss, cmpsd, addps, ... (AT&T string ops end in b/w/l/q)
    return mnemonic == "wait"


def audit_disassembly(dis: str, allowed: dict[str, set[str]]) -> list[str]:
    func = None
    bad = []
    insn = re.compile(r"^\s*[0-9a-f]+:\s+([a-z][a-z0-9]*)")
    for line in dis.splitlines():
        m = re.match(r"^[0-9a-f]+ <([^>]+)>:", line)
        if m:
            func = m.group(1)
            continue
        m = insn.match(line)
        if not m:
            continue
        mnem = m.group(1)
        if is_fpu_or_simd(mnem) and mnem not in allowed.get(func, set()):
            bad.append(f"{func}: {line.strip()}")
    return bad


def module_audit(dis: str, _allowed=None) -> list[str]:
    """fx-kmod K2: a module's code obeys the kernel's FPU/SIMD rule with the
    kernel's allowances (the code moved out of VMM.ELF unchanged)."""
    allowed = {f: FPU_ALLOWED_MNEMONICS for f in FPU_ALLOWED}
    allowed.update(FPU_ALLOWED_PER_FUNCTION)
    return audit_disassembly(dis, allowed)


def audit(elf: Path) -> None:
    dis = subprocess.run(["llvm-objdump", "-d", "--no-show-raw-insn", str(elf)],
                         capture_output=True, text=True, check=True).stdout
    allowed = {f: FPU_ALLOWED_MNEMONICS for f in FPU_ALLOWED}
    allowed.update(FPU_ALLOWED_PER_FUNCTION)
    bad = audit_disassembly(dis, allowed)
    if bad:
        raise SystemExit("FPU/SIMD audit failed:\n" + "\n".join(bad[:20]))
    print("[build-kernel] FPU/SIMD audit passed")


KERNEL_LIBC = {"memcpy", "memset", "memmove", "memcmp", "strlen", "strcmp", "strncmp", "__stack_chk_fail",
               "__stack_chk_guard", "__udivdi3", "__umoddi3", "__divdi3", "__moddi3"}


# fx-r300 round 5: the kernel names radeon2d's KMS backend (radeon2d/kms_owner.c,
# staged with the module) imports: the render3d framework, the layer's
# CiukiOS adapter and kernel platform (linuxdrm/adapter.c, kernel.c), fbdev's
# presenter, radeon2d's engine and klog/kmalloc.
KMS_OWNER_KERNEL_IMPORTS = {"render3d_init", "render3d_device_lost", "render3d_close", "render3d_close_retained",
                            "linuxdrm_ciuki_driver", "linuxdrm_ciuki_register", "linuxdrm_ciuki_unregister",
                            "linuxdrm_kernel_init", "fbdev_render3d_enter", "fbdev_render3d_leave",
                            "radeon_engine_idle", "radeon_engine_quarantine", "klog", "kmalloc", "kfree",
                            # round 7 (D19 replaced): the 3D claim parked between requests
                            # (drivers/fbdev.c, mesa-drm-port.md L.8.1)
                            "fbdev_render3d_park", "fbdev_render3d_park_screen", "fbdev_render3d_resume",
                            "fbdev_change_pending",
                            # fx-gpuhist round 26 (lead decision 2): a frame of the other 16-bit layout is
                            # converted by the CPU in the owner's copy (drm.h, adapter.h)
                            "drm_frame_conversion", "linuxdrm_ciuki_convert_frame"}


# fx-r300 round 6 (directive item 2): the one step left. Everything else the
# staged object needs is in VMM.ELF (radeon2d's kms_host.c/kms_vram.c, the
# 64 KiB register window, the ROM/config/VRAM hooks; design 14.5) and
# stage_radeon_kms dry-runs the link (imports, duplicate definitions, large
# statics, no FPU/SIMD). fx-gpuplat round 6: the kernel firmware hook (N6,
# linuxdrm/firmware_kernel.c: /System/firmware/radeon/R300_cp.bin checked
# against the folder's manifest.txt) and the default interrupt route
# (linuxdrm/irq_kernel.c) are in the kernel platform, so this switch is the
# whole link step: set it True (the lead's; then the boot-memory audit).
# fx-kmod K2 (docs/design/kernel-modules.md KM14 step 3: "stage_radeon_kms,
# which becomes the RADEON recipe, retiring RADEON_KMS_LINK"): the switch is
# retired. The staged object is always linked into RADEON.CKM
# (build_family_objects), never into VMM.ELF.
# Upstream data the module keeps in .data above the boot-statics limit
# (tests/host/test_kernel_boot_statics.py, 16 KiB): radeon_drv.c's
# MODULE_DEVICE_TABLE pciidlist (non-const upstream, 19.6 KB), read only.
RADEON_KMS_LARGE_STATICS = {"pciidlist"}
BOOT_STATICS_LIMIT = 16 * 1024


# fx-nv30 round 7: the NV30-NV4x/G7x whole module (Linux v6.1.100 nouveau,
# src/kernel/drivers/video/nv2d/nouveau61, docs/design/f7-family-nvidia-nv30.md
# section 19) behind one switch, as RADEON_KMS_LINK. stage_nouveau61 always
# compiles it, combines it against the shared layer library and dry-runs the
# link (imports, duplicate definitions, large statics, no FPU/SIMD). With the
# switch on, VMM.ELF gets the module and nv2d's platform glue
# (nouveau61_platform.c): adapter.c's weak nv2d_nv61_probe and (round 8)
# nv2d_nv61_backend then resolve; since round 10 (design 22.1) nv2d's 2D
# start of an NV30+ board binds the module once per mode (after the
# desktop's first frame, under an Automatic Skip Driver session marker),
# it stays bound until the 2D owner's stop (mode change, DOS hand-off), and
# GL clients open and close files on it behind the layer's adapter
# (CG_FAMILY_NV30: ciukigl-nv30.dll, sdk/gallium MODULE_FAMILIES; design
# 20.4-20.5). Owner decision 2026-11-25 (dev diary 2026-11-25-02):
# NV30/NV40/G7x 3D turns on only when the X.Org nouveau DDX gives accelerated
# 2D as well. fx-ddxnouveau Round 4 wires the DDX's DRM/KMS front buffer
# into this owner's presenter and packages both in NVIDIA.CKM. Its channel
# models pass accelerated 2D; board evidence remains diagnostic.
NOUVEAU61_LINK = True
# fx-nv30 round 9 (lead decision: "the nouveau 6.1.100 rows in the About
# credits come with the link switch"): what the image credits and ships
# because of NOUVEAU61_LINK, and nothing of it while the switch is off.
# NOUVEAU61_CREDITS are the About rows (group 0, System: docs/credits.md with
# Status "image" and apps/desktop/credits.inc, same order and text);
# NOUVEAU61_NOTICES the module tree's notices in /system/licenses
# (scripts/build_image.py desktop_license_payloads, the Radeon-KMS/VMWGFX
# form; third_party/linux-nouveau-6.1.100 has no syscall-note file: its one
# UAPI header, include/uapi/drm/nouveau_drm.h, carries an MIT notice).
# tests/host/test_nv30_port.py check_link_records fails when the switch and
# these records disagree, so flipping it without the rows (and the About
# goldens re-pinned) is caught.
NOUVEAU61_CREDITS = (
    ("Linux nouveau DRM (GeForce FX to 7)", "Linux v6.1.100", "MIT; GPL-2.0"),
)
# The complete DDX/private libdrm also serve the retained v3.3 provider.
# Keep these records with NVIDIA.CKM even when the optional NV61 is absent.
NOUVEAU_DDX_CREDITS = (
    ("X.Org nouveau DDX", "1.0.1", "MIT/X11"),
    ("libdrm_nouveau (GeForce FX to 7)", "2.4.110", "MIT"),
)
NOUVEAU61_NOTICES = {
    "Nouveau61-NOTICE.txt": "third_party/linux-nouveau-6.1.100/NOTICE.txt",
    "Nouveau61-COPYING.txt": "third_party/linux-nouveau-6.1.100/COPYING",
    "Nouveau61-GPL-2.txt": "third_party/linux-nouveau-6.1.100/LICENSES/preferred/GPL-2.0",
    "Nouveau61-MIT.txt": "third_party/linux-nouveau-6.1.100/LICENSES/preferred/MIT",
}
NOUVEAU_DDX_NOTICES = {
    "Nouveau-DDX-NOTICE.txt": "third_party/xf86-video-nouveau-1.0.1/NOTICE.txt",
    "Nouveau-DDX-COPYING.txt": "third_party/xf86-video-nouveau-1.0.1/COPYING",
    "Nouveau-DDX-UPSTREAM.json": "third_party/xf86-video-nouveau-1.0.1/UPSTREAM.json",
    "Nouveau-libdrm-NOTICE.txt": "third_party/libdrm-2.4.110/NOTICE.txt",
}
# The kernel names nv2d/nouveau61_platform.c imports (nv2d's adapter and
# engine, fbdev's presenter, the registry, the MMIO windows and their
# write-combining aliases, render3d and the DRM framework's close, the
# layer's kernel side outside its library: linuxdrm/adapter.c and kernel.c,
# klog) besides the layer library's seam and the kernel libc.
NOUVEAU61_OWNER_KERNEL_IMPORTS = {
    'display_monitor_acpi_panel_edid', 'power_source_lid', 'power_source_snapshot',
    "crit_begin", "crit_end", "crit_label", "display_driver_owner", "drm_close_excluded", "fbdev_render3d_enter",
    "fbdev_render3d_leave", "klog", "linuxdrm_ciuki_driver", "linuxdrm_ciuki_present_view",
    "linuxdrm_ciuki_present_view_end", "linuxdrm_ciuki_register", "linuxdrm_ciuki_unregister",
    "drm_frame_conversion", "drm_convert_copy",   # fx-gpuhist round 26: the converted copy (drm.h)
    "linuxdrm_kernel_init", "linuxdrm_kernel_owner_hooks", "mtrr_framebuffer_extend", "nv2d_3d_port",
    "nv2d_architecture", "nv2d_mesa_heap_release", "nv2d_mesa_restart", "nv2d_mesa_unlend", "nv2d_mesa_view",
    "nv2d_nv61_heap", "nv2d_nv61_lend", "nv2d_tail_bytes", "pci_bar_bytes", "pci_count", "pci_get", "registry_activate",
    "registry_claim", "registry_get", "registry_quarantine", "registry_quiesce", "registry_release",
    "render3d_close", "render3d_close_retained", "render3d_device_lost", "render3d_init",
    "vmm_alias_write_combined", "vmm_cache_alias_ok", "vmm_replace_mmio", "vmm_reserve_mmio", "vmm_revoke_mmio",
    # fx-nv30 round 10 (design 22.1): the bind once per mode after the
    # desktop's first frame (the shared worker render3d_probe_worker.h: a
    # kernel task, its wait and fbdev's mode pin) under the Automatic Skip
    # Driver session marker (attempt.c, a bounded background VFS request).
    "display_attempt_session", "fbdev_get", "fbdev_render3d_prepare", "fbdev_render3d_prepared",
    "fs_request_enter", "fs_request_leave", "kwait_init", "kwait_wait_until", "kwait_wake_all",
    "task_create_kernel", "task_reap", "task_sleep_ms", "task_start", "task_yield",
    # fx-kmod K2: the module reads the running task through task_current (KM4:
    # no mutable data export) and returns its MMIO windows (vmm_release_mmio).
    "task_current", "vmm_release_mmio", "kmalloc", "kfree", "pmm_alloc_normal_run", "pmm_free", "pmm_free_owned",
    "ledger_move", "fbdev_accel_scanout",
    "nouveau_ddx_start", "nouveau_ddx_destroy", "nouveau_ddx_sync",
    "nouveau_ddx_fill", "nouveau_ddx_copy", "nouveau_ddx_drm_ops",
    "nouveau_ddx_cursor_capable", "nouveau_ddx_cursor_image", "nouveau_ddx_cursor_move", "nouveau_ddx_cursor_show",
    # fx-hlaccel (merged in upd13d): the resident GDI/DirectDraw primary on the NV30/NV40 owner reserves and
    # publishes DDX rows (nv2d/ddx/nouveau_port.c) and drains framebuffer writes before a flip (fbdev.c).
    "nouveau_ddx_reserve_rows", "nouveau_ddx_resident_rows", "nouveau_ddx_surface", "framebuffer_write_drain",
    # fx-nvops round A6 (nv30 design section 33): Stand by, retained -- LeaveVT/EnterVT
    # (nv2d/ddx/nouveau_port.c) and the render3d service reservation around
    # the driver's half of the cycle (core/render3d_transport.c).
    "nouveau_ddx_leave", "nouveau_ddx_enter", "w32_render3d_locked"}
# Upstream data the module keeps in .data/.bss at or above the boot-statics
# limit (tests/host/test_kernel_boot_statics.py): none so far.
NOUVEAU61_LARGE_STATICS = set()


def stage_nouveau61(obj_dir: Path, library=None, kernel_objects=None, jobs: int = 1) -> dict:
    """fx-nv30 round 7: the staged kernel object of the NV30-NV4x/G7x whole
    module. The module's units (nv2d/nouveau61/build.py: nvkm, nvif, the
    nouveau DRM units with the listed changes, the glue) are compiled with
    the kernel CFLAGS and the recipe's flags, combined by
    scripts/linuxdrm_combine.py combine_module against the shared layer's
    library (only nv61_* stays global), and linked with nv2d's platform glue
    (nouveau61_platform.c) into one relocatable object. With
    library=(path, renamed names) and the kernel's other objects (main()),
    its imports are checked against them and it may define nothing they
    define; without (tests/host/test_nv30_port.py) the layer is compiled
    here and linked in. jobs > 1 compiles the module's units in parallel
    (the host test; the kernel build keeps one compiler at a time)."""
    obj_dir.mkdir(parents=True, exist_ok=True)
    layer = runpy.run_path(str(SRC / "drivers/video/linuxdrm/build.py"))
    recipe = runpy.run_path(str(SRC / "drivers/video/nv2d/nouveau61/build.py"))
    combine = runpy.run_path(str(ROOT / "scripts/linuxdrm_combine.py"))

    def sh(cmd):
        return run([str(c) for c in cmd])

    def nm(path, *flags):
        return subprocess.check_output(["llvm-nm", *flags, str(path)], text=True).splitlines()

    lobjs = []
    if library is None:
        for c in layer["sources"]():
            o = obj_dir / ("ldrm_" + layer["unit_name"](c) + ".o")
            sh(["clang", *CFLAGS, *layer["flags"](c), *layer["includes"](), "-c", c, "-o", o])
            lobjs.append(o)
        lib = obj_dir / "linuxdrm.o"
        combine["combine_library"](lambda cmd: sh(cmd), lobjs, lib, layer["SEAM"])
        names = combine["library_symbols"](lib)
    else:
        lib, names = library
        names = list(names)
    objects = [obj_dir / ("nouveau61_" + recipe["unit_name"](c) + ".o") for c in recipe["sources"]()]
    commands = [["clang", *CFLAGS, *recipe["flags"](c), *recipe["includes"](), "-c", c, "-o", o]
                for c, o in zip(recipe["sources"](), objects)]
    if jobs > 1:
        from concurrent.futures import ThreadPoolExecutor
        with ThreadPoolExecutor(jobs) as pool:
            list(pool.map(sh, commands))
    else:
        for cmd in commands:
            sh(cmd)
    module = recipe["combine"](lambda cmd: sh(cmd), objects, obj_dir / "nouveau61.o", names)
    # nv2d's platform glue, an ordinary kernel file (a source list of the
    # build graph: tests/host/test_display_driver_model.py reads it here).
    owner_sources = [SRC / "drivers/video/nv2d" / name for name in ("nouveau61_platform.c",)]
    owner = obj_dir / "nv2d_nouveau61_platform.o"
    sh(["clang", *CFLAGS, "-I", SRC / "include", "-c", *owner_sources, "-o", owner])
    staged = obj_dir / "nouveau61_staged.o"
    sh(["ld.lld", "-m", "elf_i386", "-r", "-o", staged, *([lib] if library is None else []), module, owner])
    namespaced = {combine["NAMESPACE"] + n for n in names}
    undefined = {line.split()[-1] for line in nm(staged, "-u")}
    leftover = undefined - KERNEL_LIBC - NOUVEAU61_OWNER_KERNEL_IMPORTS - namespaced
    leftover -= {n for n in leftover if n.startswith("linuxdrm_") and not n.startswith("linuxdrm__")}
    if leftover:
        raise SystemExit(f"nouveau61 staged object: undefined {sorted(leftover)}")
    exported = sorted(line.split()[-1] for line in nm(staged, "-g", "--defined-only"))
    if library is not None:
        foreign = [n for n in exported if not n.startswith(("nv61_", "nv2d_nv61_"))]
        if foreign:
            raise SystemExit(f"nouveau61 staged object: exports beyond nv61_*/nv2d_nv61_* {foreign[:12]}")
    if kernel_objects is not None:
        defined, strong = set(), set()
        for o in kernel_objects:
            for line in nm(o, "-g", "--defined-only"):
                f = line.split()
                defined.add(f[-1])
                if len(f) == 3 and f[1] not in "wWvV":
                    strong.add(f[-1])
        missing = sorted(undefined - defined - KERNEL_LIBC)
        if missing:
            raise SystemExit(f"nouveau61 staged object: not defined by the kernel objects {missing[:12]}")
        clash = sorted({line.split()[-1] for line in nm(staged, "-g", "--defined-only")
                        if line.split()[1] not in "wWvV"} & strong)
        if clash:
            raise SystemExit(f"nouveau61 staged object: defined twice with the kernel objects {clash[:12]}")
    large = []
    for line in subprocess.check_output(["llvm-nm", "-S", "--defined-only", str(staged)], text=True).splitlines():
        f = line.split()
        if len(f) == 4 and f[2] in "bBdD" and int(f[1], 16) >= BOOT_STATICS_LIMIT:
            large.append((f[3], int(f[1], 16)))
    unexpected = sorted(n for n, _ in large if n not in NOUVEAU61_LARGE_STATICS and
                        n[len(combine["NAMESPACE"]):] not in NOUVEAU61_LARGE_STATICS)
    if library is not None and unexpected:
        raise SystemExit(f"nouveau61 staged object: static objects of {BOOT_STATICS_LIMIT} bytes or more {unexpected}")
    sizes = subprocess.check_output(["llvm-size", str(staged)], text=True).splitlines()[-1].split()[:3]
    dis = subprocess.run(["llvm-objdump", "-d", "--no-show-raw-insn", str(staged)],
                         capture_output=True, text=True, check=True).stdout
    bad = audit_disassembly(dis, {})
    if bad:
        raise SystemExit("nouveau61 staged object: FPU/SIMD instructions:\n" + "\n".join(bad[:20]))
    print(f"[build-kernel] staged {staged.relative_to(ROOT) if staged.is_relative_to(ROOT) else staged}: "
          f"{'layer ' + str(len(lobjs)) + ' units + ' if library is None else 'against the shared layer library, '}"
          f"nouveau61 {len(objects)} units + nv2d platform glue, no FPU/SIMD, text/data/bss {'/'.join(sizes)}, "
          f"large statics {sorted(large)}, "
          f"{'linked into NVIDIA.CKM' if NOUVEAU61_LINK else 'not linked (NOUVEAU61_LINK)'} (fx-kmod K2: never into VMM.ELF)")
    return {"layer_objects": lobjs, "library": names, "objects": objects, "module": module, "owner": owner,
            "staged": staged, "undefined": undefined, "exported": exported, "sizes": [int(x) for x in sizes],
            "large": large, "unexpected_large": unexpected}


def stage_radeon_kms(obj_dir: Path, library=None, kernel_objects=None) -> dict:
    """fx-r300 rounds 4-5: the staged kernel object of the R300/R4xx whole
    module (docs/design/f7-family-radeon-r300.md sections 12.7 and 13.7).
    The radeon KMS units (src/kernel/drivers/video/radeon_kms/build.py) are
    compiled with the kernel CFLAGS and combined by
    scripts/linuxdrm_combine.py combine_module against the shared Linux
    v6.1.100 DRM layer's library (its names in the linuxdrm__ namespace; the
    excluded and not-admitted symbols bound to the module's two traps), then
    linked with the radeon2d handover owner (owner.c) and radeon2d's render3d
    backend (radeon2d/kms_owner.c, round 5) into one relocatable object.

    Round 5: main() passes library=(path, renamed names) of the layer object
    it builds once for every whole module (fx-svga round 4) and the kernel's
    other objects; the staged object then leaves undefined only the layer's
    names, the kernel libc and KMS_OWNER_KERNEL_IMPORTS, each checked against
    those objects. Without a library (tests/host/test_radeon_kms.py's kernel
    tier) the layer is compiled here and linked in, as in round 4. It is
    staged, not linked into VMM.ELF: the kernel platform's firmware hook (N6)
    and radeon2d's call of radeon_kms_backend_configure are not there yet
    (design 13.7)."""
    obj_dir.mkdir(parents=True, exist_ok=True)
    layer = runpy.run_path(str(SRC / "drivers/video/linuxdrm/build.py"))
    recipe = runpy.run_path(str(SRC / "drivers/video/radeon_kms/build.py"))
    combine = runpy.run_path(str(ROOT / "scripts/linuxdrm_combine.py"))
    port = SRC / "drivers/video/radeon_kms"

    def sh(cmd):
        return run([str(c) for c in cmd])

    def nm(path, *flags):
        return subprocess.check_output(["llvm-nm", *flags, str(path)], text=True).splitlines()

    lobjs = []
    if library is None:
        for c in layer["sources"]():
            o = obj_dir / ("ldrm_" + layer["unit_name"](c) + ".o")
            sh(["clang", *CFLAGS, *layer["flags"](c), *layer["includes"](), "-c", c, "-o", o])
            lobjs.append(o)
        lib = obj_dir / "linuxdrm.o"
        combine["combine_library"](lambda cmd: sh(cmd), lobjs, lib, layer["SEAM"])
        names = combine["library_symbols"](lib)
    else:
        lib, names = library
        names = list(names)
    gen = recipe["generate"](obj_dir / "radeon_kms_gen")
    objects = []
    for c in recipe["sources"]():
        upstream = c.parent != port or c.name in recipe["GLUE_WITH_UPSTREAM"]
        flags = [*recipe["base_flags"](), *(recipe["flags"]() if upstream else ["-Wno-missing-field-initializers"]),
                 *recipe["unit_defines"](c)]
        o = obj_dir / ("radeon_kms_" + c.stem + ".o")
        sh(["clang", *CFLAGS, *flags, *recipe["includes"](gen), "-I", port, "-c", c, "-o", o])
        objects.append(o)
    # Round 6: the handover owner and radeon2d's render3d backend as source
    # lists of the build graph (tests/host/test_display_driver_model.py
    # reads every drivers/video source from this script and the recipes).
    owner_sources = [SRC / "drivers/video/radeon_kms" / name for name in ("owner.c",)]
    backend_sources = [SRC / "drivers/video/radeon2d" / name for name in ("kms_owner.c",)]
    owner = obj_dir / "radeon_kms_owner.o"
    sh(["clang", *CFLAGS, *recipe["owner_includes"](), "-c", *owner_sources, "-o", owner])
    # fx-r300 continuation 18 (f7-family-radeon-r300.md 21.29): the module
    # as the display's KMS provider (the ATI KMS DDX's owner), beside the
    # guest owner; the same glue rules and includes.
    provider_sources = [SRC / "drivers/video/radeon_kms" / name for name in ("provider.c",)]
    provider = obj_dir / "radeon_kms_provider.o"
    sh(["clang", *CFLAGS, *recipe["owner_includes"](), "-c", *provider_sources, "-o", provider])
    # Round 5: radeon2d's render3d backend, an ordinary kernel file.
    backend = obj_dir / "radeon2d_kms_owner.o"
    sh(["clang", *CFLAGS, "-I", SRC / "include", *recipe["owner_includes"](), "-c", *backend_sources, "-o", backend])
    whole = obj_dir / "radeon_kms_units.o"   # combine_module uses <output>.whole.o itself
    sh(["ld.lld", "-m", "elf_i386", "-r", "-o", whole, *objects])
    undefined = {line.split()[-1] for line in nm(whole, "-u")}
    classes = recipe["classify"](undefined, names)
    traps = recipe["trap_symbols"](undefined, names)
    linker = ("ld.lld", "-m", "elf_i386", *(f"--defsym={s}={t}" for s, t in sorted(traps.items())))
    module = combine["combine_module"](lambda cmd: sh(cmd), objects, obj_dir / "radeon_kms.o", recipe["EXPORTS"],
                                       names, linker)
    staged = obj_dir / "radeon_kms_staged.o"
    sh(["ld.lld", "-m", "elf_i386", "-r", "-o", staged, *([lib] if library is None else []), module, owner, provider,
        backend])
    namespaced = {combine["NAMESPACE"] + n for n in names}
    leftover = {line.split()[-1] for line in nm(staged, "-u")} - KERNEL_LIBC - KMS_OWNER_KERNEL_IMPORTS
    leftover -= namespaced | {n for n in leftover if n.startswith("linuxdrm_") and not n.startswith("linuxdrm__")}
    if leftover:
        raise SystemExit(f"radeon_kms staged object: undefined {sorted(leftover)}")
    if kernel_objects is not None:
        # Every import the staged object keeps is defined by the kernel's
        # objects (the layer library among them): a dry run of the link.
        defined, strong = set(), set()
        for o in kernel_objects:
            for line in nm(o, "-g", "--defined-only"):
                f = line.split()
                defined.add(f[-1])
                if len(f) == 3 and f[1] not in "wWvV":
                    strong.add(f[-1])
        missing = sorted({line.split()[-1] for line in nm(staged, "-u")} - defined - KERNEL_LIBC)
        if missing:
            raise SystemExit(f"radeon_kms staged object: not defined by the kernel objects {missing[:12]}")
        # Round 6: and it defines nothing the kernel defines (the link would
        # fail on a duplicate; weak references of radeon2d resolve to it).
        clash = sorted({line.split()[-1] for line in nm(staged, "-g", "--defined-only")
                        if line.split()[1] not in "wWvV"} & strong)
        if clash:
            raise SystemExit(f"radeon_kms staged object: defined twice with the kernel objects {clash[:12]}")
    # Round 6: no data/bss object at or above the boot-statics limit but the
    # listed upstream ones.
    large = []
    for line in subprocess.check_output(["llvm-nm", "-S", "--defined-only", str(staged)], text=True).splitlines():
        f = line.split()
        if len(f) == 4 and f[2] in "bBdD" and int(f[1], 16) >= BOOT_STATICS_LIMIT:
            large.append((f[3], int(f[1], 16)))
    unexpected = sorted(n for n, _ in large if n not in RADEON_KMS_LARGE_STATICS)
    if unexpected:
        raise SystemExit(f"radeon_kms staged object: static objects of {BOOT_STATICS_LIMIT} bytes or more {unexpected}")
    sizes = subprocess.check_output(["llvm-size", str(staged)], text=True).splitlines()[-1].split()[:3]
    dis = subprocess.run(["llvm-objdump", "-d", "--no-show-raw-insn", str(staged)],
                         capture_output=True, text=True, check=True).stdout
    bad = audit_disassembly(dis, {})
    if bad:
        raise SystemExit("radeon_kms staged object: FPU/SIMD instructions:\n" + "\n".join(bad[:20]))
    exported = sorted(line.split()[-1] for line in nm(staged, "-g", "--defined-only"))
    print(f"[build-kernel] staged {staged.relative_to(ROOT) if staged.is_relative_to(ROOT) else staged}: "
          f"{'layer ' + str(len(lobjs)) + ' units + ' if library is None else 'against the shared layer library, '}"
          f"radeon {len(objects)} units + owner + radeon2d backend, {len(traps)} trap bindings, no FPU/SIMD, "
          f"text/data/bss {'/'.join(sizes)}, large statics {sorted(large)}, "
          f"linked into RADEON.CKM (fx-kmod K2), not into VMM.ELF")
    return {"layer_objects": lobjs, "library": names, "objects": objects, "owner": owner, "backend": backend,
            "whole": whole, "undefined": undefined, "classes": classes, "traps": traps, "module": module,
            "staged": staged, "exported": exported, "sizes": [int(x) for x in sizes], "large": large}


# fx-i915 round 5 (directive: "the kernel link of the module behind one
# switch, as fx-r300 did"): the Linux v6.1.100 i915 module for Intel
# gen2/gen3 (drivers/video/intel2d/i915) and its platform glue, the intel2d
# owner's render3d backend (drivers/video/intel2d/i915_platform.c), are one
# staged object (stage_i915), carried by INTEL.CKM when this is True (KM14).
# False leaves the module and the backend out: intel2d/driver.c reaches
# them through weak references only (render3d_intel_i915_backend,
# intel_i915_probe), so both Intel families stay software (gen2/gen3 3D
# not admitted) and the 2D owner is unchanged. Every check of the stage
# (imports defined by the kernel objects, nothing defined twice, no large
# statics, no FPU/SIMD) runs either way.
I915_LINK = True
# What the staged object imports besides the layer's names and the kernel
# libc: the intel2d owner's module-local lease services (driver.c,
# intel2d/i915_platform.h), the kernel's fbdev presenter section, render3d
# framework, the layer's CiukiOS adapter and kernel platform
# (linuxdrm/adapter.c, kernel.c), the PMM count and klog.
I915_KERNEL_IMPORTS = {"intel2d_i915_view", "intel2d_i915_mmio_ok", "intel2d_i915_mmio_read",
                       "intel2d_i915_mmio_write", "intel2d_i915_pte_read", "intel2d_i915_pte_write",
                       "intel2d_i915_config_read", "intel2d_i915_config_write", "intel2d_i915_ifp_write",
                       "intel2d_i915_clflush", "intel2d_i915_wbinvd", "intel2d_i915_live", "intel2d_i915_handover",
                       "intel2d_i915_takeback", "intel2d_i915_quarantine", "fbdev_render3d_enter",
                       "fbdev_render3d_leave", "render3d_init", "render3d_device_lost", "linuxdrm_ciuki_driver",
                       "linuxdrm_ciuki_register", "linuxdrm_ciuki_unregister", "linuxdrm_kernel_init",
                       "pmm_total_usable", "klog", "task_create_kernel", "task_start", "task_reap",
                       "fbdev_render3d_prepare", "fbdev_render3d_prepared", "fbdev_render3d_mode_refused",
                       # fx-i915 round 8: the present's view of the window
                       # (driver.c) and the client mappings' hooks
                       # (linuxdrm/kernel.c linuxdrm_kernel_owner_hooks).
                       "intel2d_i915_aperture_map", "intel2d_i915_aperture_unmap",
                       # fx-i915 round 10: the scanout lease's bound (the
                       # GTT's entry count, driver.c).
                       "intel2d_i915_pte_count",
                       "intel2d_i915_display_lease", "intel2d_i915_firmware_ports", "intel2d_i915_port_read",
                       "intel2d_i915_port_write", "intel2d_i915_revoke", "fbdev_accel_exclusive",
                       "fbdev_get", "fbdev_kms_begin", "fbdev_kms_publish", "fbdev_kms_withdraw", "fbdev_kms_end",
                       "display_kms_register", "display_kms_unregister", "display_kms_changed",
                       "biosvm_video_prepare", "biosvm_video_rom", "biosvm_video_switch", "display_attempt_session",
                       "w32_render3d_locked", "w32_render3d_try_locked",
                       # fx-intelops: upstream GPU error notifications use
                       # the existing kernel diagnostic recorder.
                       "hangdiag_event", "linuxdrm_kernel_platform", "linuxdrm_native_init",
                       "linuxdrm_native_fini", "linuxdrm_native_ops", "linuxdrm_native_context",
                       "linuxdrm_native_kernel_mapper", "linuxdrm_native_kernel_call",
                       # fx-intelops round 2 addendum: the owner's stop with a
                       # render client (the take-back without the restart,
                       # the client's close and the admission's).
                       "intel2d_i915_release", "drm_close_excluded", "render3d_close", "render3d_close_retained",
                       # fx-intelops round 4: the provider's X server
                       # (intel2d/i915_uxa.inc): the server's DPMS, the
                       # services' memory, clock and log.
                       "xddx_dpms", "kmalloc", "kfree", "kvsnprintf",
                       "ktime_ticks", "task_sleep_ms",
                       # and the X server's DRM file (linuxdrm/native_ddx.c).
                       "linuxdrm_native_layer_file"}
# fx-intelops round 4: names the staged object imports from another object
# of INTEL.CKM, the UXA composition (build_family_objects "intel_uxa",
# intelddx/uxa_build.py EXPORTS); they resolve in the module link, never
# from the kernel.
I915_MODULE_IMPORTS = {"intel_uxa_start", "intel_uxa_fill", "intel_uxa_copy", "intel_uxa_sync", "intel_uxa_leave",
                       "intel_uxa_enter", "intel_uxa_surface", "intel_uxa_destroy", "intel_uxa_retire", "intel_uxa_drm_file",
                       "intel_uxa_fault", "intel_uxa_present",
                       # fx-intelops round 9: CloseScreen's readiness check.
                       "intel_uxa_destroy_ready"}
# Names the stage defines for the family module, besides i915_port_*.
I915_EXPORTS = {"render3d_intel_i915_backend", "intel_i915_probe", "intel_i915_stats",
                "intel_i915_bind", "intel_i915_shutdown", "intel_i915_desktop_presented", "intel_i915_ddx_services",
                "intel_i915_ddx_call", "intel_i915_owner_stop",
                # fx-intelops round 11 (review r4 finding 3): the provider's
                # unbind_ready (fbdev display_ops_stop's last gate).
                "intel_i915_unbind_ready"}


def stage_i915(obj_dir: Path, library, kernel_objects=None, pool_map=map) -> dict:
    """fx-i915 round 5: the staged kernel object of the Intel gen2/gen3 i915
    module (docs/design/f7-family-intel-gen2-gen3.md section 16.5), as
    stage_radeon_kms: the module's units (drivers/video/intel2d/i915/
    build.py: 58 upstream units and the glue) compiled with the kernel
    CFLAGS and the recipe's flags, combined by scripts/linuxdrm_combine.py
    combine_module against the shared layer library (library = (path,
    renamed names) of the object main() builds once; only i915_port_* stays
    global), and linked with the platform glue (i915_platform.c, an
    ordinary kernel file) into one relocatable object. Checked: the staged
    object leaves undefined only the layer's names, the seam linuxdrm_*,
    the kernel libc and I915_KERNEL_IMPORTS, each defined by
    kernel_objects (a dry run of the link); it defines nothing the kernel
    objects define (strong); exports only i915_port_* and I915_EXPORTS; no
    data/bss object at or above the boot-statics limit; no FPU/SIMD
    instruction. KM14 places it in INTEL.CKM when I915_LINK is True.
    pool_map: how the units are compiled (tests/host/test_i915_port.py
    passes a thread pool's map)."""
    obj_dir.mkdir(parents=True, exist_ok=True)
    recipe = runpy.run_path(str(SRC / "drivers/video/intel2d/i915/build.py"))
    combine = runpy.run_path(str(ROOT / "scripts/linuxdrm_combine.py"))

    def sh(cmd):
        return run([str(c) for c in cmd])

    def nm(path, *flags):
        return subprocess.check_output(["llvm-nm", *flags, str(path)], text=True).splitlines()

    lib, names = library
    names = list(names)
    def compile_unit(c):
        o = obj_dir / ("i915_port_" + recipe["unit_name"](c) + ".o")
        sh(["clang", *CFLAGS, *recipe["flags"](c), *recipe["includes"](), "-c", c, "-o", o])
        return o
    objects = list(pool_map(compile_unit, recipe["sources"]()))
    module = recipe["combine"](lambda cmd: sh(cmd), objects, obj_dir / "i915_port.o", names)
    # The platform glue as a source list of the build graph
    # (tests/host/test_display_driver_model.py reads every drivers/video
    # source from this script and the recipes).
    platform_sources = [SRC / "drivers/video/intel2d" / name for name in ("i915_platform.c",)]
    platform = obj_dir / "intel2d_i915_platform.o"
    sh(["clang", *CFLAGS, *frame_flags(platform_sources[0]), "-I", SRC / "include", "-c", *platform_sources,
        "-o", platform])
    staged = obj_dir / "i915_staged.o"
    sh(["ld.lld", "-m", "elf_i386", "-r", "-o", staged, module, platform])
    namespaced = {combine["NAMESPACE"] + n for n in names}
    undefined = {line.split()[-1] for line in nm(staged, "-u")}
    leftover = undefined - KERNEL_LIBC - I915_KERNEL_IMPORTS - I915_MODULE_IMPORTS - namespaced
    leftover -= {n for n in leftover if n.startswith("linuxdrm_") and not n.startswith("linuxdrm__")}
    if leftover:
        raise SystemExit(f"i915 staged object: undefined {sorted(leftover)}")
    exported = sorted(line.split()[-1] for line in nm(staged, "-g", "--defined-only"))
    unexpected = [n for n in exported if not n.startswith("i915_port_") and n not in I915_EXPORTS]
    if unexpected or not I915_EXPORTS <= set(exported):
        raise SystemExit(f"i915 staged object: exports {unexpected or sorted(I915_EXPORTS - set(exported))}")
    if kernel_objects is not None:
        defined, strong = set(), set()
        for o in kernel_objects:
            for line in nm(o, "-g", "--defined-only"):
                f = line.split()
                defined.add(f[-1])
                if len(f) == 3 and f[1] not in "wWvV":
                    strong.add(f[-1])
        missing = sorted(undefined - defined - KERNEL_LIBC - I915_MODULE_IMPORTS)
        if missing:
            raise SystemExit(f"i915 staged object: not defined by the kernel objects {missing[:12]}")
        clash = sorted({line.split()[-1] for line in nm(staged, "-g", "--defined-only")
                        if line.split()[1] not in "wWvV"} & strong)
        if clash:
            raise SystemExit(f"i915 staged object: defined twice with the kernel objects {clash[:12]}")
    large = []
    for line in subprocess.check_output(["llvm-nm", "-S", "--defined-only", str(staged)], text=True).splitlines():
        f = line.split()
        if len(f) == 4 and f[2] in "bBdD" and int(f[1], 16) >= 16 * 1024:
            large.append((f[3], int(f[1], 16)))
    if large:
        raise SystemExit(f"i915 staged object: static objects of 16384 bytes or more {sorted(large)}")
    sizes = subprocess.check_output(["llvm-size", str(staged)], text=True).splitlines()[-1].split()[:3]
    dis = subprocess.run(["llvm-objdump", "-d", "--no-show-raw-insn", str(staged)],
                         capture_output=True, text=True, check=True).stdout
    bad = audit_disassembly(dis, {})
    if bad:
        raise SystemExit("i915 staged object: FPU/SIMD instructions:\n" + "\n".join(bad[:20]))
    print(f"[build-kernel] staged {staged.relative_to(ROOT) if staged.is_relative_to(ROOT) else staged}: "
          f"i915 {len(objects)} units against the shared layer library + intel2d platform, "
          f"text/data/bss {'/'.join(sizes)}, no FPU/SIMD, "
          f"{'linked into INTEL.CKM' if I915_LINK else 'not linked (I915_LINK)'} (fx-kmod K2: never into VMM.ELF)")
    return {"objects": objects, "module": module, "platform": platform, "staged": staged, "undefined": undefined,
            "exported": exported, "sizes": [int(x) for x in sizes]}


# fx-chromeh6 part 2: the VIA Chrome9 HD (VX900, PCI 1106:7122) whole module
# (rxrbln/via-chrome9 f27a5925, src/kernel/drivers/video/unichrome/chrome9,
# docs/validation/fx-chromeh6.md "Part 2"). stage_chrome9 always compiles its
# units with the kernel CFLAGS, combines them against the shared layer
# library and dry-runs the link (exports, imports, large statics, no
# FPU/SIMD). CHROME9_LINK says whether UNICHROM.CKM carries the object.
# Part 3 (lead decision D4, directive Part 3 item 1): on, with its kernel
# owner unichrome/chrome9_owner.c (UNICHROM.CKM's second provider, PCI
# 1106:7122) calling chrome9_port_create with the kernel's accessors, lease
# and the layer's kernel platform; the module's imports are then resolved
# against the export table at the module stage (kmod_build.py).
CHROME9_LINK = True
# Upstream data the module keeps in .data/.bss at or above the boot-statics
# limit (tests/host/test_kernel_boot_statics.py): none so far.
CHROME9_LARGE_STATICS = set()


def stage_chrome9(obj_dir: Path, library) -> dict:
    """fx-chromeh6 part 2: the module object of the Chrome9 port
    (unichrome/chrome9/build.py: the twelve upstream units, four of them
    patched copies, the verified Linux helper units, glue.c and the seam
    device.c), compiled with the kernel CFLAGS and the recipe's flags and
    combined by scripts/linuxdrm_combine.py combine_module against the
    shared layer's library=(path, renamed names): only chrome9_port_* stays
    global, and it imports only the layer's renamed names, the layer's seam
    (linuxdrm_*) and the kernel libc. tests/host/test_chrome9_port.py runs
    the same recipe on the host model."""
    obj_dir.mkdir(parents=True, exist_ok=True)
    recipe = runpy.run_path(str(SRC / "drivers/video/unichrome/chrome9/build.py"))
    combine = runpy.run_path(str(ROOT / "scripts/linuxdrm_combine.py"))

    def sh(cmd):
        return run([str(c) for c in cmd])

    def nm(path, *flags):
        return subprocess.check_output(["llvm-nm", *flags, str(path)], text=True).splitlines()

    lib, names = library
    objects = []
    for c in recipe["sources"]():
        o = obj_dir / ("chrome9_" + recipe["unit_name"](c) + ".o")
        sh(["clang", *CFLAGS, *recipe["flags"](c), *recipe["includes"](), "-c", c, "-o", o])
        objects.append(o)
    module = recipe["combine"](sh, objects, obj_dir / "chrome9_port.o", list(names))
    namespaced = {combine["NAMESPACE"] + n for n in names}
    undefined = {line.split()[-1] for line in nm(module, "-u")}
    leftover = undefined - KERNEL_LIBC - namespaced
    leftover -= {n for n in leftover if n.startswith("linuxdrm_") and not n.startswith("linuxdrm__")}
    if leftover:
        raise SystemExit(f"chrome9 module object: undefined {sorted(leftover)}")
    exported = sorted(line.split()[-1] for line in nm(module, "-g", "--defined-only"))
    foreign = [n for n in exported if not n.startswith("chrome9_port_")]
    if not exported or foreign:
        raise SystemExit(f"chrome9 module object: exports beyond chrome9_port_* {foreign[:12]}")
    large = []
    for line in nm(module, "-S", "--defined-only"):
        f = line.split()
        if len(f) == 4 and f[2] in "bBdD" and int(f[1], 16) >= BOOT_STATICS_LIMIT:
            large.append((f[3], int(f[1], 16)))
    unexpected = sorted(n for n, _ in large if n not in CHROME9_LARGE_STATICS)
    if unexpected:
        raise SystemExit(f"chrome9 module object: static objects of {BOOT_STATICS_LIMIT} bytes or more {unexpected}")
    sizes = subprocess.check_output(["llvm-size", str(module)], text=True).splitlines()[-1].split()[:3]
    dis = subprocess.run(["llvm-objdump", "-d", "--no-show-raw-insn", str(module)],
                         capture_output=True, text=True, check=True).stdout
    bad = audit_disassembly(dis, {})
    if bad:
        raise SystemExit("chrome9 module object: FPU/SIMD instructions:\n" + "\n".join(bad[:20]))
    print(f"[build-kernel] staged {module.relative_to(ROOT) if module.is_relative_to(ROOT) else module}: "
          f"chrome9 {len(objects)} units against the shared layer library, exports {len(exported)} chrome9_port_*, "
          f"text/data/bss {'/'.join(sizes)}, no FPU/SIMD, "
          f"{'linked into UNICHROM.CKM with its owner chrome9_owner.c' if CHROME9_LINK else 'not linked (CHROME9_LINK)'} "
          f"(fx-kmod K2: never into VMM.ELF)")
    return {"objects": objects, "module": module, "undefined": undefined, "exported": exported,
            "sizes": [int(x) for x in sizes], "large": large}


# fx-kmod K1 (docs/design/kernel-modules.md KM14): loadable kernel driver modules.
# Each module is an ld -r link of its family's objects, checked and packaged by
# scripts/kmod_build.py into build/f0/modules/<NAME>.CKM (and <NAME>.dbg), and
# described by the manifest compiled into VMM.ELF (.kmod_manifest, KM7). The
# module sources are NOT compiled into the kernel: the kernel loop skips them.
# drivers/video/cirrus/module.c is the descriptor (CKM_MODULE, CKM_PROVIDER,
# CKM_PCI_IDS) of the display lane.
# fx-xddxinteg round 4 (KM1: "the 2D driver, DDX port, ... one module per
# family"): a module's "recipes" are DDX port recipes (drivers/video/<family>/
# build.py, the xddx combine) whose combined object joins the module instead
# of VMM.ELF; CIRRUS.CKM is the X.Org Cirrus DDX: its port object, its glue
# ddx.c, the provider driver.c and the descriptor module.c.
# fx-kmod K2 (directive "Implementation K2"; contract section 5 K2 and KM1):
# every graphics family is a module. "sources" are the family's kernel C files
# (module.c is its descriptor, compiled after the export table exists),
# "recipes" its DDX port (a native port imports the kernel's one X server,
# a firmware-profile port links its own server view), "prebuilt" the
# family's combined DRI1/Linux objects and staged whole modules, built by
# build_family_objects() before the module stage (keys of its result).
# The order is the manifest's module order (reproducible bytes); the display
# nomination order is registry.c's stub table.
MODULES = [
    {"name": "CIRRUS.CKM", "class": "display",
     "sources": ["drivers/video/cirrus/driver.c", "drivers/video/cirrus/ddx.c", "drivers/video/cirrus/module.c"],
     "recipes": ["drivers/video/cirrus/build.py"]},
    {"name": "TRIDENT.CKM", "class": "display",
     "sources": ["drivers/video/trident/ddx.c", "drivers/video/trident/driver.c", "drivers/video/trident/module.c",
                 "drivers/video/historical/trident_verify.c", "drivers/video/historical/trident_submit.c",
                 "drivers/video/historical/trident_xp_verify.c", "drivers/video/historical/trident_xp_dma.c",
                 "drivers/video/historical/trident_layout.c", "drivers/video/historical/trident_3d_owner.c",
                 "drivers/video/trident/dri_session.c", "drivers/video/trident/trident_3d_drm.c"],
     "recipes": ["drivers/video/trident/build.py"],
     "prebuilt": ["historical_trident"]},
    {"name": "CHIPSHQV.CKM", "class": "display",
     "sources": ["drivers/video/chipshiqv/hiqv_engine.c", "drivers/video/chipshiqv/chipshiqv.c", "drivers/video/chipshiqv/module.c"]},
    {"name": "NEOMAGIC.CKM", "class": "display",
     "sources": ["drivers/video/neomagic/driver.c", "drivers/video/neomagic/engine.c", "drivers/video/neomagic/cursor.c", "drivers/video/neomagic/module.c"]},
    {"name": "RIVA128.CKM", "class": "display",
     "sources": ["drivers/video/riva128/driver.c", "drivers/video/riva128/engine.c", "drivers/video/riva128/module.c",
                 "drivers/video/riva128/nv3_3d_verify.c", "drivers/video/riva128/nv3_3d_exec.c", "drivers/video/riva128/nv3_3d_owner.c",
                 "drivers/video/riva128/nv3_3d_drm.c"],
     "recipes": ["drivers/video/riva128/build.py"]},
    {"name": "S3.CKM", "class": "display",
     "sources": ["drivers/video/s3legacy/engine.c", "drivers/video/s3legacy/driver.c", "drivers/video/s3legacy/platform.c", "drivers/video/s3legacy/module.c", "drivers/video/s3trio64/engine.c", "drivers/video/s3virge/driver.c", "drivers/video/s3virge/dri_session.c", "drivers/video/s3virge/s3v_3d_drm.c", "drivers/video/historical/s3v_3d_owner.c", "drivers/video/s3virge/ddx.c", "drivers/video/historical/s3v_layout.c", "drivers/video/historical/s3v_verify.c"],
     "recipes": ["drivers/video/s3virge/build.py"],
     "prebuilt": ["historical_s3v"]},
    {"name": "SAVAGE.CKM", "class": "display",
     "sources": ["drivers/video/s3savage/register.c", "drivers/video/s3savage/owner.c", "drivers/video/s3savage/savage3d.c", "drivers/video/s3savage/savage3d_owner.c", "drivers/video/s3savage/mesa_drm.c", "drivers/video/s3savage/platform.c", "drivers/video/s3savage/engine_ddx.c", "drivers/video/s3savage/module.c"],
     "recipes": ["drivers/video/s3savage/build.py"]},
    {"name": "MATROX.CKM", "class": "display",
     "sources": ["drivers/video/matrox/engine.c", "drivers/video/matrox/driver.c", "drivers/video/matrox/ddx.c", "drivers/video/matrox/matrox3d.c", "drivers/video/matrox/matrox3d_owner.c", "drivers/video/matrox/mesa_drm.c", "drivers/video/matrox/mesa_dma.c", "drivers/video/matrox/mesa_owner.c", "drivers/video/matrox/module.c"],
     "recipes": ["drivers/video/matrox/build.py"]},
    {"name": "MACH64.CKM", "class": "display",
     "sources": ["drivers/video/mach64/engine.c", "drivers/video/mach64/driver.c", "drivers/video/mach64/ddx.c", "drivers/video/mach64/mach64_3d.c", "drivers/video/mach64/mach64_3d_owner.c", "drivers/video/mach64/mesa_owner.c", "drivers/video/mach64/mesa_platform.c", "drivers/video/mach64/module.c"],
     "recipes": ["drivers/video/mach64/build.py"],
     "prebuilt": ["mach64_dri1"]},
    {"name": "RAGE128.CKM", "class": "display",
     "sources": ["drivers/video/rage128/driver.c", "drivers/video/rage128/engine.c", "drivers/video/rage128/ddx.c", "drivers/video/rage128/rage3d.c", "drivers/video/rage128/mesa_drm.c", "drivers/video/rage128/mesa_owner.c", "drivers/video/rage128/mesa_cce.c", "drivers/video/rage128/mesa_platform.c", "drivers/video/rage128/module.c"],
     "recipes": ["drivers/video/rage128/build.py"]},
    {"name": "RADEON.CKM", "class": "display",
     "sources": ["drivers/video/radeon2d/engine.c", "drivers/video/radeon2d/cursor.c", "drivers/video/radeon2d/driver.c", "drivers/video/radeon2d/radeon3d.c", "drivers/video/radeon2d/radeon3d_owner.c", "drivers/video/radeon2d/mesa_owner.c", "drivers/video/radeon2d/mesa_platform.c", "drivers/video/radeon2d/kms_vram.c", "drivers/video/radeon2d/kms_host.c", "drivers/video/radeon2d/kms_front.c", "drivers/video/radeon2d/kms_ddx.c", "drivers/video/radeon2d/kms_worker.c", "drivers/video/radeon2d/module.c"],
     # fx-r300 continuation 18 (f7-family-radeon-r300.md 21.29): the ATI
     # 6.14.6 KMS composition, whose libdrm transport resolves inside the
     # module against the staged radeon_kms object (MODULE_IMPORTS).
     "recipes": ["drivers/video/radeon2d/build.py"],
     "prebuilt": ["radeon_dri1", "radeon_kms"]},
    # NVIDIA.CKM: the Linux 6.1.100 port (nouveau61, with its platform glue
    # nouveau61_platform.c defining nv2d_nv61_port) only with NOUVEAU61_LINK;
    # without it nv61_absent.c defines the pointer as NULL (nv2d.h), so the
    # module never carries a weak or unexported reference to the port (KM2).
    {"name": "NVIDIA.CKM", "class": "display",
     "sources": ["drivers/video/nv2d/adapter.c", "drivers/video/nv2d/engine.c", "drivers/video/nv2d/hardware.c", "drivers/video/nv2d/dma_hw.c", "drivers/video/nv2d/rom.c", "drivers/video/nv2d/mesa_owner.c", "drivers/video/nv2d/mesa_platform.c", "drivers/video/nv2d/ddx_vieux.c",
                 *([] if NOUVEAU61_LINK else ["drivers/video/nv2d/nv61_absent.c"]), "drivers/video/nv2d/module.c"],
     "prebuilt": ["nouveau_drm", "nouveau61"],
     "recipes": ["drivers/video/nv2d/ddx/build.py"]},
    {"name": "SIS.CKM", "class": "display",
     "sources": ["drivers/video/sis/engine.c", "drivers/video/sis/cursor.c", "drivers/video/sis/ddx.c", "drivers/video/sis/register.c", "drivers/video/sis/mesa_drm.c", "drivers/video/sis/mesa_owner.c", "drivers/video/sis/sis3d.c", "drivers/video/sis/sis3d_owner.c", "drivers/video/sis/sis315_3d_verify.c", "drivers/video/sis/sis315_3d_exec.c", "drivers/video/sis/sis315_3d_owner.c", "drivers/video/sis/sis315_3d_gl.c", "drivers/video/sis/module.c"],
     "recipes": ["drivers/video/sis/build.py"]},
    {"name": "UNICHROM.CKM", "class": "display",
     "sources": ["drivers/video/unichrome/engine.c", "drivers/video/unichrome/driver.c", "drivers/video/unichrome/ddx.c", "drivers/video/unichrome/unichrome3d.c", "drivers/video/unichrome/unichrome3d_state.c", "drivers/video/unichrome/unichrome3d_backend.c", "drivers/video/unichrome/unichrome3d_probe.c", "drivers/video/unichrome/unichrome3d_owner.c", "drivers/video/unichrome/mesa_drm.c", "drivers/video/unichrome/mesa_owner.c", "drivers/video/unichrome/via_platform.c", *(["drivers/video/unichrome/chrome9_owner.c"] if CHROME9_LINK else []), "drivers/video/unichrome/module.c"],
     # fx-chromeh6 part 3 (decision D2): the Chrome9 owner's presentation is
     # the X.Org modesetting DDX 0.9.0 on the module's KMS (msddx/build.py).
     "recipes": ["drivers/video/unichrome/build.py",
                 *(["drivers/video/unichrome/msddx/build.py"] if CHROME9_LINK else [])],
     # fx-chromeh6 part 2: the Chrome9 module only with CHROME9_LINK.
     "prebuilt": ["via_drm", "via_ddx", *(["chrome9"] if CHROME9_LINK else [])]},
    {"name": "TDFX.CKM", "class": "display",
     "sources": ["drivers/video/tdfx/driver.c", "drivers/video/tdfx/ddx.c", "drivers/video/tdfx/tdfx3d.c", "drivers/video/tdfx/tdfx3d_experiment.c", "drivers/video/tdfx/tdfx3d_backend.c", "drivers/video/tdfx/tdfx3d_owner.c", "drivers/video/tdfx/tdfx3d_probe.c", "drivers/video/tdfx/mesa_drm.c", "drivers/video/tdfx/mesa_owner.c", "drivers/video/tdfx/mesa_transport.c", "drivers/video/tdfx/mesa_platform.c", "drivers/video/tdfx/module.c"],
     "recipes": ["drivers/video/tdfx/build.py"],
     "prebuilt": ["tdfx_linux"]},
    {"name": "INTEL.CKM", "class": "display",
     "sources": ["drivers/video/intel2d/engine.c", "drivers/video/intel2d/driver.c", "drivers/video/intel2d/module.c", "drivers/video/intelddx/driver.c", "drivers/video/intelddx/owner.c", "drivers/video/i810/i8103d.c", "drivers/video/i810/i8103d_runtime.c", "drivers/video/i810/i8103d_probe.c", "drivers/video/i810/i8103d_owner.c", "drivers/video/i810/mesa_drm.c", "drivers/video/i810/memory.c", "drivers/video/i810/drm_owner.c", "drivers/video/i810/drm_provider.c", "drivers/video/i810/mesa_module.c", "drivers/video/i740/ddx.c", "drivers/video/i740/owner.c", "drivers/video/i740/platform.c",
                 "drivers/video/i740/i740_3d_verify.c", "drivers/video/i740/i740_3d_exec.c", "drivers/video/i740/i740_3d_owner.c",
                 "drivers/video/i740/i740_3d_drm.c"],
     "recipes": ["drivers/video/i740/build.py", "drivers/video/intelddx/build.py"],
     "prebuilt": ["i915", "intel_uxa", "i810_drm"]},
    {"name": "VOODOO.CKM", "class": "addin",
     "sources": ["drivers/video/voodoo/voodoo_verify.c", "drivers/video/voodoo/voodoo_owner.c", "drivers/video/voodoo/driver.c", "drivers/video/voodoo/module.c"],
     "private_recipes": ["drivers/video/voodoo/build.py"]},
    {"name": "VMSVGA.CKM", "class": "display",
     "sources": ["drivers/video/vmwaresvga/engine.c", "drivers/video/vmwaresvga/driver.c", "drivers/video/vmwaresvga/io.c", "drivers/video/vmwaresvga/ddx.c", "drivers/video/vmwaresvga/vmwaresvga3d.c", "drivers/video/vmwaresvga/vmwaresvga3d_owner.c", "drivers/video/vmwaresvga/vmwgfx_owner.c", "drivers/video/vmwaresvga/module.c"],
     "recipes": ["drivers/video/vmwaresvga/ddx/build.py"],
     "prebuilt": ["vmwgfx"]},
]
MODULE_SOURCES = {rel for module in MODULES for rel in module["sources"]}
MODULE_RECIPES = {rel for module in MODULES for rel in module.get("recipes", ())}


# fx-xddxinteg round 5 (directive items B and C): ONE X server for every
# native DDX port, as one Xorg server process loads several driver modules.
# drivers/video/xddx/build.py compiles the server once (server_sources,
# server_flags: xorg-server.h's RENDER/PANORAMIX configuration, one section
# per function/object), each port's own sources once (its recipe's flags,
# the same section flags), and link_ports joins them in one relocatable
# object whose only globals are the ports' exports, collected with
# --gc-sections from those exports. Firmware-profile ports (VESA, Savage:
# their server views are in their own translation unit) are linked alone
# through the same step. A module's port (KM1 "Shared layers": a module links
# a shared layer privately) links the same server objects into the module.
# The shared layer's build module (not a port recipe: the recipe paths of
# this script are the drivers/video/<family>/build.py literals).
XDDX_BUILD = SRC / "drivers/video/xddx" / "build.py"
XDDX_SERVER: dict[Path, list[Path]] = {}
HISTORICAL_SHARED: dict[Path, Path] = {}


def historical_shared_object(obj_dir: Path, run_cmd=None) -> Path:
    """One original DRI server and common DMA/server core, in VMM only.

    Family CKMs import these through the one versioned X server library.
    The build view and its private headers are also part of that library's
    interface hash; no module embeds its own X server or shared DMA core.
    """
    if obj_dir not in HISTORICAL_SHARED:
        recipe = runpy.run_path(str(SRC / "drivers/video/historical/module_build.py"))
        HISTORICAL_SHARED[obj_dir] = recipe["build"](obj_dir / "historical-shared", CFLAGS,
                                                    run=run_cmd or run)
    return HISTORICAL_SHARED[obj_dir]


def xddx_family(recipe_path: str) -> str:
    """The object-name prefix of a DDX recipe: its family directory
    (vmwaresvga/ddx/build.py -> vmwaresvga)."""
    parent = Path(recipe_path).parent
    return parent.parent.name if parent.name == "ddx" else parent.name


def xddx_server_objects(obj_dir: Path, run_cmd=None) -> list[Path]:
    """The shared X server's objects, compiled once per output directory
    into obj_dir/xddx-server (the module stage and the kernel loop reuse them)."""
    if obj_dir in XDDX_SERVER:
        return XDDX_SERVER[obj_dir]
    run_cmd = run_cmd or run
    xddx = runpy.run_path(str(XDDX_BUILD))
    out = obj_dir / "xddx-server"
    out.mkdir(parents=True, exist_ok=True)
    objects = []
    for c in xddx["server_sources"]():
        o = out / ("xddxsrv_" + c.parent.name + "_" + c.stem + ".o")
        run_cmd(["clang", *CFLAGS, *xddx["server_flags"](KERNEL_FRAME_LIMIT), *xddx["server_includes"](),
                 "-c", str(c), "-o", str(o)])
        objects.append(o)
    # fx-r300 continuation 17: libraries with their own configuration
    # compiled with the server (pixman's kernel profile, design 21.27).
    for c, args in xddx["server_library_units"](KERNEL_FRAME_LIMIT, out / "libraries"):
        o = out / ("xddxlib_" + c.stem + ".o")
        run_cmd(["clang", *CFLAGS, *args, "-c", str(c), "-o", str(o)])
        objects.append(o)
    objects.append(historical_shared_object(obj_dir, run_cmd))
    XDDX_SERVER[obj_dir] = objects
    return objects


def ddx_port_objects(recipe_path: str, obj_dir: Path, run_cmd=None, nv61_link: bool | None = None) -> tuple[list[Path], str, bool]:
    """A DDX recipe's own objects (kernel CFLAGS, the recipe's flags at the
    kernel frame limit and its includes, plus one section per function and
    object): (objects, exports wildcard, native profile). A native port's
    server sources are left to xddx_server_objects."""
    run_cmd = run_cmd or run
    xddx = runpy.run_path(str(XDDX_BUILD))
    recipe = runpy.run_path(str(SRC / recipe_path))
    family = xddx_family(recipe_path)
    obj_dir.mkdir(parents=True, exist_ok=True)
    files = recipe["sources"]()
    # The complete DDX serves both DRM generations. Only this native
    # transport depends on the optional NV61 object; v3.3 uses ddx_vieux.c.
    if recipe_path == "drivers/video/nv2d/ddx/build.py" and not (NOUVEAU61_LINK if nv61_link is None else nv61_link):
        files = [c for c in files if c != SRC / "drivers/video/nv2d/ddx/drm_linux.c"]
    native = xddx["uses_server"](files)
    port_objs = []
    for c in (xddx["driver_sources"](files) if native else files):
        o = obj_dir / (family + "ddx_" + c.stem + ".o")
        run_cmd(["clang", *CFLAGS, *recipe["flags"](KERNEL_FRAME_LIMIT), *xddx["SECTION_FLAGS"], *recipe["includes"](),
                 "-c", str(c), "-o", str(o)])
        port_objs.append(o)
    return port_objs, recipe["EXPORTS"], native


def module_port_object(recipe_path: str, obj_dir: Path, run_cmd=None, server_dir: Path | None = None,
                       nv61_link: bool | None = None) -> Path:
    """A module's DDX port: its own objects (ddx_port_objects), keeping only
    <family>_port_*, into obj_dir/<family>_ddxport.o. fx-kmod K2: a native
    port no longer links a private copy of the shared X server; it imports the
    kernel's one server (link_ports `imported`: the server's names, compiled
    once in server_dir, default obj_dir), as an Xorg driver module resolves
    against the one server process. A firmware-profile port (Savage) keeps
    its own server view in its translation unit and is linked alone."""
    run_cmd = run_cmd or run
    xddx = runpy.run_path(str(XDDX_BUILD))
    objects, exports, native = ddx_port_objects(recipe_path, obj_dir, run_cmd, nv61_link)
    recipe = runpy.run_path(str(SRC / recipe_path))
    imported = xddx["server_globals"](xddx_server_objects(server_dir or obj_dir, run_cmd)) if native else None
    # fx-r300 continuation 18: a recipe's MODULE_IMPORTS are names another
    # object of the same module defines (RADEON.CKM: the DDX's libdrm
    # transport over the staged radeon_kms object); they stay undefined in
    # the port object and resolve in the module link, never from the kernel.
    module_imports = set(runpy.run_path(str(SRC / recipe_path)).get("MODULE_IMPORTS", ()))
    return xddx["link_ports"](run_cmd, [], [(objects, exports)], obj_dir / (xddx_family(recipe_path) + "_ddxport.o"),
                              imported=imported,
                              allowed=set(recipe.get("ALLOWED_UNDEFINED", xddx["ALLOWED_UNDEFINED"])) | module_imports)


def kernel_weak_undefined(objects) -> set[str]:
    """Weak undefined symbols of the kernel's objects (KM14 step 4: none may name a module symbol)."""
    weak = set()
    for o in objects:
        for line in subprocess.check_output(["llvm-nm", "-u", str(o)], text=True).splitlines():
            f = line.split()
            if len(f) == 2 and f[0] in ("w", "v"):
                weak.add(f[1])
    return weak


def kernel_undefined(objects, chunk: int = 200) -> set[str]:
    """Undefined symbols, strong and weak, of the kernel's objects (llvm-nm -u, in chunks)."""
    names = set()
    objects = [str(o) for o in objects]
    for i in range(0, len(objects), chunk):
        for line in subprocess.check_output(["llvm-nm", "-u", *objects[i:i + chunk]], text=True).splitlines():
            f = line.split()
            if len(f) == 2:
                names.add(f[1])
    return names


def check_weak_resolved(elf: Path, objects, partial_globals: set[str] = frozenset()) -> None:
    """fx-kmod K2: a weak reference of built-in code to a name that a kernel
    object defines globally, or that a partial link's inputs defined globally
    (partial_globals: the X server's objects before link_server localized
    them), must resolve in VMM.ELF. Otherwise the weak reference stays 0 and
    its caller silently skips it (xddx_references, the unload scan)."""
    weak = kernel_weak_undefined(objects)
    expected = (kernel_defined_symbols(objects) | set(partial_globals)) & weak
    final = set()
    for line in subprocess.check_output(["llvm-nm", "--defined-only", "-g", str(elf)], text=True).splitlines():
        f = line.split()
        if len(f) == 3:
            final.add(f[2])
    missing = sorted(expected - final)
    if missing:
        raise SystemExit("weak references of built-in code left unresolved although a kernel object defines them "
                         f"(localized or dropped by a partial link): {missing[:12]}")


# fx-vialand (review r1 finding 6): the names the kernel's objects and the X
# server's objects may both define. link_server keeps the kernel object's
# global and localizes the server's copy, so kernel references (and module
# imports through the export table) bind to the kernel's definition while the
# server's own references bind to its copy. Only these libc names, whose two
# copies have the same semantics, are reviewed; any other name would bind two
# definitions (xddx_dri1_resume did: UNICHROM.CKM imported the Savage owner's
# function; third_party/xorg-server-headers/PATCHES.md, fx-vialand section).
SERVER_KERNEL_SHARED = frozenset({"strcmp", "strncmp"})
# The DRI view's provider check (xddx/dri.c, xserver.c) references
# xddx_drm_available weakly; ld -r resolves it inside xddx_server.o, where
# check_weak_resolved cannot see it, so its definer is checked here.
SERVER_DRM_PROVIDER = ("xddx_drm_available", "xddxsrv_xddx_drm.o")


def check_server_link_names(kernel_defined: set[str], server_defined: set[str], server_objects,
                            chunk: int = 200) -> None:
    """fx-vialand: fail when the kernel and the X server both define a name
    outside SERVER_KERNEL_SHARED, or when the weak DRM provider check would
    not bind to xddx/drm.c (exactly one server object, drm.c's, defines it)."""
    both = (set(kernel_defined) & set(server_defined)) - SERVER_KERNEL_SHARED
    if both:
        raise SystemExit(f"names defined by both the kernel and the X server (two definitions of one name): "
                         f"{sorted(both)[:12]}")
    name, owner = SERVER_DRM_PROVIDER
    definers = set()
    objects = [str(o) for o in server_objects]
    for i in range(0, len(objects), chunk):
        out = subprocess.check_output(["llvm-nm", "-A", "--defined-only", "-g", *objects[i:i + chunk]], text=True)
        for line in out.splitlines():
            f = line.split()
            if len(f) == 4 and f[3] == name:
                definers.add(Path(f[0].rstrip(":")).name)
    if definers != {owner}:
        raise SystemExit(f"{name} must be defined by the X server's {owner} only, found {sorted(definers)}: "
                         "DRI's weak provider check would bind elsewhere or stay 0")


def check_server_provider_linked(server_obj: Path) -> None:
    """fx-vialand: after link_server, xddx_server.o defines the DRM provider
    (global or localized) and leaves no reference to it unresolved."""
    name = SERVER_DRM_PROVIDER[0]
    defined = undefined = False
    for line in subprocess.check_output(["llvm-nm", str(server_obj)], text=True).splitlines():
        f = line.split()
        if f and f[-1] == name:
            if len(f) == 3 and f[1] in "Tt":
                defined = True
            elif len(f) == 2:
                undefined = True
    if not defined or undefined:
        raise SystemExit(f"{server_obj.name}: {name} not defined in the linked X server (weak provider check would be 0)")


def kernel_defined_symbols(objects, chunk: int = 200) -> set[str]:
    """Global symbols the kernel's objects define (llvm-nm, in chunks)."""
    names = set()
    objects = [str(o) for o in objects]
    for i in range(0, len(objects), chunk):
        out = subprocess.check_output(["llvm-nm", "--defined-only", "-g", *objects[i:i + chunk]], text=True)
        for line in out.splitlines():
            f = line.split()
            if len(f) == 3:
                names.add(f[2])
    return names


def build_linuxdrm_library(obj: Path) -> tuple[Path, list]:
    """fx-svga round 4: the shared Linux v6.1.100 DRM service layer
    (drivers/video/linuxdrm, fx-gpuplat; docs/design/gpu-platform-complete.md
    sections 4, 5 and 12). The layer's upstream units and glue are compiled
    with the kernel flags plus the layer's own (gnu11, -D__KERNEL__) and
    linked by scripts/linuxdrm_combine.py into one library object: the seam
    linuxdrm_* keeps its names, every Linux name is renamed into the
    linuxdrm__ namespace (<object>.symbols). Its CiukiOS side, adapter.c (the
    V/drm/drm.h driver) and kernel.c (the kernel's linuxdrm_platform), are
    ordinary kernel files. fx-kmod K2: the library stays in VMM.ELF ONCE and
    the family modules (VMSVGA, RADEON, INTEL, NVIDIA) import it through the
    export table (section 13 of docs/design/kernel-modules.md). Returns
    (library object, its renamed names)."""
    recipe = runpy.run_path(str(SRC / "drivers/video/linuxdrm/build.py"))
    objects = []
    for c in recipe["sources"]():
        o = obj / ("linuxdrm_lib_" + recipe["unit_name"](c) + ".o")
        run(["clang", *CFLAGS, *recipe["flags"](c), *recipe["includes"](), "-c", str(c), "-o", str(o)])
        objects.append(o)
    lib = recipe["combine"](run, objects, obj / "linuxdrm.o")
    return lib, runpy.run_path(str(ROOT / "scripts/linuxdrm_combine.py"))["library_symbols"](lib)


def stage_intel_uxa(obj_dir: Path, server_dir: Path, run_cmd=None) -> Path:
    """fx-intelops round 4: the UXA composition (intelddx/uxa_build.py
    composition_sources: the driver, its port glue uxa_port.c, libdrm-intel
    and the xorg-server 1.7.7 fb/mi GC layer), each unit with its own
    arguments (unit_arguments) at the kernel frame limit, linked as one port
    (xddx/build.py link_ports): only intel_uxa_* stays global, the kernel's
    one server (compiled once in server_dir) is imported, as
    module_port_object links a native DDX port."""
    run_cmd = run_cmd or run
    xddx = runpy.run_path(str(XDDX_BUILD))
    recipe = runpy.run_path(str(SRC / "drivers/video/intelddx/uxa_build.py"))
    obj_dir.mkdir(parents=True, exist_ok=True)
    objects = []
    for c in recipe["composition_sources"]():
        o = obj_dir / ("intel_uxa_" + c.parent.name + "_" + c.stem + ".o")
        run_cmd(["clang", *CFLAGS, *recipe["unit_arguments"](c, KERNEL_FRAME_LIMIT, obj_dir / "pixman"),
                 "-c", str(c), "-o", str(o)])
        objects.append(o)
    imported = xddx["server_globals"](xddx_server_objects(server_dir, run_cmd))
    return xddx["link_ports"](run_cmd, [], [(objects, recipe["EXPORTS"])], obj_dir / "intel_uxa.o",
                              imported=imported, allowed=set(recipe["ALLOWED_UNDEFINED"]))


def build_family_objects(obj: Path, linuxdrm: tuple[Path, list]) -> dict:
    """fx-kmod K2: the graphics families' combined DRI1/Linux objects and
    staged whole modules, built before the module stage because each joins
    its family's module (MODULES "prebuilt"), not VMM.ELF. The recipes and
    checks are the ones the kernel link used before K2; the stage_* dry runs
    no longer check against the kernel objects (the module's imports are
    checked against the export table instead, KM14). Returns name -> object
    (nouveau61 only when NOUVEAU61_LINK, i915 only when I915_LINK, chrome9 only
    when CHROME9_LINK)."""
    out = {}
    historical = runpy.run_path(str(SRC / "drivers/video/historical/module_build.py"))
    for family in ("s3v", "trident"):
        out["historical_" + family] = historical["build"](obj / ("historical-" + family), CFLAGS,
                                                        family=family, run=run)

    def combined(recipe_rel: str, prefix: str, output: str, unit=lambda c: c.stem, flags_of_unit=False) -> Path:
        recipe = runpy.run_path(str(SRC / recipe_rel))
        objects = []
        for c in recipe["sources"]():
            o = obj / (prefix + unit(c) + ".o")
            flags = recipe["flags"](c) if flags_of_unit else recipe["flags"]()
            run(["clang", *CFLAGS, *flags, *recipe["includes"](), "-c", str(c), "-o", str(o)])
            objects.append(o)
        return recipe["combine"](run, objects, obj / output)
    # fx-gap61 (G5): the Linux v4.4 DRI1 radeon module over radeon2d/mesa/port.c (radeon_mesa_* seam).
    out["radeon_dri1"] = combined("drivers/video/radeon2d/mesa/build.py", "radeon_dri1_", "radeon_dri1.o")
    # fx-mesanv stage 2: the Linux v3.3 nouveau DRM over nv2d/mesa (nv_mesa_* seam).
    out["nouveau_drm"] = combined("drivers/video/nv2d/mesa/build.py", "nouveau_drm_", "nouveau_drm.o",
                                  unit=lambda c: c.parent.name + "_" + c.stem, flags_of_unit=True)
    # fx-gap61 (G5): the Linux v6.2 tdfx DRM module over tdfx/linux/mesa_linux.c (tdfx_linux_*).
    out["tdfx_linux"] = combined("drivers/video/tdfx/linux/build.py", "tdfx_linux_", "tdfx_linux.o")
    # fx-gap61 (G5): the drm.git mach64 DRI1 module over mach64/mesa/port.c (mach64_mesa_* seam).
    out["mach64_dri1"] = combined("drivers/video/mach64/mesa/build.py", "mach64_dri1_", "mach64_dri1.o")
    # fx-viadrm Round 2: whole VIA module and OpenChrome's DRI1 master
    # belong to UNICHROM.CKM, beside the owner and its kernel platform.
    out["via_drm"] = combined("drivers/video/unichrome/via_drm/build.py", "via_drm_", "via_drm.o")
    out["via_ddx"] = combined("drivers/video/unichrome/via_drm/ddx_build.py", "via_ddx_", "via_ddx.o")
    # fx-svga: the Linux v6.1.100 vmwgfx module as a whole module of the layer
    # (combine_module against the library's renamed names; only vmw_port_*).
    vmwgfx = runpy.run_path(str(SRC / "drivers/video/vmwaresvga/vmwgfx/build.py"))
    vmwgfx_objs = []
    for c in vmwgfx["sources"]():
        o = obj / ("vmwgfx_port_" + c.parent.name + "_" + c.stem + ".o")
        run(["clang", *CFLAGS, *vmwgfx["flags"](c), *vmwgfx["includes"](), "-c", str(c), "-o", str(o)])
        vmwgfx_objs.append(o)
    out["vmwgfx"] = vmwgfx["combine"](run, vmwgfx_objs, obj / "vmwgfx_port.o", linuxdrm[1])
    # fx-r300 rounds 4-7: the R300/R4xx whole module with the handover owner and
    # radeon2d's render3d backend; directive K2: RADEON.CKM absorbs it.
    out["radeon_kms"] = stage_radeon_kms(obj / "radeon_kms", linuxdrm)["staged"]
    # fx-intelops round 4 item 3: the whole Linux v6.1.100 i810 DRM module (ci810_* only;
    # its owner glue i810/drm_owner.c and provider i810/drm_provider.c are INTEL.CKM sources).
    out["i810_drm"] = combined("drivers/video/i810/i810_drm/build.py", "i810_drm_", "i810_drm.o")
    # fx-i915 round 5: the Intel gen2/gen3 i915 module and its platform glue (INTEL.CKM).
    staged_i915 = stage_i915(obj / "i915", linuxdrm)["staged"]
    if I915_LINK:
        out["i915"] = staged_i915
        # fx-intelops round 4: xf86-video-intel 2.21.15 UXA/DRI2 with libdrm,
        # libdrm-intel and the fb/mi GC layer, the X server of the i915
        # provider (intel2d/i915_uxa.inc), on the kernel's one server.
        out["intel_uxa"] = stage_intel_uxa(obj / "intel_uxa", obj)
    # fx-nv30 round 7: the NV30-NV4x/G7x whole module, always staged (dry run),
    # in NVIDIA.CKM only with NOUVEAU61_LINK (the lead's switch).
    staged_nv61 = stage_nouveau61(obj / "nouveau61", linuxdrm)["staged"]
    if NOUVEAU61_LINK:
        out["nouveau61"] = staged_nv61
    # fx-chromeh6 part 2: the VIA Chrome9 module, always staged (dry run),
    # in UNICHROM.CKM only with CHROME9_LINK.
    staged_chrome9 = stage_chrome9(obj / "chrome9", linuxdrm)["module"]
    if CHROME9_LINK:
        out["chrome9"] = staged_chrome9
    return out


# fx-kmod K2: the shared layers the kernel links once and exports to modules
# (docs/design/kernel-modules.md section 13), in export precedence order after
# the kernel's own marked exports: name, the objects that define the names,
# and the include directories whose headers are the library's interface.
def library_specs(obj: Path, linuxdrm: tuple[Path, list] | None) -> list[dict]:
    xddx = runpy.run_path(str(XDDX_BUILD))
    specs = [{"name": "xserver", "objects": xddx_server_objects(obj),
              "interface": [*[Path(a) for a in xddx["server_includes"]()[1::2]],
                            SRC / "drivers/video/historical", SRC / "drivers/video/drm",
                            obj / "historical-shared/historical-dri-server"],
              "flags": [*xddx["server_flags"](KERNEL_FRAME_LIMIT)]}]
    if linuxdrm is not None:
        layer = runpy.run_path(str(SRC / "drivers/video/linuxdrm/build.py"))
        incs = [Path(a) for a in layer["includes"]()[1::2]]
        specs.append({"name": "linuxdrm", "objects": [linuxdrm[0]], "interface": incs, "flags": layer["flags"]()})
    return specs


def build_modules(out: Path, obj: Path, ident: dict, kernel_objects=None, work: Path | None = None,
                  modules: list[dict] | None = None, prebuilt: dict | None = None,
                  linuxdrm: tuple[Path, list] | None = None) -> dict:
    """KM14 steps 2-5: compile each module's objects, learn its imports,
    generate the exports (the marked kernel headers plus, fx-kmod K2, the
    shared layers' names the modules import), schemas and type-graph
    versions, then compile the descriptors (module.c, which reads the
    generated kmod_versions.h), link and check each module, and write the
    manifest and the three generated units. Returns the generated C files,
    the module records and the library exports (name -> names) the kernel
    must keep global."""
    sys.dont_write_bytecode = True
    sys.path.insert(0, str(ROOT / "scripts"))
    import kmod_build  # noqa: PLC0415
    import kmod_exports  # noqa: PLC0415
    gen, mods = out / "kmod-generated", out / "modules"
    mods.mkdir(parents=True, exist_ok=True)
    gen.mkdir(parents=True, exist_ok=True)
    lwip = runpy.run_path(str(SRC / "net/lwip/build.py"))
    includes = lwip["includes"](lwip["source"]())
    defines = [f'-DCIUKI_BUILD_ID="{ident["id"]}"', f'-DCIUKI_BUILD_HEX8="{ident["hex"]}"',
               f'-DCIUKI_VERSION="{ident["version"]}"', f'-DCIUKI_VERSION_FULL="{ident["full"]}"',
               f'-DCIUKI_BUILD_EPOCH={ident["epoch"]}LL', f'-DCIUKI_BUILD_NUMBER={ident["number"]}',
               f'-DCIUKI_BUILD_DIRTY={ident["dirty"]}']

    def compile_unit(c: Path, mobj: Path) -> Path:
        o = mobj / (c.parent.name + "_" + c.stem + ".o")
        run(["clang", *CFLAGS, *includes, "-I", str(SRC / "net/lwip/libc"), *frame_flags(c), *defines,
             "-I", str(SRC / "include"), "-I", str(gen), "-c", str(c), "-o", str(o)])
        return o
    # Phase 1: every object of every module but its descriptor, and the
    # module's undefined names (a relocatable pre-link).
    staged = []
    for spec in (modules if modules is not None else MODULES):      # fixed order: reproducible bytes
        mobj = obj / "kmod" / spec["name"].split(".")[0]
        mobj.mkdir(parents=True, exist_ok=True)
        objects, descriptors = [], []
        for rel in spec["sources"]:
            (descriptors if Path(rel).name == "module.c" else objects).append(rel)
        objects = [compile_unit(SRC / rel, mobj) for rel in objects]
        for recipe_path in spec.get("recipes", ()):      # fx-xddxinteg round 4: the family's DDX port
            objects.append(module_port_object(recipe_path, mobj, server_dir=obj,
                nv61_link="nouveau61" in (prebuilt or {})))
        # A private add-in library uses the same checked compile/localize
        # primitive, without joining the DDX/shared-server recipe registry.
        for recipe_path in spec.get("private_recipes", ()):
            objects.append(module_port_object(recipe_path, mobj, server_dir=obj))
        for key in spec.get("prebuilt", ()):            # fx-kmod K2: combined DRI1/Linux objects, staged modules
            if prebuilt is None or key not in (prebuilt or {}):
                if key in ("nouveau61", "i915", "intel_uxa"):   # behind NOUVEAU61_LINK / I915_LINK
                    continue
                raise SystemExit(f"{spec['name']}: prebuilt object {key!r} was not built")
            objects.append(prebuilt[key])
        pre = mobj / "imports.rel.o"
        run(["ld.lld", "-m", "elf_i386", "-r", "-o", str(pre), *map(str, objects)])
        undefined = {f[-1] for f in (line.split() for line in
                     subprocess.check_output(["llvm-nm", "-u", str(pre)], text=True).splitlines()) if f}
        pre.unlink()
        staged.append((spec, mobj, objects, descriptors, undefined))
    # Phase 2: the export table. The libraries contribute the names the
    # modules import that the kernel's marked headers do not export.
    needed = set().union(*(u for *_, u in staged)) if staged else set()
    libraries = kmod_exports.library_exports(library_specs(obj, linuxdrm), needed)
    scan_work = work or (out / "kmod-scan")
    res = kmod_exports.generate(gen, mods / "exports.tsv", CFLAGS, ["-I", str(SRC / "include")], KERNEL_LIBC,
                                work=scan_work, libraries=libraries)
    for leftover in sorted(scan_work.glob("*")):
        leftover.unlink()
    scan_work.rmdir()
    libraries = res["libraries"]
    exports = kmod_build.read_exports_tsv(mods / "exports.tsv")
    ev, lv = res["exports_version"], res["layout_version"]
    # Every module's imports at once (stamp_versions would stop at the first).
    unexported = {spec["name"]: sorted(u - set(exports)) for spec, *_, u in staged if u - set(exports)}
    if unexported:
        raise SystemExit("modules import names the kernel does not export: " +
                         "; ".join(f"{n}: {', '.join(v)}" for n, v in unexported.items()))
    # Phase 3: the descriptors, then each module's link and checks (KM14 step 4).
    built = []
    for spec, mobj, objects, descriptors, _ in staged:
        objects = [*objects, *(compile_unit(SRC / rel, mobj) for rel in descriptors)]
        built.append(kmod_build.link_module(spec["name"], spec["class"], objects, mods, exports, ev, lv,
                                            audit=module_audit))
    kmod_build.check_cross_module(built)
    if kernel_objects is not None:
        kmod_build.check_weak_references(kernel_weak_undefined(kernel_objects), built)
    band = kmod_build.band_guard(built)
    blob = kmod_build.pack_manifest(built, ev, lv)
    (mods / "manifest.bin").write_bytes(blob)
    (gen / "kmod_manifest.c").write_text(kmod_build.render_manifest_c(blob, f"{len(built)} module(s)"))
    print("[build-kernel] " + kmod_build.report(built, blob, band).replace("\n", "\n[build-kernel] "))
    lib_counts = ", ".join(f"{lib['name']}={len(lib['exports'])}" for lib in libraries)
    print(f"[build-kernel] kmod exports={len(exports) - 1} ({lib_counts or 'no library'}) schemas={len(res['schemas'])} "
          f"exports_version={ev:08x} layout_version={lv:08x}")
    return {"generated": [gen / "kmod_exports.c", gen / "kmod_schemas.c", gen / "kmod_manifest.c"], "modules": built,
            "manifest": blob, "dir": gen, "exports": exports,
            "libraries": {lib["name"]: sorted(lib["exports"]) for lib in libraries}}


def check_display_stub_capacity(blob: bytes, registry: Path | None = None) -> tuple[int, int]:
    """fx-kmod K2: the display registry builds one stub per manifest display
    provider with its PCI records into fixed tables (registry.c
    DISPLAY_STUB_MAX, DISPLAY_STUB_MATCH_MAX); a manifest beyond either would
    leave a family un-nominated at boot. Returns (providers, PCI records)."""
    import kmod_build  # noqa: PLC0415
    text = (registry or SRC / "drivers/video/registry.c").read_text()
    limits = {k: int(v) for k, v in re.findall(r"#define (DISPLAY_STUB_MAX|DISPLAY_STUB_MATCH_MAX) (\d+)u", text)}
    man = kmod_build.parse_manifest(blob)
    display = {i for i, pr in enumerate(man["providers"]) if pr["class_id"] == kmod_build.CKM_CLASS["display"]}
    records = sum(1 for d in man["devices"] if d[0] == kmod_build.CKM_META_PCI and d[1] in display)
    if len(limits) != 2:
        raise SystemExit("registry.c: DISPLAY_STUB_MAX / DISPLAY_STUB_MATCH_MAX not found")
    if len(display) > limits["DISPLAY_STUB_MAX"] or records > limits["DISPLAY_STUB_MATCH_MAX"]:
        raise SystemExit(f"display stub table too small: {len(display)} providers (max {limits['DISPLAY_STUB_MAX']}), "
                         f"{records} PCI records (max {limits['DISPLAY_STUB_MATCH_MAX']}) in registry.c")
    return len(display), records


def check_boot_memory(kernel_end: int) -> int:
    """Reject image growth that would consume the early DMA reserve."""
    if not KERNEL_VBASE + 0x100000 <= kernel_end <= 0xFFFFFFFF:
        raise SystemExit(f"boot-map guard: invalid __kernel_end=0x{kernel_end:x}")
    physical_end = (kernel_end - KERNEL_VBASE + 4095) & ~4095
    table_bytes = BOOT_TABLE_PAGES * 4096
    other_bytes = BOOT_OTHER_DMA_PAGES * 4096
    headroom = BOOT_MAP_LIMIT - physical_end - table_bytes - other_bytes
    message = (f"__kernel_end=0x{kernel_end:08x} (physical end 0x{physical_end:08x}); "
               f"worst-case kernel tables={BOOT_TABLE_PAGES} pages ({table_bytes} bytes), "
               f"other early DMA={BOOT_OTHER_DMA_PAGES} pages ({other_bytes} bytes); "
               f"remaining boot-map headroom={headroom} bytes, required={BOOT_MIN_HEADROOM} bytes "
               f"below the {BOOT_MAP_LIMIT}-byte (16 MiB) boot-map limit")
    if headroom < BOOT_MIN_HEADROOM:
        raise SystemExit("boot-map guard failed: " + message +
                         ". Move resident buffers out of image BSS into NORMAL memory.")
    print("[build-kernel] boot-map guard passed: " + message)
    return headroom


def audit_boot_memory(elf: Path) -> int:
    symbols = subprocess.check_output(["llvm-nm", "--defined-only", str(elf)], text=True)
    ends = re.findall(r"^([0-9a-fA-F]+)\s+\S\s+__kernel_end$", symbols, re.M)
    if len(ends) != 1:
        raise SystemExit("boot-map guard: expected exactly one __kernel_end symbol")
    return check_boot_memory(int(ends[0], 16))


def main(argv: list[str] | None = None) -> int:
    global OUT, OBJ
    import argparse
    ap = argparse.ArgumentParser(description="Build Ciuki VMM (build/f0/VMM.ELF)")
    ap.add_argument("--out", type=Path, help="private output directory instead of build/f0 (host checks)")
    ap.add_argument("--modules-only", action="store_true",
                    help="stop after the module stage (exports, schemas, module link and checks, manifest)")
    args = ap.parse_args(argv)
    if args.out:
        OUT = args.out.resolve()
        OBJ = OUT / "obj"
    check_toolchain()
    OBJ.mkdir(parents=True, exist_ok=True)
    os.environ["TMPDIR"] = str(OUT)
    bid, bhex, bdirty = build_id()
    number = build_number()
    version = read_version()["version"]
    spec = importlib.util.spec_from_file_location("ciuki_version", ROOT / "scripts/ciuki_version.py")
    identity = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(identity)
    full_version = identity.with_build(version, bid, bid.removesuffix("-dirty"))
    from build_source_identity import source_epoch
    epoch = source_epoch(ROOT)
    os.environ["SOURCE_DATE_EPOCH"] = str(epoch)
    if epoch < 0 or epoch > 0x7fffffffffffffff:
        raise SystemExit("invalid build epoch")
    # fx-kmod KM14 steps 2-5, before the kernel objects: the generated units
    # and the manifest depend on the headers and on the modules only.
    # fx-kmod K2: the shared Linux DRM layer library and the families'
    # combined DRI1/Linux objects and staged whole modules first: they join
    # the modules (MODULES "prebuilt") and the layer is exported to them.
    linuxdrm_lib, linuxdrm_symbols = build_linuxdrm_library(OBJ)
    family_objects = build_family_objects(OBJ, (linuxdrm_lib, linuxdrm_symbols))
    kmod = build_modules(OUT, OBJ, {"id": bid, "hex": bhex, "version": version, "full": full_version, "epoch": epoch,
                                    "number": number, "dirty": bdirty}, prebuilt=family_objects,
                         linuxdrm=(linuxdrm_lib, linuxdrm_symbols))
    stub_providers, stub_records = check_display_stub_capacity(kmod["manifest"])
    print(f"[build-kernel] display stubs: {stub_providers} providers, {stub_records} PCI records (registry.c capacity)")
    if args.modules_only:
        print("[build-kernel] --modules-only: stopped after the module stage")
        return 0
    payload = OUT / "payload.bin"
    run(["nasm", "-f", "bin", str(SRC / "probes" / "payload.asm"), "-o", str(payload)])
    # The interim native fixture is a NASM ELF file, with every public value
    # extracted from abi.h by the existing target-layout compiler boundary.
    sys.dont_write_bytecode = True
    layout = runpy.run_path(str(ROOT / "scripts/test/abi_layout_dump.py"))["dump"]()
    definitions = []
    for key, value in layout.items():
        if key.startswith("constant."):
            name = key.removeprefix("constant.")
        elif key.startswith(("sizeof.ciuki_", "offsetof.ciuki_")):
            name = "ABI_" + re.sub(r"[^A-Za-z0-9_]", "_", key).upper()
        else:
            continue
        definitions.append(f"%define {name} {value}\n")
    (OUT / "proc_abi.inc").write_text("".join(definitions))
    proc_payload = OUT / "proc-payload.elf"
    run(["nasm", "-f", "bin", "-I", str(OUT) + "/",
         str(ROOT / "tests/host/proc/payload.asm"), "-o", str(proc_payload)])
    signal_payload = OUT / "signal-payload.elf"
    run(["nasm", "-f", "bin", "-I", str(OUT) + "/",
         str(ROOT / "tests/host/proc/signal_payload.asm"), "-o", str(signal_payload)])
    desktop_payload = OUT / "desktop-payload.elf"
    run(["nasm", "-f", "bin", "-I", str(OUT) + "/",
         str(ROOT / "tests/host/proc/desktop_payload.asm"), "-o", str(desktop_payload)])
    files_payload = OUT / "files-payload.elf"
    run(["nasm", "-f", "bin", "-I", str(OUT) + "/",
         str(ROOT / "tests/host/proc/files_payload.asm"), "-o", str(files_payload)])
    audio_payload = OUT / "audio-payload.elf"
    run(["nasm", "-f", "bin", "-I", str(OUT) + "/",
         str(ROOT / "tests/host/audio/payload.asm"), "-o", str(audio_payload)])
    w32_core = runpy.run_path(str(ROOT / "scripts/win32/core_fixtures.py"))["build"]()
    # Quiet-boot splash: the original Ciuki photograph (docs/boot.md).
    splash = runpy.run_path(str(ROOT / "scripts/convert_splash.py"))["build"](OUT / "splash.rgb565")
    # f4-02 optical registration is collected from probes/f4_probes_media.c
    # below and retained by .f4probes in the canonical linker script.
    if not (SRC / "probes/f4_probes_media.c").is_file():
        raise SystemExit("missing F4 optical probe")
    lwip_recipe = runpy.run_path(str(SRC / "net/lwip/build.py"))
    lwip_source = lwip_recipe["source"]()
    lwip_includes = lwip_recipe["includes"](lwip_source)
    objs = []
    acpi_recipe = runpy.run_path(str(SRC / "acpi/build.py"))
    acpi_out = OBJ / "acpica"
    acpi_sources = acpi_recipe["prepare"](acpi_out)
    for c in [*acpi_sources, *sorted((SRC / "acpi").glob("*.c"))]:
        o = acpi_out / (c.stem + ".o")
        run(["clang", *CFLAGS, *acpi_recipe["flags"](acpi_out),
             "-c", str(c), "-o", str(o)])
        objs.append(o)
    jent_recipe = runpy.run_path(str(SRC / "lib/jitterentropy/build.py"))
    jent_source = jent_recipe["source"]()
    for c in jent_recipe["sources"](jent_source):
        o = OBJ / ("jent_" + c.stem + ".o")
        # Upstream deliberately rejects optimized noise/core builds.
        run(["clang", *CFLAGS, "-O0", *jent_recipe["includes"](jent_source),
             "-I", str(SRC / "include"), "-c", str(c), "-o", str(o)])
        objs.append(o)
    # fx-ota: the BearSSL ECDSA P-256 verifier of update packages (fs/update_sign.c).
    bear_recipe = runpy.run_path(str(SRC / "lib/bearssl/build.py"))
    for c in bear_recipe["sources"]():
        o = OBJ / ("bearssl_" + c.stem + ".o")
        run(["clang", *CFLAGS, *bear_recipe["flags"](), *bear_recipe["includes"](), "-c", str(c), "-o", str(o)])
        objs.append(o)
    # fx-isoresize: the independent fatresz executable is built with apps.
    # fx-agpport: the Linux v6.1.100 agpgart core, its chipset backends and
    # drm_agpsupport.c, unmodified, over drivers/agp/linux_port.c; one object
    # exporting only the ciuki_agp_* seam. The platform is drivers/agpgart.c.
    agp_recipe = runpy.run_path(str(SRC / "drivers/agp/build.py"))
    agp_objs = []
    for c in agp_recipe["sources"]():
        o = OBJ / ("agpgart_" + c.stem.replace("-", "_") + ".o")
        run(["clang", *CFLAGS, *agp_recipe["flags"](), *agp_recipe["includes"](), "-c", str(c), "-o", str(o)])
        agp_objs.append(o)
    objs.append(agp_recipe["combine"](run, agp_objs, OBJ / "agpgart_linux.o"))
    # fx-kmod K2: the DRI1 radeon, nouveau v3.3, tdfx and mach64 combined
    # objects are built by build_family_objects() and linked into RADEON.CKM,
    # NVIDIA.CKM, TDFX.CKM and MACH64.CKM, not into VMM.ELF.
    # fx-usbhid: the Linux v6.12 HID core, HID input mapping, hid-generic and
    # the quirk table, unmodified, over usb/hid_linux/linux_port.c; one object
    # exporting only the ciuki_hid_* seam. The transport is usb/usb_hid.c.
    hid_recipe = runpy.run_path(str(SRC / "usb/hid_linux/build.py"))
    hid_objs = []
    for c in hid_recipe["sources"]():
        o = OBJ / ("hidlinux_" + c.stem.replace("-", "_") + ".o")
        run(["clang", *CFLAGS, *hid_recipe["flags"](), *hid_recipe["includes"](), "-c", str(c), "-o", str(o)])
        hid_objs.append(o)
    objs.append(hid_recipe["combine"](run, hid_objs, OBJ / "hid_linux.o"))
    # fx-usbstick: the Linux v6.12 exFAT driver (fs/exfat) and fs/nls/nls_base.c,
    # unmodified, over fs/exfat/linux_port.c and the fs_ro adapter
    # fs/exfat/exfat_glue.c; one object exporting only exfat_ops (fs_ro.h).
    exfat_recipe = runpy.run_path(str(SRC / "fs/exfat/build.py"))
    exfat_objs = []
    for c in exfat_recipe["sources"]():
        o = OBJ / ("exfat_" + c.parent.name + "_" + c.stem + ".o")
        run(["clang", *CFLAGS, *exfat_recipe["flags"](c), *exfat_recipe["includes"](c), "-c", str(c), "-o", str(o)])
        exfat_objs.append(o)
    objs.append(exfat_recipe["combine"](run, exfat_objs, OBJ / "exfat_linux.o"))
    # fx-usbstick round 4: exfatprogs 1.4.5 mkfs.exfat (mkfs/ and the lib/
    # files of libexfat.a), unmodified, over fs/exfat/mkfs/port.c; one object
    # exporting only the exfat_mkfs_* bridge (fs/exfat/exfat_mkfs_bridge.h).
    mkfs_recipe = runpy.run_path(str(SRC / "fs/exfat/mkfs/build.py"))
    mkfs_objs = []
    for c in mkfs_recipe["sources"]():
        o = OBJ / ("exfatmkfs_" + c.parent.name + "_" + c.stem + ".o")
        run(["clang", *CFLAGS, *mkfs_recipe["flags"](c), *mkfs_recipe["includes"](c), "-c", str(c), "-o", str(o)])
        mkfs_objs.append(o)
    objs.append(mkfs_recipe["combine"](run, mkfs_objs, OBJ / "exfat_mkfs.o"))
    # fx-s3virge: the X.Org S3 ViRGE DDX and the shared X server service layer
    # (drivers/video/xddx), compiled with the kernel's code-generation flags.
    # fx-gap61 (mach64ddx): xf86-video-mach64 6.9.7 the same way (m64_port_*).
    # fx-gap61 (tdfxddx): the X.Org 3dfx DDX (xf86-video-tdfx 1.5.0) on the
    # same layer, exporting only tdfx_port_*.
    # fx-svga round 3: the X.Org VMware DDX (xf86-video-vmware 13.4.0, legacy
    # path), the SVGA II 2D owner (lead decision S11.3,
    # drivers/video/vmwaresvga/ddx.c), exporting only vmware_port_*; its
    # recipe lives in vmwaresvga/ddx/, the objects carry the family name.
    # fx-xddxinteg round 5: every native port and ONE X server in one object,
    # OBJ/xddx_ports.o (link_ports; see xddx_server_objects); VESA and Savage
    # (firmware profile) each alone in <family>_ddxport.o ("<family>_ddx.o" is
    # the object name of the family's own ddx.c glue in the list below).
    # fx-kmod K2: every native DDX port is in its family's module; the kernel
    # links the one X server alone (xddx_server.o, link_server), keeping
    # global exactly the names the modules import (kmod["libraries"]), and
    # the firmware-profile VESA port (DM6, the universal mode setter) built in.
    xddx_recipe = runpy.run_path(str(XDDX_BUILD))
    xddx_ports = []
    for recipe_path in ("drivers/video/s3virge/build.py", "drivers/video/vesa/build.py", "drivers/video/s3savage/build.py",
                        "drivers/video/mach64/build.py", "drivers/video/tdfx/build.py", "drivers/video/sis/build.py",
                        "drivers/video/rage128/build.py", "drivers/video/trident/build.py",
                        "drivers/video/cirrus/build.py", "drivers/video/matrox/build.py",
                        "drivers/video/riva128/build.py", "drivers/video/vmwaresvga/ddx/build.py"):
        if recipe_path in MODULE_RECIPES:   # fx-xddxinteg round 4 / fx-kmod K2: linked into its <NAME>.CKM
            continue
        port_objs, exports, native = ddx_port_objects(recipe_path, OBJ)
        if native:
            xddx_ports.append((port_objs, exports))
        else:
            objs.append(xddx_recipe["link_ports"](run, [], [(port_objs, exports)],
                                                  OBJ / (xddx_family(recipe_path) + "_ddxport.o")))
    if xddx_ports:
        raise SystemExit("a native DDX port is built in: fx-kmod K2 puts every native port in its family's module")
    # fx-kmod K2: the one X server is linked after every kernel object (below,
    # before the KM14 step 4 checks): it keeps global the names the modules
    # import AND the names the kernel's own objects reference.
    # fx-svga round 4 / fx-kmod K2: the shared Linux DRM layer library, built
    # once before the module stage (build_linuxdrm_library), is linked into
    # VMM.ELF and exported to the family modules; vmwgfx (VMSVGA.CKM), the
    # radeon KMS module (RADEON.CKM) and i915 (INTEL.CKM) are in their modules.
    objs.append(linuxdrm_lib)
    # Crystal: Linux CS4281/CS46xx, complete NEW_DSP and private platform glue.
    crystal_recipe = runpy.run_path(str(SRC / "drivers/crystal/build.py"))
    for c in crystal_recipe["sources"]():
        o = OBJ / ("crystal_" + c.stem + ".o")
        run(["clang", *CFLAGS, *crystal_recipe["includes"](), "-c", str(c), "-o", str(o)])
        objs.append(o)
    # Complete additional baseline audio roots, with private Linux services.
    audiomore_recipe = runpy.run_path(str(SRC / "drivers/audiomore/build.py"))
    for c in audiomore_recipe["sources"]():
        o = OBJ / ("audiomore_" + c.stem + ".o")
        run(["clang", *CFLAGS, *audiomore_recipe["includes"](), "-c", str(c), "-o", str(o)])
        objs.append(o)
    # Complete Trident/AudioPCI drivers, privately namespaced Linux services.
    at_recipe = runpy.run_path(str(SRC / "drivers/audiotrident/build.py"))
    for c in at_recipe["sources"]():
        o = OBJ / ("audiotrident_" + c.stem + ".o")
        run(["clang", *CFLAGS, *at_recipe["includes"](), "-c", str(c), "-o", str(o)])
        objs.append(o)
    # Complete Linux v6.12 NIC units; net_*.c below contain only native glue.
    netlinux_recipe = runpy.run_path(str(SRC / "drivers/netlinux/build.py"))
    netlinux_includes = netlinux_recipe["includes"](OBJ / "netlinux-generated")
    for c in netlinux_recipe["sources"]():
        o = OBJ / ("netlinux_" + c.stem + ".o")
        run(["clang", *CFLAGS, *netlinux_includes, "-c", str(c), "-o", str(o)])
        objs.append(o)
    # fx-cardbus: the unchanged Linux v6.12 PC Card units (drivers/pcmcia:
    # yenta_socket, cs, cardbus, rsrc_nonstatic, pcmcia_resource, cistpl, ds,
    # pcmcia_cis), their private Linux API and the CiukiOS platform files
    # (docs/design/pccard-cardbus.md).
    pcmcia_recipe = runpy.run_path(str(SRC / "drivers/pcmcia/build.py"))
    pcmcia_generated = pcmcia_recipe["prepare"](OBJ / "pcmcia-generated")
    for c in pcmcia_recipe["sources"](pcmcia_generated):
        o = OBJ / ("pcmcia_" + c.stem + ".o")
        run(["clang", *CFLAGS, *pcmcia_recipe["includes"](pcmcia_generated), "-c", str(c), "-o", str(o)])
        objs.append(o)
    # Complete Linux v6.12 EMU10K1/Audigy core, P16V and EMU10K1X.
    emu10k1_recipe = runpy.run_path(str(SRC / "drivers/emu10k1/build.py"))
    for c in emu10k1_recipe["sources"]():
        o = OBJ / ("emu10k1_" + c.stem + ".o")
        run(["clang", *CFLAGS, *emu10k1_recipe["includes"](), "-c", str(c), "-o", str(o)])
        objs.append(o)
    # Maestro3/Allegro: unmodified Linux v6.12 maestro3.c and private glue.
    maestro3_recipe = runpy.run_path(str(SRC / "drivers/maestro3/build.py"))
    for c in maestro3_recipe["sources"]():
        o = OBJ / ("maestro3_" + c.stem + ".o")
        run(["clang", *CFLAGS, *maestro3_recipe["includes"](), "-c", str(c), "-o", str(o)])
        objs.append(o)
    # Complete AC97 controller units and the private service boundary. Native
    # selection is gated separately on the ownership integration/model.
    audioroute_recipe = runpy.run_path(str(SRC / "drivers/audioroute/build.py"))
    audioroute_includes = audioroute_recipe["prepare"](OBJ / "audioroute-generated")
    for c in audioroute_recipe["sources"]():
        o = OBJ / ("audioroute_" + c.stem + ".o")
        run(["clang", *CFLAGS, *audioroute_includes, "-c", str(c), "-o", str(o)])
        objs.append(o)
    for name in lwip_recipe["SOURCES"]:
        c = lwip_source / "src" / name
        o = OBJ / ("lwip_" + name.replace("/", "_") + ".o")
        run(["clang", *CFLAGS, *lwip_includes, "-I", str(SRC / "net/lwip/libc"),
             "-I", str(SRC / "include"), "-c", str(c), "-o", str(o)])
        objs.append(o)

    for asm in sorted((SRC / "arch").glob("*.asm")) + sorted((SRC / "vm").glob("*.asm")) + [SRC / "probes" / "payload_blob.asm"]:
        o = OBJ / (asm.stem + ".o")
        run(["nasm", "-f", "elf32", "-I", str(ROOT) + "/", f"-DPAYLOAD_BIN='{payload}'",
             str(asm), "-o", str(o)], cwd=ROOT)
        objs.append(o)
    def kernel_cc(c: Path, o: Path, extra=()) -> None:
        run(["clang", *CFLAGS, *lwip_includes, "-I", str(SRC / "net/lwip/libc"),
             *(bear_recipe["includes"]() if c.name == "update_sign.c" else []),   # fx-ota: BearSSL headers
             *frame_flags(c), f'-DCIUKI_BUILD_ID="{bid}"', f'-DCIUKI_BUILD_HEX8="{bhex}"',
             f'-DCIUKI_VERSION="{version}"',
             f'-DCIUKI_VERSION_FULL="{full_version}"',
             f'-DCIUKI_PROC_PAYLOAD_BIN="{proc_payload}"',
             f'-DCIUKI_SIGNAL_PAYLOAD_BIN="{signal_payload}"',
             f'-DCIUKI_DESKTOP_PAYLOAD_BIN="{desktop_payload}"',
             f'-DCIUKI_FILES_PAYLOAD_BIN="{files_payload}"',
             f'-DCIUKI_AUDIO_PAYLOAD_BIN="{audio_payload}"',
             f'-DCIUKI_W32_EXE_BIN="{w32_core["exe"]}"',
             f'-DCIUKI_W32_LOADER_BIN="{w32_core["loader"]}"',
             f'-DCIUKI_W32_CORE_BASE={w32_core["base"]}u',
             f'-DCIUKI_W32_CORE_RESULT_RVA={w32_core["CoreResult"]}u',
             f'-DCIUKI_W32_CORE_RELEASE_RVA={w32_core["CoreRelease"]}u',
             f'-DCIUKI_SPLASH_BIN="{splash}"',
             f"-DCIUKI_BUILD_EPOCH={epoch}LL", f"-DCIUKI_BUILD_NUMBER={number}",
             f"-DCIUKI_BUILD_DIRTY={bdirty}", "-I", str(SRC / "include"),
             *extra, "-c", str(c), "-o", str(o)])

    for c in sorted(list((SRC / "core").glob("*.c")) + list((SRC / "lib").glob("*.c")) +
                    list((SRC / "arch").glob("*.c")) + list((SRC / "probes").glob("*.c")) +
                    list((SRC / "drivers").glob("*.c")) +
                    [SRC / "drivers/video" / name for name in ("registry.c", "addin.c", "panelprobe/panel_detect.c", "attempt.c", "swdib.c", "native.c", "batch.c",
                        "native_hw.c", "render3d.c", "render3d_scalar.c", "render3d_native.c", "render3d_transport.c", "intel2d/engine.c", "intel2d/driver.c",
                        "unichrome/engine.c", "unichrome/driver.c", "unichrome/unichrome3d.c", "unichrome/unichrome3d_state.c",
                        "unichrome/unichrome3d_backend.c", "unichrome/unichrome3d_probe.c", "unichrome/unichrome3d_owner.c", "unichrome/mesa_drm.c", "unichrome/mesa_owner.c", "sis/engine.c",
                        "sis/cursor.c", "sis/ddx.c", "sis/register.c", "sis/mesa_drm.c", "sis/mesa_owner.c", "sis/sis3d.c", "sis/sis3d_owner.c", "sis/sis315_3d_verify.c", "sis/sis315_3d_exec.c", "sis/sis315_3d_owner.c", "sis/sis315_3d_gl.c", "vmwaresvga/engine.c", "vmwaresvga/driver.c", "vmwaresvga/io.c", "vmwaresvga/ddx.c",
                        "vmwaresvga/vmwaresvga3d.c", "vmwaresvga/vmwaresvga3d_owner.c", "vmwaresvga/vmwgfx_owner.c", "mach64/engine.c", "mach64/driver.c", "mach64/ddx.c", "mach64/mach64_3d.c", "mach64/mach64_3d_owner.c", "mach64/mesa_owner.c", "mach64/mesa_platform.c",
                        "rage128/driver.c", "rage128/engine.c", "rage128/ddx.c", "rage128/rage3d.c", "rage128/mesa_drm.c", "rage128/mesa_owner.c", "rage128/mesa_cce.c", "rage128/mesa_platform.c", "cirrus/ddx.c", "cirrus/driver.c", "tdfx/driver.c", "tdfx/ddx.c", "tdfx/tdfx3d.c",
                        "tdfx/tdfx3d_experiment.c", "tdfx/tdfx3d_backend.c", "tdfx/tdfx3d_owner.c", "tdfx/tdfx3d_probe.c",
                        "tdfx/mesa_drm.c", "tdfx/mesa_owner.c", "tdfx/mesa_transport.c", "tdfx/mesa_platform.c", "s3legacy/engine.c",
                        "s3legacy/driver.c", "s3legacy/platform.c", "s3trio64/engine.c", "s3virge/driver.c", "s3virge/ddx.c",
                        "i810/memory.c", "i810/gtt_region.c")] +
                    # fx-voodoo12 round 2: the Voodoo Graphics/Voodoo2 owner and its binding
                    # (VOODOO.CKM). voodoo_hw.c is built only by the module's private recipe
                    # (drivers/video/voodoo/build.py, fx-tdfxfin part 5), never into VMM.ELF.
                    [SRC / "drivers/video/voodoo" / name for name in ("voodoo_verify.c", "voodoo_owner.c", "driver.c")] +
                    [SRC / "drivers/video/drm" / name for name in ("drm.c", "dri1_irq.c", "dri1_irq_kernel.c", "shared_map.c")] +
                    [SRC / "drivers/video/linuxdrm" / name for name in ("adapter.c", "kernel.c", "irq_kernel.c", "firmware_kernel.c", "agp_kernel.c", "stolen_kernel.c", "native_ddx.c", "native_vm_kernel.c")] +
                    [SRC / "drivers/video/xddx" / name for name in ("services.c", "agp_kernel.c", "vga_mode.c", "vgahw.c", "resources.c", "dri1.c")] +
                    [SRC / "drivers/video/s3savage" / name for name in ("register.c", "owner.c", "savage3d.c", "savage3d_owner.c", "mesa_drm.c", "platform.c", "engine_ddx.c")] +
                    [SRC / "drivers/video/radeon2d" / name for name in ("engine.c", "cursor.c", "driver.c", "radeon3d.c", "radeon3d_owner.c", "mesa_owner.c", "mesa_platform.c", "kms_vram.c", "kms_host.c", "kms_front.c", "kms_ddx.c", "kms_worker.c")] +
                    [SRC / "drivers/video/nv2d" / name for name in ("adapter.c", "engine.c", "hardware.c", "dma_hw.c", "rom.c", "mesa_owner.c", "mesa_platform.c")] +
                    [SRC / "drivers/video/riva128" / name for name in ("driver.c", "engine.c")] +
                    [SRC / "drivers/video/matrox" / name for name in ("engine.c", "driver.c", "ddx.c", "matrox3d.c", "matrox3d_owner.c", "mesa_drm.c", "mesa_dma.c", "mesa_owner.c")] +
                    [SRC / "drivers/video/trident" / name for name in ("ddx.c", "driver.c")] +
                    [SRC / "drivers/video/neomagic" / name for name in ("driver.c", "engine.c", "cursor.c")] +
                    [SRC / "drivers/video/chipshiqv" / name for name in ("hiqv_engine.c", "chipshiqv.c")] +
                    list((SRC / "fs").glob("*.c")) +
                    list((SRC / "usb").glob("*.c")) + list((SRC / "audio").glob("*.c")) + list((SRC / "proc").glob("*.c")) + list((SRC / "proc/win32").glob("*.c")) + list((SRC / "ndis").glob("*.c")) + list((SRC / "net").glob("*.c")) + list((SRC / "net/lwip").glob("*.c")) + list((SRC / "vm").glob("*.c"))):
        rel = c.relative_to(SRC).as_posix()
        if rel in MODULE_SOURCES:      # linked into <NAME>.CKM below (KM14 step 3), not into VMM.ELF
            continue
        o = OBJ / (c.parent.name + "_" + c.stem + ".o")
        kernel_cc(c, o)
        objs.append(o)
    # fx-kmod K2: the kernel's one X server (xddx/build.py link_server). Its
    # globals are the names the modules import (the library exports) plus the
    # server names the kernel's own objects reference, strong or weak: a
    # kernel-side entry such as the unload scan's xddx_references (xserver.c,
    # weak in fbdev.c) would otherwise be localized and dropped, and the weak
    # caller would silently skip it.
    # (A name another kernel object defines, such as the libc's strcmp, stays
    # the kernel's: the server's copy is localized. fx-vialand: only the
    # reviewed SERVER_KERNEL_SHARED names may be defined twice.)
    server_objects = xddx_server_objects(OBJ)
    server_defined = xddx_recipe["server_globals"](server_objects)
    kernel_defined = kernel_defined_symbols(objs)
    # fx-vialand (review r1 finding 6): one definition per name across the two.
    check_server_link_names(kernel_defined, server_defined, server_objects)
    server_keep = set(kmod["libraries"].get("xserver", [])) | \
        ((kernel_undefined(objs) - kernel_defined) & server_defined)
    if server_keep:
        server_obj = xddx_recipe["link_server"](run, server_objects, sorted(server_keep), OBJ / "xddx_server.o",
            allowed=xddx_recipe["ALLOWED_UNDEFINED"] | {"dri1_queue_seen", "dri1_queue_sleep",
                                                      "linuxdrm_kernel_platform"})
        check_server_provider_linked(server_obj)
        objs.append(server_obj)
        print(f"[build-kernel] xddx: one X server, {len(kmod['libraries'].get('xserver', []))} names exported to the "
              f"modules, {len(server_keep)} kept global, text/data/bss "
              f"{'/'.join(subprocess.check_output(['llvm-size', str(server_obj)], text=True).splitlines()[-1].split()[:3])}")
    # fx-kmod KM14 step 4/6: no built-in code names a module symbol, even weakly; the three
    # generated units (exports, schemas, manifest) join the kernel.
    import kmod_build  # noqa: PLC0415
    kmod_build.check_weak_references(kernel_weak_undefined(objs), kmod["modules"])
    kmod_build.check_scanners_defined(kmod["exports"], kernel_defined_symbols(objs))
    for c in kmod["generated"]:
        o = OBJ / ("kmodgen_" + c.stem + ".o")
        run(["clang", *CFLAGS, "-I", str(SRC / "include"), "-c", str(c), "-o", str(o)])
        objs.append(o)
    # fx-kmod K2: the staged whole modules (radeon KMS, i915, nouveau61) are
    # in RADEON.CKM, INTEL.CKM and NVIDIA.CKM (build_family_objects), never in
    # VMM.ELF. RADEON_KMS_LINK is retired (KM14); NOUVEAU61_LINK and I915_LINK
    # now say whether NVIDIA.CKM and INTEL.CKM carry their staged object.
    elf = OUT / "VMM.ELF"
    # .f1probes is append-only in the linker script. Its objects must follow
    # the acceptance table, rather than the source filenames. Keep the
    # dispatcher unchanged; each registration remains in its owning file.
    f1_order = {
        name: i for i, name in enumerate((
            "probes_registry_probe", "drivers_i8042_probe", "drivers_fbdev_probe",
            "drivers_ata_probe", "probes_fat_probes", "probes_safe_probe",
        ))
    }
    objs.sort(key=lambda obj: f1_order.get(obj.stem, -1))
    # The append-only F2 table follows its contract order. app-gate owns its
    # registration in its own translation unit and is deliberately last.
    f2_order = {
        name: i for i, name in enumerate((
            "probes_f2_probes_process", "probes_f2_probes_desktop",
            "probes_f2_probes_files", "probes_f2_probes_signals",
            "probes_f2_probes_app",
        ))
    }
    objs.sort(key=lambda obj: f2_order.get(obj.stem, -1))
    # f3-00 owns the first append-only F3 registration; f3-01 devices,
    # f3-02 video (vm-video, vm-window), f3-05 audio state, f3-04 DPMI and the f3-06
    # workloads (dos4gw, doom, doom-sound, wolf3d, vm-starve, quake) follow in the sweep order.
    objs.sort(key=lambda obj: {"probes_f3_probes_vm": 0, "probes_f3_probes_devices": 1,
                               "probes_f3_probes_video": 2, "probes_f3_probes_audio_state": 3,
                               "probes_f3_probes_dpmi": 4,
                               "probes_f3_probes_workloads": 5}.get(obj.stem, -1))
    # fx-isoresize: fail closed if a resizer library object re-enters this link.
    forbidden_resize = {n for n in kernel_defined_symbols(objs)
                        if n.startswith(("frp_", "ped_")) or n == "ciuki_fat32_reserved_sectors"}
    if forbidden_resize or any("fatresize_parted" in o.name for o in objs):
        raise SystemExit(f"GPL-3 FAT engine in kernel inputs: {sorted(forbidden_resize)}")
    run(["ld.lld", "-m", "elf_i386", "-T", str(SRC / "linker.ld"), "--no-undefined",
         "-Map", str(OUT / "VMM.map"), "-o", str(elf), *map(str, objs)])
    audit_boot_memory(elf)
    audit(elf)
    check_weak_resolved(elf, objs, xddx_recipe["server_globals"](server_objects))
    # KM7/KM14 step 6: the manifest section, read back with llvm-objcopy --dump-section.
    kmod_build.check_vmm_manifest(elf, kmod["manifest"], OUT)
    print(f"[build-kernel] .kmod_manifest verified in {elf.name}: {len(kmod['manifest'])} bytes, "
          f"{len(kmod['modules'])} module(s)")
    clock_record = {"utc_epoch": epoch, "kernel_sha256": hashlib.sha256(elf.read_bytes()).hexdigest(),
                    "version": version, "version_full": full_version, "version_display": read_version()["display"],
                    "build_number": number}
    (OUT / "build-clock.json").write_text(json.dumps(clock_record, indent=2) + "\n")
    size = elf.stat().st_size
    print(f"[build-kernel] {elf.relative_to(ROOT)} ({size} bytes), CiukiOS {version}, build {bid}")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
