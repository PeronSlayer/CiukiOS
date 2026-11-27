"""fx-viadrm: the whole Linux v6.1.100 VIA DRM module (docs/design/via-drm-complete.md).

module.c includes third_party/linux-dri1-drm/via/via_dri1.c in its Linux
branch (AGP ring, IRQ/vblank, PCI DMA blit, XvMC futex, lifecycle) and adds
the registration replacement; services.c implements the Linux services of
include/ciuki_via_linux.h over the owner platform (uc_via_drm.h). Both are
linked into one relocatable object exporting only uc_via_*: the Linux names
(capable, drm_open, dma_map_page, ...) stay local, so they never meet the
other whole-module ports (agp, radeon, nouveau, mach64, tdfx) in the kernel
link. The client PIO port (../mesa_drm.c, uc_mesa_*) is a separate object."""
# SPDX-License-Identifier: MIT
from pathlib import Path

ROOT = Path(__file__).resolve().parents[6]
HERE = Path(__file__).resolve().parent
UPSTREAM = ROOT / "third_party/linux-dri1-drm/via"


def sources():
    files = [HERE / "module.c", HERE / "services.c"]
    missing = [str(f) for f in [*files, UPSTREAM / "via_dri1.c", UPSTREAM / "drm_pciids.h"] if not f.is_file()]
    if missing:
        raise SystemExit(f"VIA DRM module: missing {missing}")
    return files


def includes():
    return ["-I", str(HERE / "include")]


def flags():
    """module.c silences, around the upstream include only, the warnings the
    unmodified Linux source does not clear under -Wall -Wextra -Werror (Linux
    builds it without -Wextra); nothing is needed for the whole unit."""
    return []


EXPORTS = ("uc_via_*",)


def combine(run, objects, output, linker=("ld.lld", "-m", "elf_i386"), objcopy="llvm-objcopy"):
    """Relocatable link; only the uc_via_* seam stays global (as drivers/agp)."""
    whole = output.with_suffix(".whole.o")
    run([*linker, "-r", "-o", str(whole), *map(str, objects)])
    run([objcopy, "--wildcard", *(f"--keep-global-symbol={name}" for name in EXPORTS), str(whole), str(output)])
    whole.unlink()
    return output
