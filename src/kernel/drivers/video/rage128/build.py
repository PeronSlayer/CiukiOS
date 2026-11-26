import runpy
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[4]
DDX = ROOT / "third_party/xf86-video-r128-6.12.1"
XDDX = runpy.run_path(str(HERE.parent / "xddx/build.py"))
# upstream/src/Makefile.am r128_drv_la_SOURCES, in its order, without the
# "if DRI" sources (r128_dri.c): no X DRI extension in CiukiOS.
UPSTREAM = ("r128_accel.c", "r128_crtc.c", "r128_cursor.c", "r128_driver.c",
            "r128_misc.c", "r128_output.c", "r128_probe.c", "r128_video.c")
GENERATED = ("r128_driver.c", "r128_probe.c", "r128_cursor.c", "r128_output.c")
PORT = ("r128_port.c",)
EXPORTS = "r128_port_*"
ALLOWED_UNDEFINED = XDDX["ALLOWED_UNDEFINED"]


def sources():
    files = [(DDX / "ciuki/gen" / n) if n in GENERATED else (DDX / "upstream/src" / n) for n in UPSTREAM]
    return XDDX["sources"](files + [DDX / "ciuki" / n for n in PORT])


def includes(freestanding=True):
    return XDDX["includes"]([DDX / "ciuki", DDX / "upstream/src"], freestanding)


def flags(frame_limit):
    return XDDX["flags"](frame_limit)


def combine(run, objects, output):
    return XDDX["combine"](run, objects, output, EXPORTS)
