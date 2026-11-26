"""Whole xf86-video-sis 0.12.0 DDX on the shared native xddx profile."""
# SPDX-License-Identifier: GPL-2.0-only
import runpy
from pathlib import Path
HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[4]
DDX = ROOT / 'third_party/xf86-video-sis-0.12.0'
XDDX = runpy.run_path(str(HERE.parent / 'xddx/build.py'))
# src/Makefile.am, without its conditional X DRI extension source.
UPSTREAM = ('init.c', 'init301.c', 'initextx.c', 'sis300_accel.c', 'sis310_accel.c',
            'sis6326_video.c', 'sis_accel.c', 'sis_cursor.c', 'sis_dac.c', 'sis_dga.c',
            'sis_driver.c', 'sis_memcpy.c', 'sis_opt.c', 'sis_setup.c', 'sis_shadow.c',
            'sis_utility.c', 'sis_vb.c', 'sis_vga.c', 'sis_video.c')
EXPORTS = 'sis_port_*'
ALLOWED_UNDEFINED = XDDX['ALLOWED_UNDEFINED']
def sources():
    # pow, sin, cos: the shared newlib selection, as Trident (fx-xddxinteg
    # round 2: one libm for every DDX; the Tiny Math Library wrapper is gone).
    return XDDX['sources']([DDX / 'ciuki/gen' / n for n in UPSTREAM] + [DDX / 'ciuki/sis_port.c', HERE.parent / 'xddx/edid.c'] +
                           XDDX['libm']())
def includes(freestanding=True):
    return XDDX['includes']([DDX / 'ciuki', DDX / 'ciuki/gen', DDX / 'upstream/src'], freestanding)
def flags(frame_limit):
    return [*XDDX['flags'](frame_limit), '-U__linux__', '-Ulinux']
def combine(run, objects, output):
    return XDDX['combine'](run, objects, output, EXPORTS)
