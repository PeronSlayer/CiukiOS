# SPDX-License-Identifier: GPL-2.0-only
"""Complete i740 release source selection; admission is not registered yet."""
from pathlib import Path
import runpy

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[4]
DDX = ROOT / 'third_party/xf86-video-i740-1.3.6'
XDDX = runpy.run_path(str(HERE.parent / 'xddx/build.py'))
UPSTREAM = ('i740_accel.c', 'i740_cursor.c', 'i740_dga.c', 'i740_driver.c',
            'i740_i2c.c', 'i740_io.c', 'i740_video.c')
EXPORTS = 'i740_port_*'
ALLOWED_UNDEFINED = XDDX['ALLOWED_UNDEFINED']


def sources():
    return XDDX['sources']([DDX / 'ciuki/gen' / name for name in UPSTREAM] + [DDX / 'ciuki/i740_port.c'])


def includes(freestanding=True):
    return XDDX['includes']([DDX / 'ciuki', DDX / 'ciuki/gen'], freestanding)


def flags(frame_limit):
    return XDDX['flags'](frame_limit)


def combine(run, objects, output):
    return XDDX['combine'](run, objects, output, EXPORTS)
