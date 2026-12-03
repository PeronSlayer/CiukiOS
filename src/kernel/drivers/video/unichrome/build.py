"""OpenChrome 0.6.0 UMS source compilation on the shared xddx profile.

Not admitted to scripts/build_kernel.py: complete DRI and the platform
ownership boundary are still required. combine() enforces the normal undefined-symbol bound
before an object can be handed to a kernel builder. No unresolved X server
service is added to ALLOWED_UNDEFINED.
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
ADMITTED = False
ALLOWED_UNDEFINED = XDDX['ALLOWED_UNDEFINED']
def sources():
    return XDDX['sources']([*[DDX / 'ciuki/gen' / n for n in (*UPSTREAM, *COMMON)],
                            DDX / 'ciuki/via_cursor.c', DDX / 'ciuki/via_screen.c',
                            DDX / 'ciuki/chrome_port.c'], XDDX['server_sources']())
def includes(freestanding=True):
    return XDDX['includes']([DDX / 'ciuki', DDX / 'ciuki/gen', DDX / 'upstream/src', ROOT / 'third_party/mesa-7.11.2/include'], freestanding)
def flags(frame_limit):
    return XDDX['flags'](frame_limit) + ['-DNDEBUG', '-DCIUKI_NO_FPU', '-Werror=implicit-function-declaration']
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
