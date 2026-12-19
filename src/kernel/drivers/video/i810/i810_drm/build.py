"""fx-intelops round 3 item 3: the whole Linux v6.1.100 i810 DRM module
(docs/design/i810-drm-complete.md).

module.c includes third_party/linux-dri1-drm/i810/i810_dma.c and i810_drv.c
in their Linux branch (DMA buffer freelist, LP ring dispatch, SAREA state
verification, page flip, overlay, XvMC batch, lifecycle) and adds the
registration replacement; services.c implements the Linux services and the
legacy DRM core of include/ciuki_i810_linux.h over the owner platform
(ci810_drm.h). Both are linked into one relocatable object exporting only
ci810_*: the Linux names (drm_open, vm_mmap, udelay, ...) stay local, so
they never meet the other whole-module ports in a module link."""
# SPDX-License-Identifier: MIT
from pathlib import Path

ROOT = Path(__file__).resolve().parents[6]
HERE = Path(__file__).resolve().parent
UPSTREAM = ROOT / "third_party/linux-dri1-drm/i810"


def sources():
    files = [HERE / "module.c", HERE / "services.c"]
    needed = [*files, UPSTREAM / "i810_dma.c", UPSTREAM / "i810_drv.c", UPSTREAM / "i810_drv.h",
              UPSTREAM / "i810_drm.h", ROOT / "third_party/linux-dri1-drm/via/drm_pciids.h"]
    missing = [str(f) for f in needed if not f.is_file()]
    if missing:
        raise SystemExit(f"i810 DRM module: missing {missing}")
    return files


def includes():
    return ["-I", str(HERE / "include")]


def flags():
    """module.c silences, around the upstream includes only, the warnings the
    unmodified Linux source does not clear under -Wall -Wextra -Werror (Linux
    builds it without -Wextra); nothing is needed for the whole unit. The
    upstream files are compiled without CIUKI_DRM_PORT (their Linux branch)."""
    return []


EXPORTS = ("ci810_*",)


def combine(run, objects, output, linker=("ld.lld", "-m", "elf_i386"), objcopy="llvm-objcopy"):
    """Relocatable link; only the ci810_* seam stays global (as via_drm)."""
    whole = output.with_suffix(".whole.o")
    run([*linker, "-r", "-o", str(whole), *map(str, objects)])
    run([objcopy, "--wildcard", *(f"--keep-global-symbol={name}" for name in EXPORTS), str(whole), str(output)])
    whole.unlink()
    return output
