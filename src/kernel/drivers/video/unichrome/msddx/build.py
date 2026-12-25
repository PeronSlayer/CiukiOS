"""fx-chromeh6 part 3 (decision D2): the X.Org modesetting DDX of
xf86-video-modesetting 0.9.0, whole and unchanged, on the unified xddx
server, as Chrome9's presentation: upstream X drives this module's KMS
(fixed_iga1) through the modesetting driver
(third_party/via-chrome9-f27a5925/docs/research/vx900-dvp1-dvi-kms.md).

The family build (UNICHROM.CKM) takes sources() through
scripts/build_kernel.py module_port_object: the two release units of
src/Makefile.am (driver.c, drmmode_display.c) through their wrappers,
libdrm 2.4.110's KMS wrappers, and the native glue: the port descriptor
(ms_port.c), the DRM file operations over the Chrome9 module's device
(drm_chrome9.c) and the private libc names (libc.c). The kernel's one X
server is imported. chrome9_port_device is defined by the staged chrome9
object of the same module (MODULE_IMPORTS)."""
from pathlib import Path
import runpy
HERE = Path(__file__).resolve().parent
VIDEO = HERE.parents[1]
ROOT = VIDEO.parents[3]
DDX = ROOT / 'third_party/xf86-video-modesetting-0.9.0'
DRM = ROOT / 'third_party/libdrm-2.4.110'
XDDX = runpy.run_path(str(VIDEO / 'xddx/build.py'))
EXPORTS = 'chrome9_ddx_*'
# src/Makefile.am modesetting_drv_la_SOURCES (C units, in order).
UPSTREAM = ('driver.c', 'drmmode_display.c')
MODULE_IMPORTS = ('chrome9_port_device',)
ALLOWED_UNDEFINED = XDDX['ALLOWED_UNDEFINED'] | {
    'linuxdrm_open_display', 'linuxdrm_close', 'linuxdrm_ioctl', 'linuxdrm_read',
    'linuxdrm_bo_vmap', 'linuxdrm_bo_vunmap_checked', *MODULE_IMPORTS,
}


def driver_sources():
    wrappers = {'driver.c': 'native_driver.c', 'drmmode_display.c': 'native_drmmode.c'}
    return [DDX / 'ciuki' / wrappers[n] for n in UPSTREAM]


def runtime_sources():
    return [*driver_sources(), DDX / 'ciuki/libdrm_mode.c', HERE / 'ms_port.c', HERE / 'drm_chrome9.c',
            HERE / 'libc.c']


def sources():
    return XDDX['sources'](runtime_sources(), XDDX['server_sources']())


def includes(freestanding=True):
    return XDDX['includes']([DDX / 'ciuki', HERE, DRM, DRM / 'include/drm', DDX / 'src',
                             VIDEO / 'linuxdrm', VIDEO / 'unichrome/chrome9'], freestanding)


def flags(frame_limit):
    return [*XDDX['flags'](frame_limit), *XDDX['SERVER_DEFINES'], *XDDX['SECTION_FLAGS'],
            '-Werror=implicit-function-declaration']


def combine(run, objects, output):
    return XDDX['combine'](run, objects, output, EXPORTS)
