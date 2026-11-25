"""xddx: how a DDX port is compiled and linked into the kernel.

A port's driver recipe (for example drivers/video/s3virge/build.py) names its
unmodified upstream sources, its port sources and its include directories;
this module adds the shared X server service layer and produces ONE
relocatable object per driver whose only global symbols are that driver's
port interface. The X server names (xf86Screens, vgaHWInit, ...), driver
statics and the soft-float run-time names (__adddf3, ...) therefore stay
private to each driver: several ported DDX drivers link side by side, and no
other kernel code can start using floating point by accident."""
# SPDX-License-Identifier: GPL-2.0-only
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[4]
XSERVER = ROOT / "third_party/xorg-server-headers"
# Opt-in shared math composition, using the SDK's exact newlib pin. This is
# not part of SHARED: existing driver objects retain their source inventories.
LIBM = ROOT / 'third_party/newlib-ddx-libm'
MATH_SOURCES = tuple(LIBM / 'ciuki/gen' / n for n in (
    's_floor.c', 's_ceil.c', 's_fabs.c', 'sf_frexp.c', 's_lrint.c', 's_rint.c',
    's_sin.c', 's_cos.c', 'e_log.c', 'e_pow.c', 'e_fmod.c', 'e_rem_pio2.c',
    'k_rem_pio2.c', 'k_sin.c', 'k_cos.c', 's_scalbn.c', 's_copysign.c', 'e_sqrt.c'))
MATH_NAMES = ('floor', 'ceil', 'fabs', 'frexpf', 'lrint', 'rint', 'sin', 'cos',
              'log', 'pow', 'fmod', 'scalbn', 'copysign')
SHARED = (HERE / "xserver.c", HERE / "server.c", HERE / "softfloat.c",
          XSERVER / "src/vgaHW.c", XSERVER / "src/xaaROP.c")
# What a driver's combined object may leave undefined: the kernel's C
# library subset, 64-bit division and the stack protector.
ALLOWED_UNDEFINED = {"memcpy", "memmove", "memset", "memcmp", "strlen",
                     "__divdi3", "__udivdi3", "__moddi3", "__umoddi3",
                     "__stack_chk_fail", "__stack_chk_guard"}


def sources(driver_sources, shared=SHARED):
    """The native profile uses SHARED; the firmware profile includes its
    services and VBE views in its translation unit, plus this soft runtime."""
    files = [*driver_sources, *shared]
    missing = [str(f) for f in files if not Path(f).is_file()]
    if missing:
        raise SystemExit(f"xddx: missing {missing}")
    return files


def includes(driver_dirs, freestanding=True):
    """Header search: the driver port's own directories first (its config.h),
    the C library subset (freestanding builds only), the X server service
    shim, the unmodified X server headers."""
    dirs = [*driver_dirs] + ([HERE / "include/libc"] if freestanding else []) + [
        HERE / "include", XSERVER / "include", HERE]
    return [arg for d in dirs for arg in ("-I", str(d))]


def flags(frame_limit):
    """The drivers' dialect and configuration macros. Upstream is not
    warning-clean under the kernel's -Wall -Wextra -Werror; the stack frame
    bound stays an error."""
    return ["-std=gnu99", "-Wno-everything", f"-Wframe-larger-than={frame_limit}",
            "-Werror=frame-larger-than", "-DHAVE_CONFIG_H", "-DHAVE_XORG_CONFIG_H"]


def combine(run, objects, output, exports, linker=("ld.lld", "-m", "elf_i386")):
    """Link the objects relocatably and keep only `exports` (a wildcard) global."""
    whole = output.with_suffix(".whole.o")
    run([*linker, "-r", "-o", str(whole), *map(str, objects)])
    run(["llvm-objcopy", "--wildcard", f"--keep-global-symbol={exports}", str(whole), str(output)])
    whole.unlink()
    return output
