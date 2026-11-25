# SPDX-License-Identifier: GPL-2.0-only
import runpy
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[4]
DDX = ROOT / "third_party/xf86-video-trident-1.4.0"
XDDX = runpy.run_path(str(HERE.parent / "xddx/build.py"))
# Complete upstream/src/Makefile.am trident_drv_la_SOURCES C inventory.
UPSTREAM = ("blade_exa.c", "blade_xaa.c", "image_xaa.c", "tgui_xaa.c", "trident_bank.c",
            "trident_dac.c", "trident_dga.c", "trident_driver.c", "trident_i2c.c", "trident_pll.c",
            "trident_shadow.c", "trident_tv.c", "trident_video.c", "tvga_dac.c", "xp_xaa.c",
            "xp4_exa.c", "xp4_xaa.c")
GENERATED = ("trident_driver.c", "trident_dac.c", "trident_i2c.c")
PORT = ("trident_port.c",)
MATH = ROOT / "third_party/newlib-xddx-math/upstream/newlib/libm"
EXPORTS = "trident_port_*"
ALLOWED_UNDEFINED = XDDX["ALLOWED_UNDEFINED"]


def sources():
    files = [(DDX / "ciuki/gen" / n) if n in GENERATED else (DDX / "upstream/src" / n) for n in UPSTREAM]
    return XDDX["sources"](files + [DDX / "ciuki" / n for n in PORT] +
        [p for p in sorted((MATH / "math").glob("*.c")) if p.name not in ("s_fabs.c", "e_log.c")] + [p for p in sorted((MATH / "common").glob("*.c")) if p.name != "s_copysign.c"] +
        [HERE.parent / "xddx/math/pow.c"])


def includes(freestanding=True):
    return XDDX["includes"]([DDX / "ciuki", DDX / "upstream/src", HERE.parent / "xddx/math/include", MATH / "common"], freestanding)


def flags(frame_limit):
    return XDDX["flags"](frame_limit)


def combine(run, objects, output):
    return XDDX["combine"](run, objects, output, EXPORTS)
