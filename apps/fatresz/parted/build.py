"""GNU parted 3.6 FAT engine, linked only into apps/fatresz's native utility.
The upstream changes are listed in third_party/parted-fatresize/PORTING.md.
Host and native builds use the identical engine sources and private headers."""
# SPDX-License-Identifier: GPL-2.0-only
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
PARTED = ROOT / "third_party/parted-fatresize/libparted/fs/r"
HERE = Path(__file__).resolve().parent


def sources():
    files = sorted((PARTED / "fat").glob("*.c")) + [PARTED / "filesys.c", HERE / "ped_shim.c"]
    missing = [str(f) for f in files if not f.is_file()]
    if missing or len(files) < 11:
        raise SystemExit(f"parted FAT resizer: missing {missing}")
    return files


def includes():
    return ["-I", str(HERE / "libc"), "-I", str(HERE / "include"), "-I", str(PARTED / "fat")]


def flags():
    """Warnings upstream does not clear under -Wextra, for these files only:
    signed/unsigned comparisons, uint8_t strings passed to strcpy, and
    printf-style formats with mixed widths in diagnostic messages."""
    return ["-Wno-unused-parameter", "-Wno-sign-compare", "-Wno-pointer-sign", "-Wno-format"]


EXPORTS = ("frp_*", "ciuki_fat32_reserved_sectors")


def combine(run, objects, output, linker=("ld.lld", "-m", "elf_i386"), objcopy="llvm-objcopy"):
    """Link the objects relocatably and keep only the bridge seam global
    (as drivers/video/xddx/build.py combines the X.Org drivers)."""
    whole = output.with_suffix(".whole.o")
    run([*linker, "-r", "-o", str(whole), *map(str, objects)])
    run([objcopy, "--wildcard", *(f"--keep-global-symbol={name}" for name in EXPORTS), str(whole), str(output)])
    whole.unlink()
    return output
