"""fx-gap61 (G5): the Linux v4.4 DRI1 radeon module port (docs/validation/fx-gap61-gpufam.md).

The upstream files in third_party/linux-dri1-drm/radeon are compiled
unmodified against the Linux service headers of include/ (ciuki_radeon_linux.h).
verifier.c includes radeon_state.c and transport.c includes radeon_cp.c (their
static handlers are the port's entry points); radeon_mem.c, radeon_irq.c,
drm_buffer.c and ati_pcigart.c are their own units. Everything is linked into
one relocatable object that exports only radeon_mesa_* (radeon_mesa.h)."""
# SPDX-License-Identifier: GPL-2.0-only
from pathlib import Path

ROOT = Path(__file__).resolve().parents[6]
HERE = Path(__file__).resolve().parent
LINUX = ROOT / "third_party/linux-dri1-drm/radeon"
UPSTREAM = [LINUX / n for n in ("radeon_mem.c", "radeon_irq.c", "drm_buffer.c", "ati_pcigart.c")]


def sources():
    files = [HERE / "port.c", HERE / "verifier.c", HERE / "transport.c", *UPSTREAM]
    missing = [str(f) for f in files if not f.is_file()]
    if missing:
        raise SystemExit(f"radeon DRI1 port: missing {missing}")
    return files


def includes():
    return ["-I", str(HERE / "include"), "-I", str(HERE), "-I", str(LINUX)]


def flags():
    """Warnings the unmodified upstream sources do not clear under the
    kernel's -Wall -Wextra -Werror (Linux builds them without -Wextra and
    with -Wno-sign-compare): signed/unsigned comparisons, unused statics of
    the retained ioctl table and R300/R600 paths, partial initializers."""
    return ["-Wno-unused-parameter", "-Wno-sign-compare", "-Wno-unused-function",
            "-Wno-unused-variable", "-Wno-missing-field-initializers", "-Wno-unused-but-set-variable",
            "-Wno-implicit-fallthrough", "-Wno-pointer-sign", "-Wno-unused-const-variable",
            "-Wno-unused-label"]


EXPORTS = ("radeon_mesa_*",)


def combine(run, objects, output, linker=("ld.lld", "-m", "elf_i386"), objcopy="llvm-objcopy"):
    """Relocatable link; only the seam stays global (as drivers/agp)."""
    whole = output.with_suffix(".whole.o")
    run([*linker, "-r", "-o", str(whole), *map(str, objects)])
    run([objcopy, "--wildcard", *(f"--keep-global-symbol={name}" for name in EXPORTS), str(whole), str(output)])
    whole.unlink()
    return output
