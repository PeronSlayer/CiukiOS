"""fx-gap61 (G5, tdfxddx): the X.Org 3dfx DDX the kernel links.

third_party/xf86-video-tdfx-1.5.0 holds the unmodified upstream driver
(upstream/), its generated compilation view (ciuki/gen/tdfx_driver.c, see
ciuki/generate.py and PATCHES.md) and what is specific to the CiukiOS port
(ciuki/). The X server side is the shared xddx layer (../xddx,
third_party/xorg-server-headers); ../xddx/build.py compiles everything with
the kernel's code-generation flags into one object exporting only
tdfx_port_*. Shared with the host tests (tests/host/test_tdfx.py). The
Linux tdfx DRM module has its own recipe (linux/build.py)."""
# SPDX-License-Identifier: GPL-2.0-only
import runpy
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[4]
DDX = ROOT / "third_party/xf86-video-tdfx-1.5.0"
XDDX = runpy.run_path(str(HERE.parent / "xddx/build.py"))
# upstream/src/Makefile.am tdfx_drv_la_SOURCES, in its order, without the
# "if DRI" sources (tdfx_dri.c): no X DRI extension in CiukiOS.
UPSTREAM = ("tdfx_accel.c", "tdfx_dga.c", "tdfx_driver.c", "tdfx_hwcurs.c", "tdfx_io.c", "tdfx_priv.c",
            "tdfx_sli.c", "tdfx_video.c")
GENERATED = ("tdfx_driver.c", "tdfx_priv.c")
PORT = ("tdfx_port.c",)
EXPORTS = "tdfx_port_*"
ALLOWED_UNDEFINED = XDDX["ALLOWED_UNDEFINED"]


def sources():
    files = [(DDX / "ciuki/gen" / n) if n in GENERATED else (DDX / "upstream/src" / n) for n in UPSTREAM]
    # fx-tdfxops: complete VSA-100 routines from Glide's non-DRI board
    # driver, with the kernel authority adapter (private tdfx_port_* API).
    glide = ROOT / "third_party/glide3x/ciuki"
    files += [glide / "gen/napalm_upstream.c", glide / "napalm.c",
              glide / "gen/napalm_pack_upstream.c", glide / "napalm_pack.c"]
    return XDDX["sources"](files + [DDX / "ciuki" / n for n in PORT])


def includes(freestanding=True):
    return XDDX["includes"]([DDX / "ciuki", DDX / "upstream/src"], freestanding)


def flags(frame_limit):
    return XDDX["flags"](frame_limit)


def combine(run, objects, output):
    return XDDX["combine"](run, objects, output, EXPORTS)
