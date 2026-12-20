"""fx-agpport: the Linux v6.1.100 agpgart port (docs/validation/fx-agpport.md).

The upstream files in third_party/linux-agpgart are compiled unmodified
against the Linux service headers of include/ (ciuki_linux.h) and linked with
linux_port.c into one relocatable object. Only the ciuki_agp_* seam of
include/ciuki/agp.h stays global; the kernel platform is drivers/agpgart.c."""
# SPDX-License-Identifier: GPL-2.0-only
from pathlib import Path

ROOT = Path(__file__).resolve().parents[4]
HERE = Path(__file__).resolve().parent
LINUX = ROOT / "third_party/linux-agpgart"
UPSTREAM = [LINUX / "drivers/char/agp" / n for n in
            ("backend.c", "generic.c", "isoch.c", "ati-agp.c", "intel-agp.c", "intel-gtt.c", "nvidia-agp.c",
             "via-agp.c")] + \
           [LINUX / "drivers/gpu/drm/drm_agpsupport.c"]


def sources():
    files = [*UPSTREAM, HERE / "linux_port.c"]
    missing = [str(f) for f in files if not f.is_file()]
    if missing:
        raise SystemExit(f"agpgart port: missing {missing}")
    return files


def includes():
    return ["-I", str(HERE / "include"), "-I", str(LINUX / "include"),
            "-I", str(LINUX / "arch/x86/include"), "-I", str(ROOT / "src/kernel/include")]


def flags():
    """Warnings the unmodified upstream sources do not clear under the
    kernel's -Wall -Wextra -Werror (Linux builds them with -Wno-sign-compare
    and without -Wextra): signed/unsigned comparisons, unused statics of the
    retained PM/frontend paths, missing field initializers in tables."""
    return ["-Wno-unused-parameter", "-Wno-sign-compare", "-Wno-unused-function",
            "-Wno-unused-variable", "-Wno-missing-field-initializers", "-Wno-unused-but-set-variable",
            "-Wno-pointer-sign", "-Wno-int-to-pointer-cast", "-Wno-pointer-to-int-cast",
            "-Wno-gnu-variable-sized-type-not-at-end", "-Wno-unused-const-variable",
            "-Wno-initializer-overrides", "-Wno-implicit-fallthrough"]


EXPORTS = ("ciuki_agp_*",)


def combine(run, objects, output, linker=("ld.lld", "-m", "elf_i386"), objcopy="llvm-objcopy"):
    """Relocatable link; only the seam stays global (as fs/fatresize)."""
    whole = output.with_suffix(".whole.o")
    run([*linker, "-r", "-o", str(whole), *map(str, objects)])
    run([objcopy, "--wildcard", *(f"--keep-global-symbol={name}" for name in EXPORTS), str(whole), str(output)])
    whole.unlink()
    return output
