"""VESA firmware profile of the shared xddx build and private-symbol model.

ddx.c includes xddx's firmware services and generated upstream VBE views;
the native profile's xserver.c/server.c/vgaHW must not be linked a second
time. Both profiles use one platform contract and one soft-float runtime.
"""
# SPDX-License-Identifier: GPL-2.0-only
import runpy
from pathlib import Path

HERE = Path(__file__).resolve().parent
XDDX = runpy.run_path(str(HERE.parent / "xddx/build.py"))
EXPORTS = "vesa_ddx_*"
ALLOWED_UNDEFINED = XDDX["ALLOWED_UNDEFINED"]


def sources():
    return XDDX["sources"]([HERE / "ddx.c"], [HERE.parent / "xddx/softfloat.c"])


def includes(freestanding=True):
    return XDDX["includes"]([], freestanding)


def flags(frame_limit):
    return XDDX["flags"](frame_limit)


def combine(run, objects, output):
    return XDDX["combine"](run, objects, output, EXPORTS)
