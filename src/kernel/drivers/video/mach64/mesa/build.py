"""fx-gap61 (G5): the drm.git mach64 DRI1 module port (docs/validation/fx-mesamach64.md).

The upstream files in third_party/linux-dri1-drm/mach64 (libdrm-2.4.14
shared-core: mach64_dma.c, mach64_state.c, mach64_irq.c) are compiled
unmodified against the Linux DRM service header of include/
(ciuki_mach64_linux.h); port.c implements those services and the client
instance. Everything is linked into one relocatable object that exports only
mach64_mesa_* (mach64_mesa.h). linux-core/mach64_drv.c (Linux PCI/module
registration) stays vendored and is not compiled, as for the other families."""
# SPDX-License-Identifier: MIT
from pathlib import Path

ROOT = Path(__file__).resolve().parents[6]
HERE = Path(__file__).resolve().parent
UPSTREAM_DIR = ROOT / "third_party/linux-dri1-drm/mach64"
UPSTREAM = [UPSTREAM_DIR / n for n in ("mach64_dma.c", "mach64_state.c", "mach64_irq.c")]


def sources():
    files = [HERE / "port.c", *UPSTREAM]
    missing = [str(f) for f in files if not f.is_file()]
    if missing:
        raise SystemExit(f"mach64 DRI1 port: missing {missing}")
    return files


def includes():
    return ["-I", str(HERE / "include"), "-I", str(HERE), "-I", str(UPSTREAM_DIR)]


def flags():
    """Warnings the unmodified upstream sources do not clear under the
    kernel's -Wall -Wextra -Werror (Linux built them without -Wextra):
    signed/unsigned comparisons, unused static helpers and set-but-unused
    debug locals. (fx-legacydrm: mach64_irq.c now runs on the shared DRI1
    core through the port's device instance.)"""
    return ["-Wno-sign-compare", "-Wno-unused-function", "-Wno-unused-variable",
            "-Wno-unused-but-set-variable"]


EXPORTS = ("mach64_mesa_*",)


def combine(run, objects, output, linker=("ld.lld", "-m", "elf_i386"), objcopy="llvm-objcopy"):
    """Relocatable link; only the seam stays global (as drivers/agp)."""
    whole = output.with_suffix(".whole.o")
    run([*linker, "-r", "-o", str(whole), *map(str, objects)])
    run([objcopy, "--wildcard", *(f"--keep-global-symbol={name}" for name in EXPORTS), str(whole), str(output)])
    whole.unlink()
    return output
