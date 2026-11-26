"""Savage's checked compilation view, using the shared xddx symbol boundary."""
# SPDX-License-Identifier: GPL-2.0-only
import runpy
from pathlib import Path
HERE = Path(__file__).resolve().parent
XDDX = runpy.run_path(str(HERE.parent / 'xddx/build.py'))
EXPORTS = 'savage_ddx_*'
ALLOWED_UNDEFINED = XDDX['ALLOWED_UNDEFINED']
def sources():
    return XDDX['sources']([HERE / 'ddx.c'], [HERE.parent / 'xddx/services.c'])
def includes(freestanding=True):
    return XDDX['includes']([HERE.parents[2] / 'include'], freestanding)
def flags(frame_limit):
    return XDDX['flags'](frame_limit)
def combine(run, objects, output):
    return XDDX['combine'](run, objects, output, EXPORTS)
