"""fx-svga round 2: the X.Org VMware DDX (xf86-video-vmware 13.4.0, legacy
path) the kernel will link.

third_party/xf86-video-vmware-13.4.0 holds the unmodified release (upstream/)
and what is specific to the CiukiOS port (ciuki/). The sources are the
vmware_drv_la_SOURCES of upstream src/Makefile.am:37-64 in its order, built
without BUILD_VMWGFX (no libdrm, no xatracker: configure.ac:116-128 and
:151-153 never define it, so vmware_bootstrap.c:232-258 and :296-300 hook
the legacy path); vmware.c is compiled from
its generated view ciuki/gen/vmware.c (exact-match insertions, PATCHES.md
items 5-7). The X server side is the shared xddx layer (../../xddx,
third_party/xorg-server-headers); ../../xddx/build.py compiles everything with
the kernel's code-generation flags into one object exporting only
vmware_port_*. Shared with tests/host/test_vmware_ddx.py.

fx-svga round 3 (lead decision S11.3, "the DDX everywhere"): linked by
scripts/build_kernel.py as vmwaresvga_ddxport.o; drivers/video/vmwaresvga/
ddx.c maps the display events onto it and driver.c makes it the SVGA II 2D
owner (docs/design/f7-family-vmware-svga3d.md S3, S9; build/codex/
svga-r3-ddx.md until merged)."""
# SPDX-License-Identifier: GPL-2.0-only
import runpy
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[5]
DDX = ROOT / "third_party/xf86-video-vmware-13.4.0"
XDDX = runpy.run_path(str(HERE.parents[1] / "xddx/build.py"))
# upstream src/Makefile.am vmware_drv_la_SOURCES (.c files, in its order).
UPSTREAM = ("bits2pixels.c", "vmware.c", "vmwarecurs.c", "vmwarectrl.c", "vmwarexinerama.c", "vmwarevideo.c",
            "vmwaremodes.c", "vmware_bootstrap.c", "vmware_common.c")
GENERATED = ("vmware.c",)  # ciuki/generate.py view
PORT = ("vmware_port.c",)
EXPORTS = "vmware_port_*"
ALLOWED_UNDEFINED = XDDX["ALLOWED_UNDEFINED"]
# What xorg-server 1.7.7's generated xorg-server.h defines for a default
# configure and the driver tests (xorg-server-1.7.7 configure.ac:1062
# AC_DEFINE(RENDER), :1002 AC_DEFINE(PANORAMIX) with Xinerama enabled by
# default). Every source of the object gets them, so that the cursor record
# (xf86Cursor.h ARGB members, xddx_dix.h ARGB_CURSOR) has one layout in the
# driver and in the server role.
DEFINES = ("-DRENDER=1", "-DPANORAMIX=1")


def sources():
    files = [DDX / ("ciuki/gen" if n in GENERATED else "upstream/src") / n for n in UPSTREAM]
    return XDDX["sources"](files + [DDX / "ciuki" / n for n in PORT])


def includes(freestanding=True):
    return XDDX["includes"]([DDX / "ciuki", DDX / "upstream/src"], freestanding)


def flags(frame_limit):
    return [*XDDX["flags"](frame_limit), *DEFINES]


def combine(run, objects, output):
    return XDDX["combine"](run, objects, output, EXPORTS)
