"""xf86-video-mga 2.0.1 XAA/EXA build on the shared xddx layer."""
import runpy
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[4]
DDX = ROOT / "third_party/xf86-video-mga-2.0.1"
XDDX = runpy.run_path(str(HERE.parent / "xddx/build.py"))
# upstream/src/Makefile.am mga_drv_la_SOURCES, in its order, plus XAA.
# X DRI registration awaits the shared adapter to the existing Mesa/DRM owner;
# XAA remains upstream's default; AccelMethod selects the compiled EXA path.
UPSTREAM = ("mga_bios.c", "mga_dac3026.c", "mga_dacG.c", "mga_dga.c", "mga_dh.c",
            "mga_driver.c", "mga_g450pll.c", "mga_hwcurs.c", "mga_merge.c", "mga_shadow.c",
            "mga_vga.c", "mga_video.c", "mga_storm.c", "mga_arc.c", "mga_exa.c")
GENERATED = ("mga_driver.c", "mga_bios.c", "mga_merge.c", "mga_exa.c")
PORT = ("mga_port.c",)
EXPORTS = "mga_port_*"
ALLOWED_UNDEFINED = XDDX["ALLOWED_UNDEFINED"]


def sources():
    files = [(DDX / "ciuki/gen" / n) if n in GENERATED else (DDX / "upstream/src" / n) for n in UPSTREAM]
    # The shared I2C/DDC/EDID modules are in SHARED (enabled by mga_port.c's
    # xddx_driver_i2c/xddx_driver_ddc); native_services.c holds MGA-only
    # registrations (fbdevhw refusal, absent X GC dispatch, XAA helpers).
    shared = list(XDDX["SHARED"]) + [HERE.parent / "xddx/native_services.c"]
    return XDDX["sources"](files + [DDX / "ciuki" / n for n in PORT], shared)


def includes(freestanding=True):
    return XDDX["includes"]([DDX / "ciuki", DDX / "upstream/src"], freestanding)


def flags(frame_limit):
    return XDDX["flags"](frame_limit)


def combine(run, objects, output):
    return XDDX["combine"](run, objects, output, EXPORTS)
