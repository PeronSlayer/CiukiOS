"""fx-usbhid: the Linux v6.12 HID core port (docs/validation/fx-usbhid.md).

The upstream files in third_party/linux-hid are compiled unmodified against
the Linux service headers of include/ (ciuki_hid_linux.h) and linked with
linux_port.c into one relocatable object. Only the ciuki_hid_* seam of
include/ciuki/hid_linux.h stays global; the transport is usb/usb_hid.c and
the kernel services are usb/hid_platform.c."""
# SPDX-License-Identifier: GPL-2.0-only
from pathlib import Path

ROOT = Path(__file__).resolve().parents[4]
HERE = Path(__file__).resolve().parent
LINUX = ROOT / "third_party/linux-hid"
UPSTREAM = [LINUX / "drivers/hid" / n for n in ("hid-core.c", "hid-input.c", "hid-generic.c", "hid-quirks.c")]


def sources():
    files = [*UPSTREAM, HERE / "linux_port.c"]
    missing = [str(f) for f in files if not f.is_file()]
    if missing:
        raise SystemExit(f"usb hid port: missing {missing}")
    return files


def includes():
    return ["-I", str(HERE / "include"), "-I", str(LINUX / "include"), "-I", str(LINUX / "include/uapi"),
            "-I", str(ROOT / "src/kernel/include")]


def flags():
    """Warnings the unmodified upstream sources do not clear under the
    kernel's -Wall -Wextra -Werror (Linux builds them with -Wno-sign-compare
    and without -Wextra): signed/unsigned comparisons, unused module
    init/exit functions, missing field initializers in the ID tables, plain
    char against u8 buffers, the redefinitions hid.h makes of the generic
    module and pr_fmt macros. Linux's own code-generation flags for these
    files (top-level Makefile KBUILD_CFLAGS): signed overflow wraps, null
    checks are kept."""
    return ["-fno-strict-overflow", "-fno-delete-null-pointer-checks", "-Wno-unused-parameter", "-Wno-sign-compare", "-Wno-unused-function",
            "-Wno-missing-field-initializers", "-Wno-pointer-sign", "-Wno-unused-but-set-variable",
            "-Wno-implicit-fallthrough", "-Wno-unused-variable", "-Wno-macro-redefined",
            "-Wno-initializer-overrides", "-Wno-unused-const-variable", "-Wno-gnu-variable-sized-type-not-at-end",
            "-Wno-shift-negative-value", "-Wno-type-limits"]


EXPORTS = ("ciuki_hid_create", "ciuki_hid_report", "ciuki_hid_set_leds", "ciuki_hid_classes", "ciuki_hid_report_bytes",
           "ciuki_hid_destroy")


def combine(run, objects, output, linker=("ld.lld", "-m", "elf_i386"), objcopy="llvm-objcopy"):
    """Relocatable link; only the seam stays global (as drivers/agp)."""
    whole = output.with_suffix(".whole.o")
    run([*linker, "-r", "-o", str(whole), *map(str, objects)])
    run([objcopy, *(f"--keep-global-symbol={name}" for name in EXPORTS), str(whole), str(output)])
    whole.unlink()
    return output
