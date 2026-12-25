"""ATI 6.14.6 UMS and KMS compilation inventories.

Not registered in the canonical build: the full server lifecycle and the R300
KMS service contract must pass before replacing the existing display owner.
The host gate builds every UMS source plus opt-in DRI1/EXA compositions,
including included C translation views. KMS has private BO-copy and scoped
shadow endpoints; native ownership and the full server lifecycle remain
prerequisites for admission.
Retained DRI2 attachment endpoints are private platform glue, not admission.
"""
from pathlib import Path
import runpy

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[4]
DDX = ROOT / 'third_party/xf86-video-ati-6.14.6'
XDDX = runpy.run_path(str(HERE.parent / 'xddx/build.py'))
LIBM = ROOT / 'third_party/newlib-xddx-math'
# src/Makefile.am, radeon_drv_la_SOURCES + RADEON_ATOMBIOS_SOURCES.
# All profiles have source gates. None admits the full display lifecycle.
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
# libdrm's radeon/meson.build, reused from the single pinned tree.
LIBDRM_KMS = ('radeon_bo_gem.c', 'radeon_cs_gem.c', 'radeon_cs_space.c',
              'radeon_bo.c', 'radeon_cs.c', 'radeon_surface.c')


def libdrm_kms_sources():
    return [DDX / 'ciuki/gen/libdrm_bo_gem.c' if name == 'radeon_bo_gem.c' else
            ROOT / 'third_party/libdrm-2.4.110/radeon' / name for name in LIBDRM_KMS]
DRI1 = ('radeon_dri.c',)
EXA_GENERATED = ('radeon_exa.c', 'radeon_exa_shared.c')
EXA = tuple('''radeon_exa.c r600_exa.c r6xx_accel.c r600_textured_videofuncs.c
r600_shader.c radeon_exa_shared.c evergreen_exa.c evergreen_accel.c
evergreen_shader.c evergreen_textured_videofuncs.c cayman_accel.c
cayman_shader.c'''.split())

MEDIA = ('theatre_detect.c', 'theatre.c', 'theatre200.c')


def sources(dri1=False, exa=False, kms=False):
    exa = exa or kms
    dri1 = dri1 or exa
    drivers = [DDX / ('ciuki/gen' if n in GENERATED else 'upstream/src') / n for n in UPSTREAM]
    drivers += [DDX / 'ciuki/gen' / n for n in MEDIA]
    if dri1:
        drivers += [DDX / 'ciuki/gen/radeon_dri.c']
    if exa:
        drivers += [DDX / ('ciuki/gen' if n in EXA_GENERATED else 'upstream/src') / n for n in EXA]
    if kms:
        drivers += [DDX / 'ciuki/radeon_present.c', DDX / 'ciuki/radeon_shadow.c', DDX / 'ciuki/gen/radeon_kms.c',
                    DDX / 'ciuki/gen/drmmode_display.c', DDX / 'upstream/src/radeon_vbo.c']
        # Legacy map/AGP/IRQ wrappers are in the single shared server too.
        drivers += [DDX / 'ciuki/radeon_drm_transport.c', DDX / 'ciuki/gen/libdrm_mode.c']
        # f7-family-radeon-r300 21.22: drmmode_display.c's references to the
        # DRI2 scheduler's handlers, which the pinned DRI2 v3 server compiles
        # out of radeon_dri2.c (RTLD_LAZY-unbound upstream).
        drivers += [DDX / 'ciuki/radeon_dri2_events.c']
        # f7-family-radeon-r300 21.23: the activation worker (InitOutput on
        # the bound KMS module, server exit as Linux's process exit).
        drivers += [DDX / 'ciuki/radeon_kms_activation.c']
        drivers += libdrm_kms_sources()
    drivers += [DDX / 'ciuki' / n for n in ('theatre_dispatch.c', 'radeon_inventory.c', 'radeon_wait.c')]
    return XDDX['sources'](drivers, XDDX['server_sources']())


def includes(freestanding=True, dri1=False, exa=False, kms=False):
    dri1 = dri1 or exa
    dirs = [DDX / 'ciuki', DDX / 'upstream/src', DDX / 'upstream/src/AtomBios/includes']
    if kms:
        drm = ROOT / 'third_party/libdrm-2.4.110'
        dirs += [drm, drm / 'radeon', drm / 'include/drm']
    if dri1:
        dirs += [ROOT / 'third_party/libdrm-headers']
    return XDDX['includes'](dirs, freestanding)


def flags(frame_limit, dri1=False, exa=False, kms=False):
    exa = exa or kms
    dri1 = dri1 or exa
    features = (['-DCIUKI_DDX_EXA'] if exa else [])
    features += (['-DCIUKI_DDX_DRI1', '-D__CIUKIOS__'] if dri1 else [])
    features += (['-DCIUKI_DDX_KMS', '-Dradeon_ddx_cs_start=ciuki_radeon_cs_start',
                  '-DHAVE_LIBDRM_ATOMIC_PRIMITIVES=1', '-D_FILE_OFFSET_BITS=64', '-include',
                  str(DDX / 'ciuki/radeon_drm_platform.h')] if kms else [])
    return [*features, *XDDX['flags'](frame_limit), *XDDX['SERVER_DEFINES'],
            *XDDX['SECTION_FLAGS'], '-Werror=implicit-function-declaration',
            '-DDISABLE_EASF', '-DENABLE_ALL_SERVICE_FUNCTIONS',
            '-DATOM_BIOS', '-DATOM_BIOS_PARSER', '-DDRIVER_PARSER']


def combine(run, objects, output):
    return XDDX['combine'](run, objects, output, 'radeon_ddx_*')
