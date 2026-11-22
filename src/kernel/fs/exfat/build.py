"""fx-usbstick: the Linux v6.12.118 exFAT port (build/codex/usbstick-exfat-notes.md).

The upstream files in third_party/linux-exfat (fs/exfat and fs/nls/nls_base.c)
are compiled unmodified against the Linux service headers of include/
(ciuki_exfat_linux.h) and linked with linux_port.c and the fs_ro adapter
exfat_glue.c into one relocatable object. Only exfat_ops (fs_ro.h) stays
global; the media path is the shared block cache (fs/cache.c)."""
# SPDX-License-Identifier: GPL-2.0-only
from pathlib import Path

ROOT = Path(__file__).resolve().parents[4]
HERE = Path(__file__).resolve().parent
LINUX = ROOT / "third_party/linux-exfat"
UPSTREAM = [LINUX / "fs/exfat" / n for n in ("inode.c", "namei.c", "dir.c", "super.c", "fatent.c", "cache.c", "nls.c",
                                              "misc.c", "file.c", "balloc.c")] + [LINUX / "fs/nls/nls_base.c"]
PORT = [HERE / "linux_port.c"]
GLUE = [HERE / "exfat_glue.c"]


def sources():
    files = [*UPSTREAM, *PORT, *GLUE]
    missing = [str(f) for f in files if not f.is_file()]
    if missing:
        raise SystemExit(f"exfat port: missing {missing}")
    return files


def linux_side(source):
    """The upstream files and linux_port.c see only the Linux service headers;
    exfat_glue.c sees only the CiukiOS headers (fs_port.h's <stddef.h> wchar_t
    collides with include/linux/nls.h)."""
    return Path(source) not in GLUE


def includes(source=None):
    if source is not None and not linux_side(source):
        return ["-I", str(ROOT / "src/kernel/include"), "-I", str(ROOT / "src/kernel/fs")]
    return ["-I", str(HERE / "include"), "-I", str(LINUX / "include"), "-I", str(LINUX / "fs/exfat")]


def flags(source=None):
    """Warnings the unmodified upstream sources do not clear under the
    kernel's -Wall -Wextra -Werror (Linux builds them with -Wno-sign-compare,
    -Wno-address-of-packed-member and without -Wextra): signed/unsigned
    comparisons, missing field initializers in the parameter tables, the
    addresses of packed on-disk fields (exfat_raw.h; the fields are 2-byte
    aligned in the 32-byte entries), unused module functions. Linux's own
    code-generation flags for these files (top-level Makefile KBUILD_CFLAGS):
    signed overflow wraps, null checks are kept. -ffreestanding (already in
    the kernel CFLAGS) keeps host builds off the C library headers."""
    if source is not None and not linux_side(source):
        return []
    return ["-ffreestanding", "-fno-strict-overflow", "-fno-delete-null-pointer-checks", "-Wno-sign-compare", "-Wno-unused-function",
            "-Wno-missing-field-initializers", "-Wno-pointer-sign", "-Wno-unused-but-set-variable",
            "-Wno-implicit-fallthrough", "-Wno-unused-variable", "-Wno-address-of-packed-member"]


EXPORTS = ("exfat_ops",)


def combine(run, objects, output, linker=("ld.lld", "-m", "elf_i386"), objcopy="llvm-objcopy"):
    """Relocatable link; only the seam stays global (as usb/hid_linux)."""
    whole = output.with_suffix(".whole.o")
    run([*linker, "-r", "-o", str(whole), *map(str, objects)])
    run([objcopy, *(f"--keep-global-symbol={name}" for name in EXPORTS), str(whole), str(output)])
    whole.unlink()
    return output
