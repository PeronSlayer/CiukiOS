#!/usr/bin/env python3
"""Compilation view of the pristine xf86-video-vesa 2.3.0 driver.

upstream/ is never edited. gen/vesa.c.inc and gen/vesa.h.inc are its text as the
shared generator of src/kernel/drivers/video/xddx/generate.py renders it
(#include directives commented out, the replacements below, a #line
directive). --check validates every imported file against SHA256SUMS and
that gen/ is current. ../PATCHES.md explains each replacement.
"""
from pathlib import Path
import importlib.util
import sys

HERE = Path(__file__).resolve().parent
VESA = HERE.parent
ROOT = VESA.parents[1]
spec = importlib.util.spec_from_file_location('xddx_generate', ROOT / 'src/kernel/drivers/video/xddx/generate.py')
xddx = importlib.util.module_from_spec(spec)
sys.dont_write_bytecode = True
spec.loader.exec_module(xddx)

SOURCES = {
    'vesa.h': (VESA / 'upstream/src/vesa.h', 'xf86-video-vesa-2.3.0/src/vesa.h'),
    'vesa.c': (VESA / 'upstream/src/vesa.c', 'xf86-video-vesa-2.3.0/src/vesa.c'),
}
PATCHES = [
    ('V1', 'vesa.c',
     '    data->block->RefreshRate = 100 * ((double)(data->block->PixelClock) /\n'
     '\t\t\t\t(double)(ddcmode->HTotal * ddcmode->VTotal));\n',
     '    data->block->RefreshRate = (CARD16)(((unsigned long long)data->block->PixelClock * 100) /\n'
     '\t\t\t\t(unsigned long long)(ddcmode->HTotal * ddcmode->VTotal));\n'),
    ('V2', 'vesa.c', '    float v;\n', '    int v;\n'),
    ('V3', 'vesa.c',
     '\tif (pScrn->monitor->hsync[0].lo > 31.5) {\n\t    changed = TRUE;\n\t    pScrn->monitor->hsync[0].lo = 31.5;\n',
     '\tif (pScrn->monitor->hsync[0].lo > XDDX_HSYNC_31_5) {\n\t    changed = TRUE;\n\t    pScrn->monitor->hsync[0].lo = XDDX_HSYNC_31_5;\n'),
]


def main():
    check = '--check' in sys.argv
    xddx.verify(VESA)
    xddx.write(HERE / 'gen', xddx.render(SOURCES, PATCHES), check)
    print('VESA DDX: pristine release and generated view PASS')


if __name__ == '__main__':
    main()
