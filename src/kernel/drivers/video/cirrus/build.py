"""Complete xf86-video-cirrus 1.5.3, native shared xddx profile."""
# SPDX-License-Identifier: GPL-2.0-only
import runpy
from pathlib import Path
HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[4]
DDX = ROOT / "third_party/xf86-video-cirrus-1.5.3"
XDDX = runpy.run_path(str(HERE.parent / "xddx/build.py"))
UPSTREAM = ("cir_dga.c", "cir_driver.c", "CirrusClk.c", "cir_shadow.c",
            "alp_driver.c", "alp_hwcurs.c", "alp_i2c.c", "alp_xaa.c", "alp_xaam.c",
            "lg_driver.c", "lg_hwcurs.c", "lg_i2c.c", "lg_xaa.c")
GENERATED = ("alp_driver.c", "lg_driver.c", "lg_xaa.c")
EXPORTS = "cirrus_port_*"
ALLOWED_UNDEFINED = XDDX["ALLOWED_UNDEFINED"]
def sources():
    files = [(DDX / "ciuki/gen" / n) if n in GENERATED else (DDX / "upstream/src" / n) for n in UPSTREAM]
    return XDDX["sources"](files + [DDX / "ciuki/cirrus_port.c", DDX / "ciuki/cirrus_laguna.c", HERE.parent / "xddx/monitor.c"])
def includes(freestanding=True):
    return XDDX["includes"]([DDX / "ciuki", DDX / "upstream/src"], freestanding)
def flags(frame_limit):
    return [*XDDX["flags"](frame_limit), "-DXDDX_NATIVE_DDC"]
def combine(run, objects, output):
    return XDDX["combine"](run, objects, output, EXPORTS)
