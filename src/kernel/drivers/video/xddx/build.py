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
# The one libm of the DDX ports (fx-xddxinteg round 2, lead decision): newlib
# 4.5.0.20241231 fdlibm, imported once (third_party/newlib-xddx-math).
MATH = ROOT / "third_party/newlib-xddx-math/upstream/newlib/libm"
# One instance of each X server module per port (fx-xddxinteg): the I2C
# protocol, the DDC readers/EDID parser/printer/properties (ddc.c), the EDID,
# CVT and GTF mode policy (monitor.c), CRTC/output dispatch (crtc.c), EXA
# registration (exa.c), the linear offscreen manager (fbman.c), the AGP
# ledger (agp.c), the DDC-only VBE broker (native_ddc.c over the native_vbe.c
# view), CPU object lifetimes (objects.c with the pinned DIX privates,
# callbacks and FB/MI pixmap views), the MI region and XVideo clip views and
# the native vgaHW view; see PATCHES.md for every generated adaptation.
SHARED = (HERE / "xserver.c", HERE / "server.c", HERE / "softfloat.c", HERE / "crtc.c",
          HERE / "i2c.c", HERE / "ddc.c", HERE / "properties.c", HERE / "monitor.c",
          HERE / "exa.c", HERE / "fbman.c", HERE / "agp.c", HERE / "native_ddc.c", HERE / "objects.c",
          XSERVER / "ciuki/native_xvclip.c", XSERVER / "ciuki/native_regions.c", XSERVER / "ciuki/native_region16.c",
          XSERVER / "ciuki/native_privates.c", XSERVER / "ciuki/native_callbacks.c",
          XSERVER / "ciuki/native_pixmap.c", XSERVER / "ciuki/native_fbpixmap.c", XSERVER / "ciuki/native_mipixmap.c",
          XSERVER / "ciuki/native_vbe.c",
          XSERVER / "ciuki/gen/vgaHW.c", XSERVER / "src/xaaROP.c",
          HERE / "math/rint.c")  # newlib s_rint.c as xddx_rint: GTF in monitor.c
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


def libm():
    """pow, sin, cos and their newlib kernels (e_sqrt, e_rem_pio2, k_*,
    s_floor, s_scalbn) for a port whose driver calls them (Trident, SiS).
    rint is in SHARED; log is Intel's (math/e_log.c + xddx/math/log.c);
    fabs and copysign are the compiler's exact builtins (libc/math.h)."""
    return ([p for p in sorted((MATH / "math").glob("*.c")) if p.name not in ("s_fabs.c", "e_log.c")] +
            [MATH / "common/s_scalbn.c", HERE / "math/pow.c"])


def includes(driver_dirs, freestanding=True):
    """Header search: the driver port's own directories first (its config.h),
    the C library subset (freestanding builds only), the X server service
    shim, the unmodified X server headers, then the newlib math headers
    (fdlibm.h and the xddx/math/include shims; searched last, so no port
    header is shadowed)."""
    dirs = [*driver_dirs] + ([HERE / "include/libc"] if freestanding else []) + [
        HERE / "include", XSERVER / "include", XSERVER / "ciuki", HERE, HERE / "math/include", MATH / "common"]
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
