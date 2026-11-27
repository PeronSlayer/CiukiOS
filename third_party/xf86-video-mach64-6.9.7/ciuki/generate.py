#!/usr/bin/env python3
"""Reproducible compilation view of xf86-video-mach64 6.9.7 for CiukiOS.

upstream/ is the release archive byte for byte (SHA256SUMS). The kernel
compiles every upstream source as it is except the files named in PATCHES
below (atipreinit.c, atilock.c, aticonsole.c, atimode.c), whose views
gen/<file> are the upstream file with the exact-match replacements listed
(each documented in ../PATCHES.md). Never edits upstream/.
--check verifies the release inventory and that the view is current; it
never writes.
"""
from pathlib import Path
import hashlib
import sys

ROOT = Path(__file__).resolve().parent.parent
SRC = ROOT / 'upstream/src'
# (file, old, new, PATCHES.md item): each old string must occur exactly once.
PATCHES = [
    # Item 3 (lowmem2): ATIPreInit's 64 KiB BIOS image buffer is taken from
    # the server heap for the duration of the call, neither on the 4 KiB
    # kernel stack nor in the kernel image (16 MiB boot map).
    ('atipreinit.c',
     'Bool\n'
     'ATIPreInit\n'
     '(\n'
     '    ScrnInfoPtr pScreenInfo,\n'
     '    int flags\n'
     ')\n'
     '{\n',
     '/* CiukiOS view (PATCHES.md item 3): upstream\'s ATIPreInit body runs as\n'
     ' * ciuki_ATIPreInit with its 64 KiB BIOS image buffer allocated from the\n'
     ' * server heap (calloc, freed on return) instead of a stack array (kernel\n'
     ' * frame limit 4 KiB) or static storage (16 MiB kernel boot map). Without\n'
     ' * the buffer PreInit fails, as upstream\'s other allocation failures do. */\n'
     'static CARD8 (*ciuki_bios)[BIOS_SIZE];\n'
     'static Bool ciuki_ATIPreInit(ScrnInfoPtr, int);\n'
     '\n'
     'Bool\n'
     'ATIPreInit\n'
     '(\n'
     '    ScrnInfoPtr pScreenInfo,\n'
     '    int flags\n'
     ')\n'
     '{\n'
     '    Bool result;\n'
     '\n'
     '    ciuki_bios = calloc(1, sizeof(*ciuki_bios));\n'
     '    if (!ciuki_bios)\n'
     '        return FALSE;\n'
     '    result = ciuki_ATIPreInit(pScreenInfo, flags);\n'
     '    free(ciuki_bios);\n'
     '    ciuki_bios = NULL;\n'
     '    return result;\n'
     '}\n'
     '\n'
     'static Bool\n'
     'ciuki_ATIPreInit\n'
     '(\n'
     '    ScrnInfoPtr pScreenInfo,\n'
     '    int flags\n'
     ')\n'
     '{\n',
     3),
    ('atipreinit.c',
     '    CARD8            BIOS[BIOS_SIZE];\n',
     '    /* CiukiOS view (PATCHES.md item 3): BIOS is the wrapper\'s heap\n'
     '     * buffer, still an array of BIOS_SIZE bytes (SizeOf(BIOS) is\n'
     '     * unchanged). Its contents only count up to BIOSSize, which stays 0\n'
     '     * unless the platform rom service supplies an image (item 12). */\n'
     '#define BIOS (*ciuki_bios)\n',
     3),
    # Item 12: the initialised video BIOS image the vbe/int10 path would have
    # copied (BIOSseg << 4) reaches the driver through the platform's rom
    # service, with upstream's own validation (xddx_video_bios).
    ('atipreinit.c',
     '    if (ConfiguredMonitor && !(flags & PROBE_DETECT))\n',
     '    /* CiukiOS view (PATCHES.md item 12): without the vbe module, the\n'
     '     * initialised video BIOS image (the C000h segment the int10 view\n'
     '     * above copies) comes from the platform rom service, validated as\n'
     '     * above: 55h AAh signature, nonzero size byte, at most BIOS_SIZE. */\n'
     '    if (!BIOSSize && !(flags & PROBE_DETECT))\n'
     '        BIOSSize = xddx_video_bios(pScreenInfo, BIOS, BIOS_SIZE);\n'
     '\n'
     '    if (ConfiguredMonitor && !(flags & PROBE_DETECT))\n',
     12),
    # Item 13: firmware scanout kept (lead decision 2026-11-20, f2-114 rule):
    # while the screen is the firmware's own mode, entering and leaving the
    # VT neither pulse CRTC_EN, blank, pan nor program CRTC/PLL/LCD/DSP/DAC;
    # only the draw engine and the cursor registers are loaded.
    ('atilock.c',
     '        outr(CRTC_GEN_CNTL, tmp | CRTC_EN);\n'
     '        outr(CRTC_GEN_CNTL, tmp);\n'
     '        outr(CRTC_GEN_CNTL, tmp | CRTC_EN);\n',
     '        /* CiukiOS view (PATCHES.md item 13): no CRTC reset pulse while\n'
     '         * the firmware\'s scanout is kept; the final value is written. */\n'
     '        {\n'
     '            extern int ciuki_m64_scanout_kept(void);\n'
     '            if (!ciuki_m64_scanout_kept())\n'
     '            {\n'
     '                outr(CRTC_GEN_CNTL, tmp | CRTC_EN);\n'
     '                outr(CRTC_GEN_CNTL, tmp);\n'
     '            }\n'
     '        }\n'
     '        outr(CRTC_GEN_CNTL, tmp | CRTC_EN);\n',
     13),
    ('atilock.c',
     '        outr(CRTC_GEN_CNTL, pATI->LockData.crtc_gen_cntl | CRTC_EN);\n'
     '        outr(CRTC_GEN_CNTL, pATI->LockData.crtc_gen_cntl);\n'
     '        outr(CRTC_GEN_CNTL, pATI->LockData.crtc_gen_cntl | CRTC_EN);\n',
     '        /* CiukiOS view (PATCHES.md item 13), as in ATIUnlock. */\n'
     '        {\n'
     '            extern int ciuki_m64_scanout_kept(void);\n'
     '            if (!ciuki_m64_scanout_kept())\n'
     '            {\n'
     '                outr(CRTC_GEN_CNTL, pATI->LockData.crtc_gen_cntl | CRTC_EN);\n'
     '                outr(CRTC_GEN_CNTL, pATI->LockData.crtc_gen_cntl);\n'
     '            }\n'
     '        }\n'
     '        outr(CRTC_GEN_CNTL, pATI->LockData.crtc_gen_cntl | CRTC_EN);\n',
     13),
    ('aticonsole.c',
     '    /* Possibly blank the screen */\n'
     '    if (pScreen)\n'
     '       (void)ATISaveScreen(pScreen, SCREEN_SAVER_ON);\n'
     '\n'
     '    /* Position the screen */\n'
     '    (*pScreenInfo->AdjustFrame)(ADJUST_FRAME_ARGS(pScreenInfo,\n'
     '        pScreenInfo->frameX0, pScreenInfo->frameY0));\n',
     '    /* CiukiOS view (PATCHES.md item 13): the firmware\'s scanout is\n'
     '     * neither blanked nor panned while it is kept. */\n'
     '    {\n'
     '        extern int ciuki_m64_scanout_kept(void);\n'
     '        if (!ciuki_m64_scanout_kept())\n'
     '        {\n'
     '    /* Possibly blank the screen */\n'
     '    if (pScreen)\n'
     '       (void)ATISaveScreen(pScreen, SCREEN_SAVER_ON);\n'
     '\n'
     '    /* Position the screen */\n'
     '    (*pScreenInfo->AdjustFrame)(ADJUST_FRAME_ARGS(pScreenInfo,\n'
     '        pScreenInfo->frameX0, pScreenInfo->frameY0));\n'
     '        }\n'
     '    }\n',
     13),
    ('atimode.c',
     'ATIModeSet\n'
     '(\n'
     '    ScrnInfoPtr pScreenInfo,\n'
     '    ATIPtr      pATI,\n'
     '    ATIHWPtr    pATIHW\n'
     ')\n'
     '{\n',
     'ATIModeSet\n'
     '(\n'
     '    ScrnInfoPtr pScreenInfo,\n'
     '    ATIPtr      pATI,\n'
     '    ATIHWPtr    pATIHW\n'
     ')\n'
     '{\n'
     '    /* CiukiOS view (PATCHES.md item 13): while the firmware\'s scanout\n'
     '     * is kept, only the draw engine and hardware cursor registers of\n'
     '     * pATIHW are loaded (ciuki/m64_port.c, with ATIMach64Set). */\n'
     '    {\n'
     '        extern Bool ciuki_m64_keep_scanout(ATIPtr, ATIHWPtr);\n'
     '        if (ciuki_m64_keep_scanout(pATI, pATIHW))\n'
     '            return;\n'
     '    }\n',
     13),
]


def render():
    views = {}
    for name in sorted({p[0] for p in PATCHES}):
        code = (SRC / name).read_text()
        for file, old, new, _ in PATCHES:
            if file != name:
                continue
            if code.count(old) != 1:
                raise ValueError(f'{name}: patch anchor not found exactly once: {old!r}')
            code = code.replace(old, new)
        header = (f'/* GENERATED by ciuki/generate.py from upstream/src/{name} of xf86-video-mach64 6.9.7.\n'
                  ' * Do not edit: change generate.py and ../PATCHES.md. */\n'
                  f'#line 1 "xf86-video-mach64-6.9.7/src/{name}"\n')
        views[name] = header + code
    return views


def verify():
    listed = set()
    for row in (ROOT / 'SHA256SUMS').read_text().splitlines():
        digest, name = row.split('  ', 1)
        listed.add(name)
        if hashlib.sha256((ROOT / name).read_bytes()).hexdigest() != digest:
            raise ValueError('upstream file changed: ' + name)
    actual = {str(p.relative_to(ROOT)) for p in (ROOT / 'upstream').rglob('*') if p.is_file()}
    if actual != listed:
        raise ValueError('upstream file inventory changed: ' + repr(sorted(actual ^ listed)))
    return len(listed)


def main():
    if '--sums' in sys.argv:
        rows = []
        for p in sorted((ROOT / 'upstream').rglob('*')):
            if p.is_file():
                rows.append(f'{hashlib.sha256(p.read_bytes()).hexdigest()}  {p.relative_to(ROOT)}')
        (ROOT / 'SHA256SUMS').write_text('\n'.join(rows) + '\n')
    count = verify()
    check = '--check' in sys.argv
    for name, content in render().items():
        path = ROOT / 'ciuki/gen' / name
        if check:
            if not path.is_file() or path.read_text() != content:
                raise ValueError('stale generated view: ' + name)
        else:
            path.parent.mkdir(exist_ok=True)
            path.write_text(content)
    print(f'Mach64 DDX: {count} pristine release files and the generated compilation view PASS')


if __name__ == '__main__':
    main()
