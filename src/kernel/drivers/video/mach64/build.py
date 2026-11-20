"""fx-gap61 (mach64ddx): the X.Org Mach64 DDX the kernel links.

third_party/xf86-video-mach64-6.9.7 holds the unmodified upstream driver
(upstream/) and what is specific to it in the CiukiOS port (ciuki/). The
sources are the mach64_drv_la_SOURCES of upstream src/Makefile.am for an
i386 host with XAA (ATIMISC_CPIO and ATIMISC_DGA sources included; no DRI,
no EXA: see ../../../../../third_party/xf86-video-mach64-6.9.7/PATCHES.md).
atipreinit.c, atilock.c, aticonsole.c and atimode.c are compiled from their
generated views ciuki/gen/<file> (exact-match changes, PATCHES.md items 3, 12
and 13). The X server side is the shared
xddx layer (../xddx, third_party/xorg-server-headers); ../xddx/build.py
compiles everything with the kernel's code-generation flags into one object
exporting only m64_port_*. Shared with tests/host/test_mach64_ddx.py.
(drivers/video/mach64/mesa/build.py is the separate DRI1 module recipe.)"""
# SPDX-License-Identifier: GPL-2.0-only
import runpy
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[4]
DDX = ROOT / "third_party/xf86-video-mach64-6.9.7"
XDDX = runpy.run_path(str(HERE.parent / "xddx/build.py"))
# upstream src/Makefile.am mach64_drv_la_SOURCES, in its order, then the
# i386 ATIMISC_CPIO_SOURCES and ATIMISC_DGA_SOURCES.
UPSTREAM = ("atibus.c", "atichip.c", "atiprobe.c", "atividmem.c", "atiadjust.c", "aticlock.c", "aticonfig.c",
            "aticonsole.c", "atidac.c", "atidsp.c", "atii2c.c", "atilock.c", "atimach64.c", "atimach64accel.c",
            "atimach64cursor.c", "atimach64i2c.c", "atimach64io.c", "atimach64xv.c", "atimode.c", "atipreinit.c",
            "atiprint.c", "atirgb514.c", "atiscreen.c", "atituner.c", "atiutil.c", "ativalid.c", "atiload.c",
            "atimisc.c", "atimach64probe.c", "ativga.c", "ativgaio.c", "atibank.c", "atiwonder.c",
            "atiwonderio.c", "atidga.c")
GENERATED = ("atipreinit.c", "atilock.c", "aticonsole.c", "atimode.c")  # ciuki/generate.py views
PORT = ("m64_port.c",)
EXPORTS = "m64_port_*"
ALLOWED_UNDEFINED = XDDX["ALLOWED_UNDEFINED"]


def sources():
    files = []
    for name in UPSTREAM:
        files.append(DDX / ("ciuki/gen" if name in GENERATED else "upstream/src") / name)
    return XDDX["sources"](files + [DDX / "ciuki" / n for n in PORT])


def includes(freestanding=True):
    return XDDX["includes"]([DDX / "ciuki", DDX / "upstream/src"], freestanding)


def flags(frame_limit):
    return XDDX["flags"](frame_limit)


def combine(run, objects, output):
    return XDDX["combine"](run, objects, output, EXPORTS)
