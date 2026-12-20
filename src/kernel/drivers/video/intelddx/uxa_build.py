"""xf86-video-intel 2.21.15 UXA/DRI2 composition on the unified xddx server
(fx-intelops round 3; docs/design/intel-ddx-port.md "Round 3").

The configuration is ciuki/uxa/config.h: configure --enable-uxa
--disable-sna --enable-dri --enable-kms-only --disable-udev. The sources are
that configuration's intel_drv.la exactly: src/Makefile.am
intel_drv_la_SOURCES (intel_device.c, intel_options.c, intel_module.c) and
src/uxa/Makefile.am libuxa_la_SOURCES with the DRI2 addition intel_dri.c
(intel_glamor.c needs --enable-glamor, intel_hwmc.c the XvMC client
libraries, legacy/ is the UMS i810 driver that --enable-kms-only drops and
intelddx/build.py builds in its own legacy profile). Beside them: libdrm
2.4.110's xf86drmMode.c (ciuki/uxa/libdrm_mode.c) and libdrm-intel 2.4.33
(bufmgr_build.py), the BO library intel_drv.la links.

Every unit is compiled unmodified with the composition's config.h
force-included (intel_device.c includes no config.h upstream and relies on
the hosted libc the configuration maps); the adaptations are config.h
macro mappings and the composition's own fb.h/mi.h/assert.h, all listed in
third_party/xf86-video-intel-2.21.15/PATCHES.md.

The composition links the server's fb/mi GC layer (xddx/build.py FBMI:
the xorg-server 1.7.7 fb and mi units, dix/gc.c's ChangeGC family and
libXfont's GetGlyphs, third_party/xorg-server-headers/ciuki/fbmi) beside its
own units, because UXA's GC funcs, GC ops and CPU/Render fallbacks call
them; it leaves nothing undefined but the server's globals and the allowed
kernel imports. Linked, the server's fbScreenInit registers fb's CreateGC,
GetSpans, GetImage and ChangeWindowAttributes as fbSetupScreen does.
tests/host/test_intel_uxa.py proves the compile and the empty gap
(SERVER_GAP).
"""
# SPDX-License-Identifier: GPL-2.0-only
import runpy
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[4]
DDX = ROOT / "third_party/xf86-video-intel-2.21.15"
SRC = DDX / "upstream/src"
XDDX = runpy.run_path(str(HERE.parent / "xddx/build.py"))
BUFMGR = runpy.run_path(str(HERE / "bufmgr_build.py"))
PIXMAN = runpy.run_path(str(HERE.parent / "xddx/pixman_build.py"))
EXPORTS = "intel_uxa_*"
ALLOWED_UNDEFINED = XDDX["ALLOWED_UNDEFINED"]
# src/uxa/Makefile.am libuxa_la_SOURCES (.c, in order) + "if DRI2" intel_dri.c.
UXA = tuple("""intel_batchbuffer.c intel_display.c intel_driver.c intel_memory.c
intel_uxa.c intel_video.c i830_3d.c i830_render.c i915_3d.c i915_render.c
i915_video.c i965_3d.c i965_video.c i965_render.c uxa.c uxa-accel.c
uxa-glyphs.c uxa-render.c uxa-unaccel.c intel_dri.c""".split())
# src/Makefile.am intel_drv_la_SOURCES (.c).
DRIVER = ("intel_device.c", "intel_options.c", "intel_module.c")
# The xorg-server 1.7.7 entry points the composition calls that the native
# server does not define. Empty since fx-intelops round 3: the fb/mi GC
# layer (third_party/xorg-server-headers/ciuki/fbmi_generate.py) and
# render.c's fbComposite/fbAddTraps close the 36 names UXA's GC funcs, GC
# ops, CPU fallbacks and Render fallbacks call.
SERVER_GAP = frozenset()


# fx-intelops round 4: intel_module.c is compiled as Xorg's loader builds
# every video driver (XFree86LOADER: its DriverRec and module setup), through
# the wrapper ciuki/uxa/native_module.c, which includes the unit unchanged
# and adds only the reader of that DriverRec.
LOADER = {"intel_module.c": DDX / "ciuki/uxa/native_module.c"}
# The port glue (CiukiOS): the X server's calls into the DriverRec and the
# UXA driver record (intelddx/uxa_port.c, uxa_port.h).
GLUE = (HERE / "uxa_port.c",)


def driver_sources():
    return [*(SRC / "uxa" / n for n in UXA), *(LOADER.get(n, SRC / n) for n in DRIVER),
            DDX / "ciuki/uxa/libdrm_mode.c"]


def composition_sources():
    """The driver, its port glue, libdrm-intel and the server's fb/mi GC
    layer."""
    return [*driver_sources(), *GLUE, *BUFMGR["sources"](), *XDDX["FBMI"]]


def sources():
    return XDDX["sources"](composition_sources(), XDDX["server_sources"]())


def includes(pixman_folder, freestanding=True):
    """pixman_folder receives pixman 0.46.4's generated kernel configuration
    (the server's pixman.h, which UXA's Render code includes first)."""
    top = PIXMAN["extract"](ROOT / "build/external/pixman")
    dirs = [DDX / "ciuki/uxa", SRC, SRC / "uxa", SRC / "render_program", DDX / "upstream/xvmc",
            ROOT / "third_party/libdrm-intel/intel", ROOT / "third_party/libdrm-2.4.110",
            ROOT / "third_party/libdrm-2.4.110/include/drm"]
    return [*(a for d in dirs for a in ("-I", str(d))), *XDDX["includes"]([], freestanding),
            *PIXMAN["generate"](Path(pixman_folder), top, "kernel")]


def flags(frame_limit):
    return [*XDDX["flags"](frame_limit), *XDDX["SERVER_DEFINES"], *XDDX["SECTION_FLAGS"],
            "-Werror=implicit-function-declaration", "-include", str(DDX / "ciuki/uxa/config.h")]


def unit_arguments(source, frame_limit, pixman_folder):
    """The flags and includes of one composition unit (libdrm-intel keeps
    its own recipe's)."""
    if source in BUFMGR["sources"]():
        return [*BUFMGR["flags"](frame_limit), *BUFMGR["includes"]()]
    if source in XDDX["FBMI"]:
        return [*XDDX["server_flags"](frame_limit), *XDDX["server_includes"]()]
    return [*flags(frame_limit), *includes(pixman_folder)]
