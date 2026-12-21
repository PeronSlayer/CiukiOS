"""Private complete Glide initialization and its integer-only math closure.

Uses the existing relocation/localization helper. This is an add-in library,
not an X server client; no server object or interface is linked here.
"""
# SPDX-License-Identifier: GPL-2.0-only
import runpy
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[4]
XDDX = runpy.run_path(str(HERE.parent / 'xddx/build.py'))
MATH = ROOT / 'third_party/newlib-xddx-math/upstream/newlib/libm'
VIEWS = ROOT / 'third_party/newlib-xddx-math/ciuki/gen'
EXPORTS = 'voodoo_*'
ALLOWED_UNDEFINED = XDDX['ALLOWED_UNDEFINED']


def sources():
    return [HERE / 'voodoo_hw.c', HERE.parent / 'xddx/softfloat.c',
            VIEWS / 'e_pow.c', VIEWS / 'e_sqrt.c', MATH / 'common/s_scalbn.c',
            HERE.parent / 'xddx/math/pow.c']


def includes(freestanding=True):
    return XDDX['includes']([], freestanding) + ['-I', str(ROOT / 'src/kernel/include')]


def flags(frame_limit):
    return [*XDDX['flags'](frame_limit), '-std=gnu17']


def combine(run, objects, output):
    return XDDX['link_ports'](run, [], [(objects, EXPORTS)], output, allowed=ALLOWED_UNDEFINED)
