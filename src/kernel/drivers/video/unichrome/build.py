"""OpenChrome 0.6.0 operational 2D port on the single native X server.

DRI1/XvMC, rotation and recovery have separate qualification obligations.
No unresolved X server service is added to ALLOWED_UNDEFINED.
"""
from pathlib import Path
import runpy
HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[4]
DDX = ROOT / 'third_party/xf86-video-openchrome-0.6.0'
XDDX = runpy.run_path(str(HERE.parent / 'xddx/build.py'))
# src/Makefile.am: all non-DRI translation units, in source order.
UPSTREAM = ('via_3d.c', 'via_analog.c', 'via_exa.c', 'via_exa_h2.c', 'via_exa_h6.c',
            'via_ch7xxx.c', 'via_display.c', 'via_driver.c', 'via_i2c.c', 'via_id.c',
            'via_fp.c', 'via_memcpy.c', 'via_memmgr.c', 'via_outputs.c', 'via_sii164.c',
            'via_tmds.c', 'via_tv.c', 'via_xv_overlay.c', 'via_ums.c', 'via_vgahw.c',
            'via_xv.c', 'via_vt162x.c', 'via_vt1632.c')
# The release Makefile excludes via_kms without DRI, but UMS overlay code
# needs its common CRTC selection function. The generated view guards only
# the DRM-dependent part and explicitly refuses KMS in this profile.
COMMON = ('via_kms.c', 'via_cursor_mono.c')
DRI = ('via_dri.c', 'via_xvmc.c')
ADMITTED = True
EXPORTS = 'chrome_port_*'
ALLOWED_UNDEFINED = XDDX['ALLOWED_UNDEFINED']
def sources(dri=True):
    # Linux's pinned VIA module is DRI1/UMS, with no KMS ioctl provider.
    # The release's shared CRTC selector remains in this unit; its KMS
    # functions are compiled separately by the conditional-source audit.
    common = [DDX / 'ciuki/via_kms_ums.c' if dri and n=='via_kms.c' else DDX / 'ciuki/gen' / n for n in COMMON]
    return XDDX['sources']([*[DDX / 'ciuki/gen' / n for n in (*UPSTREAM, *(DRI if dri else ()))], *common,
                            DDX / 'ciuki/via_cursor.c', DDX / 'ciuki/via_screen.c',
                            DDX / 'ciuki/via_xvmc_packets.c',
                            DDX / 'ciuki/via_xvmc_drawable.c',
                            DDX / 'ciuki/via_xvmc_client_normal.c',
                            DDX / 'ciuki/via_xvmc_client_pro.c',
                            DDX / 'ciuki/chrome_port.c'], XDDX['server_sources']())
def includes(freestanding=True):
    return XDDX['includes']([ROOT / 'third_party/libdrm-2.4.110',
        ROOT / 'third_party/libdrm-2.4.110/include/drm',
        DDX / 'ciuki', DDX / 'ciuki/gen', DDX / 'upstream/src', ROOT / 'third_party/mesa-7.11.2/include',
        ROOT / 'src/kernel/include'], freestanding)
def flags(frame_limit):
    # return-mismatch: a generated view can never turn an original int
    # return into a bare return (review r1 finding 5).
    return XDDX['flags'](frame_limit) + ['-DHAVE_DRI', '-DNDEBUG', '-DCIUKI_NO_FPU', '-Werror=implicit-function-declaration',
                                         '-Werror=return-mismatch']
def combine(run, objects, output):
    import subprocess
    whole = output.with_suffix('.audit.o')
    try:
        run(['ld.lld', '-m', 'elf_i386', '-r', '-o', str(whole), *map(str, objects)])
        listing = subprocess.check_output(['llvm-nm', '-u', str(whole)], text=True)
        missing = {line.split()[-1] for line in listing.splitlines()} - ALLOWED_UNDEFINED
        if missing:
            raise RuntimeError('OpenChrome not admitted; missing services: ' + ', '.join(sorted(missing)))
        if not ADMITTED:
            raise RuntimeError('OpenChrome not admitted; complete DRI, platform lifecycle and owner qualification are pending')
        exports = subprocess.check_output(['llvm-nm', '--defined-only', '--extern-only', str(whole)], text=True)
        if not any(line.split()[-1].startswith('chrome_port_') for line in exports.splitlines()):
            raise RuntimeError('OpenChrome not admitted; platform boundary is absent')
        return XDDX['combine'](run, objects, output, 'chrome_port_*')
    finally:
        whole.unlink(missing_ok=True)
