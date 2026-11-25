"""ATI 6.14.6 UMS compilation inventory for fx-ddxradeon.

Not registered in the canonical build: the full server lifecycle and the R300
KMS service contract must pass before replacing the existing display owner.
The host gate builds every UMS source plus opt-in DRI1/EXA compositions,
including included C translation views. KMS remains a provider obligation.
"""
from pathlib import Path
import runpy

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[4]
DDX = ROOT / 'third_party/xf86-video-ati-6.14.6'
LIBM = ROOT / 'third_party/newlib-ddx-libm'
XDDX = runpy.run_path(str(HERE.parent / 'xddx/build.py'))
# src/Makefile.am, radeon_drv_la_SOURCES + RADEON_ATOMBIOS_SOURCES.
# DRI1/EXA have opt-in source gates; KMS is still uncompiled. None is admitted.
UPSTREAM = tuple('''radeon_accel.c radeon_cursor.c radeon_legacy_memory.c
radeon_driver.c radeon_video.c radeon_bios.c radeon_mm_i2c.c radeon_vip.c
radeon_misc.c radeon_probe.c legacy_crtc.c legacy_output.c
radeon_textured_video.c radeon_xvmc.c radeon_pm.c radeon_crtc.c radeon_output.c
radeon_modes.c radeon_tv.c AtomBios/CD_Operations.c AtomBios/Decoder.c
AtomBios/hwserv_drv.c radeon_atombios.c radeon_atomwrapper.c atombios_output.c
atombios_crtc.c'''.split())
GENERATED = ('radeon_video.c', 'atombios_crtc.c', 'atombios_output.c', 'legacy_crtc.c', 'legacy_output.c', 'radeon_modes.c', 'radeon_output.c', 'radeon_bios.c', 'radeon_accel.c', 'radeon_driver.c', 'radeon_crtc.c', 'radeon_pm.c',
             'radeon_atombios.c', 'radeon_textured_video.c')
KMS = ('radeon_dri2.c', 'radeon_kms.c', 'drmmode_display.c', 'radeon_vbo.c')
DRI1 = ('radeon_dri.c',)
EXA_GENERATED = ('radeon_exa.c', 'radeon_exa_shared.c')
EXA = tuple('''radeon_exa.c r600_exa.c r6xx_accel.c r600_textured_videofuncs.c
r600_shader.c radeon_exa_shared.c evergreen_exa.c evergreen_accel.c
evergreen_shader.c evergreen_textured_videofuncs.c cayman_accel.c
cayman_shader.c'''.split())

MATH = XDDX['MATH_SOURCES']
MATH_NAMES = XDDX['MATH_NAMES']
MEDIA = ('theatre_detect.c', 'theatre.c', 'theatre200.c')


def sources(dri1=False, exa=False):
    dri1 = dri1 or exa
    drivers = [DDX / ('ciuki/gen' if n in GENERATED else 'upstream/src') / n for n in UPSTREAM]
    drivers += [DDX / 'ciuki/gen' / n for n in MEDIA]
    if dri1:
        drivers += [DDX / 'ciuki/gen/radeon_dri.c', HERE.parent / 'xddx/dri.c']
    if exa:
        drivers += [DDX / ('ciuki/gen' if n in EXA_GENERATED else 'upstream/src') / n for n in EXA]
        drivers += [HERE.parent / 'xddx/exa.c']
    drivers += [DDX / 'ciuki' / n for n in ('theatre_dispatch.c', 'radeon_inventory.c', 'radeon_wait.c')]
    drivers += [HERE.parent / 'xddx' / n for n in (
        'extended.c', 'initial.c', 'dga.c', 'video.c', 'randr.c', 'cursors.c',
        'regions.c', 'damage.c', 'shadow.c', 'io.c', 'libm.c')]
    return XDDX['sources']([*drivers, *MATH])


def includes(freestanding=True, dri1=False, exa=False):
    dri1 = dri1 or exa
    dirs = [DDX / 'ciuki', LIBM / 'ciuki', DDX / 'upstream/src', DDX / 'upstream/src/AtomBios/includes']
    if dri1:
        dirs += [ROOT / 'third_party/libdrm-headers']
    return XDDX['includes'](dirs, freestanding)


def flags(frame_limit, dri1=False, exa=False):
    dri1 = dri1 or exa
    features = (['-DCIUKI_DDX_EXA'] if exa else [])
    features += (['-DCIUKI_DDX_DRI1', '-D__CIUKIOS__'] if dri1 else [])
    return [*features, *XDDX['flags'](frame_limit), '-Werror=implicit-function-declaration',
            '-DXDDX_EXTENDED_I2C', '-DDISABLE_EASF', '-DENABLE_ALL_SERVICE_FUNCTIONS',
            '-DATOM_BIOS', '-DATOM_BIOS_PARSER', '-DDRIVER_PARSER']


def combine(run, objects, output):
    return XDDX['combine'](run, objects, output, 'radeon_ddx_*')
