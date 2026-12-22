"""Complete xf86-video-nouveau 1.0.1 source inventory on unified xddx.

The K2 family build takes runtime_sources(), with its private libdrm,
and imports the single shared server. Standalone host gates also link
server_sources(). NOUVEAU61_LINK remains the owner's acceptance gate.
"""
from pathlib import Path
import runpy
HERE = Path(__file__).resolve().parent
VIDEO = HERE.parents[1]
ROOT = VIDEO.parents[3]
DDX = ROOT / 'third_party/xf86-video-nouveau-1.0.1'
DRM = ROOT / 'third_party/libdrm-2.4.110'
XDDX = runpy.run_path(str(VIDEO / 'xddx/build.py'))
EXPORTS = 'nouveau_ddx_*'
ALLOWED_UNDEFINED = XDDX['ALLOWED_UNDEFINED'] | {
    'linuxdrm_open_display', 'linuxdrm_close', 'linuxdrm_ioctl', 'linuxdrm_read',
    'linuxdrm_bo_vmap', 'linuxdrm_bo_vunmap_checked', 'nv61_device',
    'nv61_cpu_reach', 'nv61_cpu_release_checked',
}
UPSTREAM = tuple('''nouveau_exa.c nouveau_xv.c nouveau_dri2.c nouveau_wfb.c
nv_accel_common.c nv_dma.c nv_driver.c nv_shadow.c nv04_exa.c nv04_xv_ovl.c
nv04_xv_blit.c nv10_exa.c nv10_xv_ovl.c nv30_exa.c nv30_xv_tex.c nv40_exa.c
nv40_xv_tex.c nv50_accel.c nv50_exa.c nv50_xv.c nvc0_accel.c nvc0_exa.c
nvc0_xv.c drmmode_display.c vl_hwmc.c'''.split())

def driver_sources():
    wrappers = {'nv_driver.c': 'native_driver.c', 'drmmode_display.c': 'native_drmmode.c'}
    return [DDX / 'ciuki' / wrappers[n] if n in wrappers else
            checked_dri2() if n == 'nouveau_dri2.c' else
            checked_nv04_exa() if n == 'nv04_exa.c' else
            checked_nv10_exa() if n == 'nv10_exa.c' else
            checked_nv30_exa() if n == 'nv30_exa.c' else DDX / 'src' / n for n in UPSTREAM]

def checked_nv10_exa():
    """G4: preserve the zero border of a nonrepeating Render picture."""
    source = (DDX / 'src/nv10_exa.c').read_text()
    needle = ('\tformat = NV10_3D_TEX_FORMAT_WRAP_T_CLAMP_TO_EDGE |\n'
              '\t\t NV10_3D_TEX_FORMAT_WRAP_S_CLAMP_TO_EDGE |')
    if source.count(needle) != 1:
        raise SystemExit('nouveau Celsius RepeatNone context changed')
    checked = source.replace(needle,
        '\tformat = (pict->repeat ?\n'
        '\t\t (NV10_3D_TEX_FORMAT_WRAP_T_CLAMP_TO_EDGE |\n'
        '\t\t  NV10_3D_TEX_FORMAT_WRAP_S_CLAMP_TO_EDGE) :\n'
        '\t\t (NV10_3D_TEX_FORMAT_WRAP_T_CLAMP_TO_BORDER |\n'
        '\t\t  NV10_3D_TEX_FORMAT_WRAP_S_CLAMP_TO_BORDER)) |')
    output = ROOT / 'build/external/xf86-video-nouveau-1.0.1/nv10_exa.c'
    if not output.is_file() or output.read_text() != checked:
        output.parent.mkdir(parents=True, exist_ok=True)
        output.write_text(checked)
    return output

def checked_nv30_exa():
    """G3: RepeatNone samples the driver's zero border, rather than an edge."""
    source = (DDX / 'src/nv30_exa.c').read_text()
    needle = '\tcard_repeat = 3; /* repeatNone */'
    if source.count(needle) != 1:
        raise SystemExit('nouveau NV30 RepeatNone context changed')
    checked = source.replace(needle, '\tcard_repeat = 4; /* repeatNone: CLAMP_TO_BORDER */')
    output = ROOT / 'build/external/xf86-video-nouveau-1.0.1/nv30_exa.c'
    if not output.is_file() or output.read_text() != checked:
        output.parent.mkdir(parents=True, exist_ok=True)
        output.write_text(checked)
    return output

def checked_nv04_exa():
    """G2: defined unsigned planemask extension, including bpp == 32."""
    source = (DDX / 'src/nv04_exa.c').read_text()
    needle = '\tplanemask |= ~0 << ppix->drawable.bitsPerPixel;'
    if source.count(needle) != 1:
        raise SystemExit('nouveau EXA planemask-guard context changed')
    checked = source.replace(needle, '\tif (ppix->drawable.bitsPerPixel < 32)\n'
                             '\t\tplanemask |= ~0u << ppix->drawable.bitsPerPixel;')
    output = ROOT / 'build/external/xf86-video-nouveau-1.0.1/nv04_exa.c'
    if not output.is_file() or output.read_text() != checked:
        output.parent.mkdir(parents=True, exist_ok=True)
        output.write_text(checked)
    return output

def checked_dri2():
    """One listed allocation-failure check; pristine donor bytes stay intact."""
    source = (DDX / 'src/nouveau_dri2.c').read_text()
    needle = '\n\tpNv->exa_force_cp = TRUE;\n\texaMoveInPixmap(ppix);'
    if source.count(needle) != 1:
        raise SystemExit('nouveau DRI2 allocation-guard context changed')
    checked = source.replace(needle, '\n\tif (!ppix) { free(nvbuf); return NULL; }\n' + needle)
    output = ROOT / 'build/external/xf86-video-nouveau-1.0.1/nouveau_dri2.c'
    if not output.is_file() or output.read_text() != checked:
        output.parent.mkdir(parents=True, exist_ok=True)
        output.write_text(checked)
    return output

def runtime_sources():
    return [*driver_sources(), HERE / 'libc.c', HERE / 'nouveau_port.c', HERE / 'drm_linux.c', *[DDX / 'ciuki' / ('libdrm_' + n + '.c')
                                for n in ('nouveau', 'abi16', 'pushbuf', 'bufctx', 'mode')]]

def sources():
    return XDDX['sources'](runtime_sources(), XDDX['server_sources']())

def includes(freestanding=True):
    return XDDX['includes']([DDX / 'ciuki', HERE, DRM, DRM / 'nouveau', DRM / 'include/drm', DDX / 'src'], freestanding)

def flags(frame_limit):
    return [*XDDX['flags'](frame_limit), *XDDX['SERVER_DEFINES'], *XDDX['SECTION_FLAGS'],
            '-Werror=implicit-function-declaration']

def combine(run, objects, output):
    return XDDX['combine'](run, objects, output, EXPORTS)

# PATCHES.md N-DRIMASTER: a nouveau screen's DRM master is the server's KMS
# master (xddx/drm.c xddx_kms_open_master/xddx_kms_master_fd; the DDX's own
# DRIOpenDRMMaster/DRIMasterFD are routed there by ciuki/native_driver.c).
# xorg-server 1.7.7 dri.c creates the DRI1 entity private only in its own
# DRIOpenDRMMaster (dri.c 165-166, 279-289), and these accessors read it
# without a check (dri.c 130-146; DRI_ENT_PRIV, dristruct.h 71-75, is NULL
# before that open).
# In a nouveau composition no object but dri.c's own may reference them
# (fx-nvfslife: a fixture's DRIMasterFD reached the DRI1 one after the merge).
DRI1_MASTER = frozenset({'DRIOpenDRMMaster', 'DRIMasterFD', 'DRIMasterSareaPointer',
                         'DRIMasterSareaHandle'})

def dri1_master_references(objects):
    """{object path: sorted DRI1 master names it references}; empty when the
    composition reaches its master only through xddx_kms_master_fd."""
    import subprocess
    listing = subprocess.run(['llvm-nm', '--undefined-only', '--print-file-name', *map(str, objects)],
                             capture_output=True, text=True, check=True).stdout
    found = {}
    for line in listing.splitlines():
        name = line.split()[-1] if line.split() else ''
        if name in DRI1_MASTER:
            found.setdefault(line.split(':', 1)[0], set()).add(name)
    return {path: sorted(names) for path, names in found.items()}
