"""fx-usbstick round 4: the exfatprogs 1.4.5 mkfs.exfat port
(third_party/exfatprogs/README.md).

mkfs/mkfs.c and mkfs/upcase.c (the mkfs.exfat program) and the lib/ files of
libexfat.a (libexfat.c, exfat_fs.c, exfat_dir.c, utils.c, crc.c) are compiled
unmodified, as exfatprogs' own mkfs/Makefile.am and lib/Makefile.am do
(-include config.h -I include -fno-common), against the freestanding C
library of libc/ (ciuki_mkfs_libc.h), and linked with the run-time port.c into
one relocatable object. Only the bridge (../exfat_mkfs_bridge.h) stays
global: exfat_mkfs_run and exfat_mkfs_leaked_blocks. mkfs.c's main() is
compiled as exfat_mkfs_main, the one difference from the upstream build."""
# SPDX-License-Identifier: GPL-2.0-only
from pathlib import Path

ROOT = Path(__file__).resolve().parents[5]
HERE = Path(__file__).resolve().parent
EXFATPROGS = ROOT / "third_party/exfatprogs"
UPSTREAM = [EXFATPROGS / "mkfs" / n for n in ("mkfs.c", "upcase.c")] + \
    [EXFATPROGS / "lib" / n for n in ("libexfat.c", "exfat_fs.c", "exfat_dir.c", "utils.c", "crc.c")]
PORT = [HERE / "port.c"]


def sources():
    files = [*UPSTREAM, *PORT]
    missing = [str(f) for f in files if not f.is_file()]
    if missing:
        raise SystemExit(f"exfatprogs mkfs port: missing {missing}")
    return files


def includes(source=None):
    return ["-I", str(HERE / "libc"), "-I", str(EXFATPROGS / "include"), "-I", str(EXFATPROGS / "mkfs")]


def flags(source=None):
    """exfatprogs builds with -Wall only (configure.ac AM_CFLAGS); the
    warnings the unmodified files do not clear under the kernel's -Wextra
    -Werror are relaxed for them: signed/unsigned comparisons, missing field
    initializers ({0} of struct arrays), unused parameters, the addresses of
    packed on-disk fields, string-literal arguments to char pointers, sign
    conversions of pointers. -ffreestanding keeps host builds off the C
    library headers. -std=gnu17: exfatprogs is GNU C (typeof in list.h), the
    compiler's default dialect for it upstream."""
    out = ["-std=gnu17", "-ffreestanding", "-fno-common", "-include", str(HERE / "libc/config.h"),
           "-Wno-sign-compare", "-Wno-missing-field-initializers", "-Wno-unused-parameter",
           "-Wno-address-of-packed-member", "-Wno-pointer-sign", "-Wno-unused-function"]
    if source is not None and Path(source) == EXFATPROGS / "mkfs/mkfs.c":
        out.append("-Dmain=exfat_mkfs_main")
    return out


EXPORTS = ("exfat_mkfs_run", "exfat_mkfs_leaked_blocks")


def combine(run, objects, output, linker=("ld.lld", "-m", "elf_i386"), objcopy="llvm-objcopy"):
    """Relocatable link; only the bridge stays global (as fs/exfat/build.py)."""
    whole = output.with_suffix(".whole.o")
    run([*linker, "-r", "-o", str(whole), *map(str, objects)])
    run([objcopy, *(f"--keep-global-symbol={name}" for name in EXPORTS), str(whole), str(output)])
    whole.unlink()
    return output
