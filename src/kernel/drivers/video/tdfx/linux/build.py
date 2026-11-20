"""fx-gap61 (G5): the Linux v6.2 tdfx DRM module (docs/validation/fx-mesatdfx.md).

third_party/linux-dri1-drm/tdfx/tdfx_drv.c is compiled unmodified against the
private Linux service headers of include/ (ciuki_tdfx_linux.h); mesa_linux.c
is its glue. Both are linked into one relocatable object that exports only
tdfx_linux_* (as drivers/agp and radeon2d/mesa)."""
# SPDX-License-Identifier: MIT
from pathlib import Path

ROOT = Path(__file__).resolve().parents[6]
HERE = Path(__file__).resolve().parent
LINUX = ROOT / "third_party/linux-dri1-drm/tdfx"


def sources():
    files = [LINUX / "tdfx_drv.c", HERE / "mesa_linux.c"]
    missing = [str(f) for f in files if not f.is_file()]
    if missing:
        raise SystemExit(f"tdfx DRM module: missing {missing}")
    return files


def includes():
    return ["-I", str(HERE / "include"), "-I", str(HERE), "-I", str(LINUX)]


def flags():
    """Linux builds tdfx_drv.c without -Wextra: its id table ends with the
    partial terminator {0, 0, 0} (drm_pciids.h tdfx_PCI_IDS)."""
    return ["-Wno-unused-parameter", "-Wno-missing-field-initializers"]


EXPORTS = ("tdfx_linux_device", "tdfx_linux_version")


def combine(run, objects, output, linker=("ld.lld", "-m", "elf_i386"), objcopy="llvm-objcopy"):
    whole = output.with_suffix(".whole.o")
    run([*linker, "-r", "-o", str(whole), *map(str, objects)])
    run([objcopy, *(f"--keep-global-symbol={name}" for name in EXPORTS), str(whole), str(output)])
    whole.unlink()
    return output
