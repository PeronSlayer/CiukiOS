"""Pinned Intel legacy i810 DDX on the shared native xddx profile.
UXA is not admitted until the common DRM/KMS dependency is available.
"""
import runpy
from pathlib import Path
HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[4]
DDX = ROOT / "third_party/xf86-video-intel-2.21.15"
XDDX = runpy.run_path(str(HERE.parent / "xddx/build.py"))
UPSTREAM = ("i810_accel.c", "i810_cursor.c", "i810_driver.c", "i810_memory.c",
            "i810_video.c", "i810_wmark.c", "i810_xaa.c", "i810_dga.c",
            # legacy/i810/Makefile.am "if DRI1" (fx-intelops round 6 item C)
            "i810_dri.c")
EXPORTS = "intel_ddx_*"
ALLOWED_UNDEFINED = XDDX["ALLOWED_UNDEFINED"]
# The one shared newlib import (fx-xddxinteg): i810's PLL log() is the
# pristine fdlibm e_log.c, compiled like the other newlib sources.
MATH = ROOT / "third_party/newlib-xddx-math/upstream/newlib/libm"
def sources():
    return XDDX["sources"]([DDX / "ciuki/gen" / n for n in UPSTREAM] +
                           [DDX / "ciuki/gen/intel_chipset.c", DDX / "ciuki/intel_port.c",
                            MATH / "math/e_log.c", HERE.parent / "xddx/math/log.c"])
def includes(freestanding=True):
    return XDDX["includes"]([DDX / "ciuki", DDX / "ciuki/gen", DDX / "upstream/src",
                             HERE.parent / "xddx/math/include", MATH / "common"], freestanding)
def flags(frame_limit):
    return XDDX["flags"](frame_limit)
def combine(run, objects, output):
    return XDDX["combine"](run, objects, output, EXPORTS)
