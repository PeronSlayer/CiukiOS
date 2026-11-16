"""fx-s3virge: the X.Org S3 ViRGE DDX the kernel links.

third_party/xf86-video-s3virge-1.10.4 holds the unmodified upstream driver
(upstream/) and what is specific to it in the CiukiOS port (ciuki/). The X
server side is the shared xddx layer (../xddx, third_party/xorg-server-
headers); ../xddx/build.py compiles everything with the kernel's code-
generation flags into one object exporting only s3v_port_*. Shared with the
host tests (tests/host/test_s3virge_ddx.py)."""
# SPDX-License-Identifier: GPL-2.0-only
import runpy
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[4]
DDX = ROOT / "third_party/xf86-video-s3virge-1.10.4"
XDDX = runpy.run_path(str(HERE.parent / "xddx/build.py"))
UPSTREAM = ("s3v_driver.c", "s3v_accel.c", "s3v_dac.c", "s3v_hwcurs.c", "s3v_i2c.c",
            "s3v_dga.c", "s3v_shadow.c", "s3v_xv.c")
PORT = ("s3v_port.c",)
EXPORTS = "s3v_port_*"
ALLOWED_UNDEFINED = XDDX["ALLOWED_UNDEFINED"]


def sources():
    return XDDX["sources"]([DDX / "upstream/src" / n for n in UPSTREAM] + [DDX / "ciuki" / n for n in PORT])


def includes(freestanding=True):
    return XDDX["includes"]([DDX / "ciuki", DDX / "upstream/src"], freestanding)


def flags(frame_limit):
    return XDDX["flags"](frame_limit)


def combine(run, objects, output):
    return XDDX["combine"](run, objects, output, EXPORTS)
