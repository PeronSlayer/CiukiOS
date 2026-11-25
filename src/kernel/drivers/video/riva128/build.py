"""Complete xf86-video-nv 2.1.17 NV03 riva_sources on the shared xddx layer."""
import runpy
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[4]
DDX = ROOT / 'third_party/xf86-video-nv-2.1.17'
XDDX = runpy.run_path(str(HERE.parent / 'xddx/build.py'))
UPSTREAM = ('riva_cursor.c', 'riva_dac.c', 'riva_dga.c', 'riva_driver.c',
            'riva_hw.c', 'riva_setup.c', 'riva_shadow.c', 'riva_xaa.c')
ALLOWED_UNDEFINED = XDDX['ALLOWED_UNDEFINED']

def sources():
    return XDDX['sources']([DDX / 'ciuki/gen' / name for name in UPSTREAM] +
                           [DDX / 'ciuki/riva_port.c', HERE.parent / 'xddx/ciuki/gen/xf86i2c.c',
                            HERE.parent / 'xddx/ddc.c', HERE.parent / 'xddx/unsupported.c'])

def includes(freestanding=True):
    return XDDX['includes']([DDX / 'ciuki', DDX / 'ciuki/gen', DDX / 'upstream/src', ROOT / 'src/kernel/include'], freestanding)

def flags(frame_limit):
    return [*XDDX['flags'](frame_limit), '-DXDDX_REAL_I2C']

def combine(run, objects, output):
    return XDDX['combine'](run, objects, output, 'riva_port_*')
