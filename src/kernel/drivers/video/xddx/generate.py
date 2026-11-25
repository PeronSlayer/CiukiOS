#!/usr/bin/env python3
"""Compilation views of pristine X.Org sources for the DDX ports.

Shared by every lane. Imported files under third_party are never edited:
a view is the upstream text with every #include directive turned into a
comment on its line (I1: the firmware profile supplies the server vocabulary;
the including unit includes xddx/include/xserver.h and the views in dependency
order), with the listed replacements (each must match exactly once) and a
#line directive naming the upstream file.

Run directly, this module writes or checks (--check) the views of the X
server parts the layer itself owns in xddx/gen/: the vendored headers of
third_party/xorg-server-headers (PATCHES.md), plus defmodes.inc from its
vesamodes/extramodes following upstream modeline2c.awk. verify(tree) accepts
both flat and upstream/ inventories, so driver generators use the same API.
--sums deliberately rewrites the named trees' manifests. Without tree
arguments, verify the server, VESA and ViRGE trees. --check never writes.
"""
from pathlib import Path
import hashlib
import re
import sys

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[4]
HEADERS = ROOT / 'third_party/xorg-server-headers'
XSERVER = HEADERS
INCLUDE = re.compile(r'(?m)^([ \t]*#[ \t]*include\b[^\n]*)$')

SOURCES = {
    'xf86gtf.c': (HEADERS / 'src/xf86gtf.c', 'xorg-server-1.7.7/hw/xfree86/modes/xf86gtf.c'),
    'xf86EdidModes.c': (HEADERS / 'src/xf86EdidModes.c', 'xorg-server-1.7.7/hw/xfree86/modes/xf86EdidModes.c'),
    'xf86Modes.c': (HEADERS / 'src/xf86Modes.c', 'xorg-server-1.7.7/hw/xfree86/modes/xf86Modes.c'),
    'xf86Mode.c': (HEADERS / 'src/xf86Mode.c', 'xorg-server-1.7.7/hw/xfree86/common/xf86Mode.c'),
    'xf86cvt.c': (HEADERS / 'src/xf86cvt.c', 'xorg-server-1.7.7/hw/xfree86/modes/xf86cvt.c'),
    'xf86i2c.c': (HEADERS / 'src/xf86i2c.c', 'xorg-server-1.7.7/hw/xfree86/i2c/xf86i2c.c'),
    'ddc.c': (HEADERS / 'src/ddc.c', 'xorg-server-1.7.7/hw/xfree86/ddc/ddc.c'),
    'interpret_edid.c': (HEADERS / 'src/interpret_edid.c', 'xorg-server-1.7.7/hw/xfree86/ddc/interpret_edid.c'),
    'vbe.h': (HEADERS / 'include/vbe.h', 'xorg-server-1.7.7/hw/xfree86/vbe/vbe.h'),
    'vbeModes.h': (HEADERS / 'include/vbeModes.h', 'xorg-server-1.7.7/hw/xfree86/vbe/vbeModes.h'),
    'vbe.c': (HEADERS / 'src/vbe.c', 'xorg-server-1.7.7/hw/xfree86/vbe/vbe.c'),
    'vbeModes.c': (HEADERS / 'src/vbeModes.c', 'xorg-server-1.7.7/hw/xfree86/vbe/vbeModes.c'),
}
# (id, file, upstream text, replacement); explained in
# third_party/xorg-server-headers/PATCHES.md
# Complete named functions only; the native server already supplies the other
# mode-policy functions, and has no text xorg.conf parser. No function body is
# replaced by a stub. Preserve the original copyright/license prefix.
SELECTIONS = {
    'xf86Modes.c': ('xf86ModeHSync', 'xf86ModeVRefresh', 'xf86ModeWidth',
                    'xf86ModeHeight', 'xf86DuplicateMode', 'xf86ModesEqual', 'xf86ModesAdd',
                    'xf86ModeIsReduced', 'xf86PruneDuplicateModes'),
    'xf86Mode.c': ('xf86ModeStatusToString',),
}
PATCHES = [
    ('CVT3', 'xf86cvt.c', '        VBackPorch = VSyncAndBackPorch - VSync;',
     '        VBackPorch = VSyncAndBackPorch - VSync; (void)VBackPorch;'),
    ('GTF3', 'xf86gtf.c', '    v_back_porch = vsync_plus_bp - V_SYNC_RQD;',
     '    v_back_porch = vsync_plus_bp - V_SYNC_RQD; (void)v_back_porch;'),
    ('GTF4', 'xf86gtf.c', '    v_frame_rate = interlaced ? v_field_rate / 2.0 : v_field_rate;',
     '    v_frame_rate = interlaced ? v_field_rate / 2.0 : v_field_rate; (void)v_frame_rate;'),
    ('EM5', 'xf86EdidModes.c', 'i < sizeof(DMTModes) / sizeof(DisplayModeRec)',
     'i < (int)(sizeof(DMTModes) / sizeof(DisplayModeRec))'),
    ('GTF1', 'xf86gtf.c', '    DisplayModeRec *mode = xnfcalloc(1, sizeof(DisplayModeRec));',
     '    if (!xddx_cvt_valid(h_pixels, v_lines, freq) || !freq) return NULL;\n'
     '    DisplayModeRec *mode = xnfcalloc(1, sizeof(DisplayModeRec));\n'
     '    if (!mode) return NULL;'),
    ('GTF2', 'xf86gtf.c', '    xf86SetModeDefaultName(mode);',
     '    xf86SetModeDefaultName(mode);\n    if (!mode->name) { xfree(mode); return NULL; }'),
    ('EM1', 'xf86EdidModes.c', '    Mode = xnfcalloc(1, sizeof(DisplayModeRec));',
     '    Mode = xnfcalloc(1, sizeof(DisplayModeRec));\n    if (!Mode) return NULL;'),
    ('EM2', 'xf86EdidModes.c', '    xf86SetModeDefaultName(Mode);',
     '    xf86SetModeDefaultName(Mode);\n    if (!Mode->name) { xfree(Mode); return NULL; }'),
    ('EM3', 'xf86EdidModes.c', '    Mode->HDisplay = 1366;',
     '    if (!Mode) continue;\n    Mode->HDisplay = 1366;'),
    ('EM4', 'xf86EdidModes.c', '    xf86DrvMsg (scrnIndex, X_INFO, "EDID vendor',
     '    if (!DDC) return NULL;\n    xf86DrvMsg (scrnIndex, X_INFO, "EDID vendor'),
    ('CVT1', 'xf86cvt.c', '    DisplayModeRec  *Mode = xnfcalloc(1, sizeof(DisplayModeRec));',
     '    if (!xddx_cvt_valid(HDisplay, VDisplay, VRefresh)) return NULL;\n'
     '    DisplayModeRec *Mode = xnfcalloc(1, sizeof(DisplayModeRec));\n'
     '    if (!Mode) return NULL;'),
    ('CVT2', 'xf86cvt.c', '        Mode->name = xnfalloc(strlen(Name) + 1);',
     '        Mode->name = xnfalloc(strlen(Name) + 1);\n'
     '        if (!Mode->name) { xfree(Mode); return NULL; }'),
    ('MODE1', 'xf86Modes.c', '    *pNew = *pMode;',
     '    if (!pNew) return NULL;\n    *pNew = *pMode;'),
    ('MODE2', 'xf86Modes.c', '    return pNew;',
     '    if (!pNew->name) { xfree(pNew); return NULL; }\n    return pNew;'),
    ('I2C3', 'xf86i2c.c', 'xf86I2CBusInit(I2CBusPtr b) \n{', 'xf86I2CBusInit(I2CBusPtr b) \n{\n    if (!xddx_driver_i2c()) return FALSE;'),
    ('DDC18', 'ddc.c', '    int old, count;\n', '    unsigned int old;\n    int count;\n'),
    ('DDC16', 'ddc.c', '    if (!d_new) return NULL;', '    if (!d_new) { xfree(s_block); return NULL; }'),
    ('DDC17', 'ddc.c', '\t    if (!DDC_checksum(R_Buffer, EDID1_LEN))', '\t    if ((!block ? xddx_edid_header(R_Buffer) : TRUE) && !DDC_checksum(R_Buffer, EDID1_LEN))'),
    ('DDC11', 'ddc.c', '    s_start = find_start(s_ptr);\n    if (s_start==-1) return NULL;', '    if (s_ptr == NULL) return NULL;\n    s_start = find_start(s_ptr);\n    if (s_start==-1) { xfree(s_ptr); return NULL; }'),
    ('DDC12', 'ddc.c', '    if (!d_block) return NULL;', '    if (!d_block) { xfree(s_ptr); return NULL; }'),
    ('DDC13', 'ddc.c', '    d_block=xalloc(EDID1_LEN);', '    d_block=xcalloc(1, EDID1_LEN);'),
    ('DDC14', 'ddc.c', '    if (d_block && DDC_checksum(d_block,EDID1_LEN)) return NULL;', '    if (DDC_checksum(d_block,EDID1_LEN)) { xfree(d_block); return NULL; }'),
    ('DDC15', 'ddc.c', '{\n    ScrnInfoPtr pScrn = xf86Screens[scrnIndex];\n    unsigned char *EDID_block = NULL;\n    xf86MonPtr tmp = NULL;\n    int sigio;', '{\n    if (scrnIndex < 0 || scrnIndex >= MAXSCREENS || !xf86Screens[scrnIndex]) return NULL;\n    ScrnInfoPtr pScrn = xf86Screens[scrnIndex];\n    unsigned char *EDID_block = NULL;\n    xf86MonPtr tmp = NULL;\n    int sigio;'),
    ('I2C1', 'xf86i2c.c', '  struct timeval begin, cur;\n  long d_secs, d_usecs;\n  long diff;\n\n  if (usec > 0) {\n    X_GETTIMEOFDAY(&begin);\n    do {\n      /* It would be nice to use {xf86}usleep, \n       * but usleep (1) takes >10000 usec !\n       */\n      X_GETTIMEOFDAY(&cur);\n      d_secs  = (cur.tv_sec - begin.tv_sec);\n      d_usecs = (cur.tv_usec - begin.tv_usec);\n      diff = d_secs*1000000 + d_usecs;\n    } while (diff>=0 && diff< (usec + 1));\n  }', '  (void)b;\n  if (usec > 0) xddx_usleep((unsigned)usec);'),
    ('I2C2', 'xf86i2c.c', '        *pppI2CBus = xnfrealloc(*pppI2CBus, n * sizeof(I2CBusPtr));\n\t(*pppI2CBus)[n - 1] = pI2CBus;', '        I2CBusPtr *grown = xnfrealloc(*pppI2CBus, n * sizeof(I2CBusPtr));\n        if (!grown) { xfree(*pppI2CBus); *pppI2CBus = NULL; return 0; }\n        *pppI2CBus = grown;\n\t(*pppI2CBus)[n - 1] = pI2CBus;'),
    ('DDC1', 'ddc.c', '    if (!s_ptr) return NULL;', '    if (!s_ptr) { xfree(d_new); xfree(s_block); return NULL; }'),
    ('DDC2', 'ddc.c', '    options = xnfalloc(sizeof(DDCOptions));\n', '    options = xnfalloc(sizeof(DDCOptions));\n    if (!options) return NULL;\n'),
    ('DDC3', 'ddc.c', '\tdev = xf86CreateI2CDevRec();\n', '\tdev = xf86CreateI2CDevRec();\n        if (!dev) return NULL;\n'),
    ('DDC4', 'ddc.c', '\t    xf86DrvMsg(pBus->scrnIndex, X_PROBED, "No DDC2 device\\n");\n\t    return NULL;', '\t    xf86DrvMsg(pBus->scrnIndex, X_PROBED, "No DDC2 device\\n");\n            xfree(dev);\n\t    return NULL;'),
    ('DDC5', 'ddc.c', '\t    EDID_block = xrealloc(EDID_block, EDID1_LEN * (1+n));\n', '            unsigned char *grown = xrealloc(EDID_block, EDID1_LEN * (1+n));\n            if (!grown) { xfree(EDID_block); return NULL; }\n            EDID_block = grown;\n'),
    ('DDC6', 'ddc.c', '\t\tDDC2Read(dev, i+1, EDID_block + (EDID1_LEN * (1+i)));', '                if (!DDC2Read(dev, i+1, EDID_block + (EDID1_LEN * (1+i)))) {\n                    xfree(EDID_block); return NULL;\n                }'),
    ('DDC7', 'ddc.c', '    if (tmp && complete)\n', '    if (!tmp) xfree(EDID_block);\n\n    if (tmp && complete)\n'),
    ('DDC8', 'ddc.c', '\ttmp = xf86InterpretEDID(scrnIndex,EDID_block);\n', '\ttmp = xf86InterpretEDID(scrnIndex,EDID_block);\n        if (!tmp) xfree(EDID_block);\n'),
    ('DDC9', 'ddc.c', 'xf86DoEEDID(int scrnIndex, I2CBusPtr pBus, Bool complete)\n{\n', 'xf86DoEEDID(int scrnIndex, I2CBusPtr pBus, Bool complete)\n{\n    if (scrnIndex < 0 || scrnIndex >= MAXSCREENS || !xf86Screens[scrnIndex] || !pBus) return NULL;\n'),
    ('DDC10', 'ddc.c', 'xf86DoDisplayID(int scrnIndex, I2CBusPtr pBus)\n{\n', 'xf86DoDisplayID(int scrnIndex, I2CBusPtr pBus)\n{\n    if (scrnIndex < 0 || scrnIndex >= MAXSCREENS || !xf86Screens[scrnIndex] || !pBus) return NULL;\n'),
    ('B1', 'vbe.c',
     '    while (modes[i] != 0xffff)\n\ti++;\n    block->VideoModePtr = xalloc(sizeof(CARD16) * i + 1);\n',
     '    while (i < XDDX_VBE_MODE_LIMIT && modes[i] != 0xffff)\n\ti++;\n'
     '    block->VideoModePtr = xalloc(sizeof(CARD16) * (i + 1));\n'),
    ('B2', 'vbe.c',
     '    mode = xf86CVTMode(data->hsize, data->vsize, PANEL_HZ, 1, 0);\n\n'
     '    pScrn->monitor->nHsync = 1;\n'
     '    pScrn->monitor->hsync[0].lo = 31.5;\n'
     '    pScrn->monitor->hsync[0].hi = (float)mode->Clock / (float)mode->HTotal;\n'
     '    pScrn->monitor->nVrefresh = 1;\n'
     '    pScrn->monitor->vrefresh[0].lo = 56.0;\n'
     '    pScrn->monitor->vrefresh[0].hi =\n'
     '\t(float)mode->Clock*1000.0 / (float)mode->HTotal / (float)mode->VTotal;\n\n'
     '    xfree(mode);\n',
     '    xddx_panel_ranges(pScrn, data->hsize, data->vsize); /* CiukiOS: PATCHES.md B2 */\n'),
    ('B3', 'vbe.c', '    const float PANEL_HZ = 60.0;\n', ''),
    ('B5', 'vbe.c',
     '    block = xcalloc(sizeof(VbeModeInfoBlock), 1);\n',
     '    block = xcalloc(sizeof(VbeModeInfoBlock) + 1, 1);\n'),
    ('B6', 'vbe.c',
     '\t    block->MaxPixelClock = *(CARD32*)(((char*)pVbe->memory) + 62);\n',
     '\t    memcpy(&block->MaxPixelClock, ((char*)pVbe->memory) + 62, sizeof(CARD32));\n'),
    ('B4', 'vbe.c',
     '            ((*(CARD16*)(x)) | (*(((CARD16*)(x) + 1))) << 16)\n',
     '            ((*(CARD16*)(x)) | (CARD32)(*(((CARD16*)(x) + 1))) << 16)\n'),
    ('M1', 'vbeModes.c',
     '\t    pMode->HSync = (float)best->Clock * 1000.0 / best->HTotal + 0.5;\n'
     '\t    pMode->VRefresh = pMode->HSync / best->VTotal + 0.5;\n',
     '\t    pMode->HSync = (best->Clock * 1000 + best->HTotal / 2) / best->HTotal;\n'
     '\t    pMode->VRefresh = (pMode->HSync + best->VTotal / 2) / best->VTotal;\n'),
    ('M2', 'vbeModes.c',
     '\t    data->block->RefreshRate = ((double)(data->block->PixelClock) /\n'
     '                       (double)(best->HTotal * best->VTotal)) * 100;\n',
     '\t    data->block->RefreshRate = (CARD16)(((unsigned long long)data->block->PixelClock * 100) /\n'
     '                       (unsigned long long)(best->HTotal * best->VTotal));\n'),
]


SKIP = {'SHA256SUMS', 'UPSTREAM.json', 'PATCHES.md', 'NOTICE.txt', 'README.md'}
FLAGS = {
    '': '0',
    '+hsync +vsync': 'V_PHSYNC | V_PVSYNC',
    '+hsync -vsync': 'V_PHSYNC | V_NVSYNC',
    '-hsync +vsync': 'V_NHSYNC | V_PVSYNC',
    '-hsync -vsync': 'V_NHSYNC | V_NVSYNC',
    '+hsync +vsync interlace': 'V_PHSYNC | V_PVSYNC | V_INTERLACE',
    '+hsync -vsync interlace': 'V_PHSYNC | V_NVSYNC | V_INTERLACE',
    '-hsync +vsync interlace': 'V_NHSYNC | V_PVSYNC | V_INTERLACE',
    '-hsync -vsync interlace': 'V_NHSYNC | V_NVSYNC | V_INTERLACE',
}
MODELINE = re.compile(r'^[a-zA-Z]+[ \t]+[^ \t]+[ \t0-9.]+')


def files(tree):
    """Imported files: everything except the port's own records and code."""
    return sorted(str(p.relative_to(tree)) for p in tree.rglob('*')
                  if p.is_file() and p.name not in SKIP and 'ciuki' not in p.relative_to(tree).parts)


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def verify(tree, rewrite=False):
    sums = tree / 'SHA256SUMS'
    if rewrite:
        sums.write_text(''.join('%s  %s\n' % (digest(tree / n), n) for n in files(tree)))
    listed = dict(reversed(row.split('  ', 1)) for row in sums.read_text().splitlines())
    if sorted(listed) != files(tree):
        raise SystemExit('%s: imported file inventory changed: %s' % (tree.name, sorted(set(listed) ^ set(files(tree)))))
    for name, value in listed.items():
        if digest(tree / name) != value:
            raise SystemExit('%s: imported file changed: %s' % (tree.name, name))
    return len(listed)


def defmodes():
    out = ['/* Generated by xddx/generate.py from data/vesamodes and data/extramodes of\n'
           ' * third_party/xorg-server-headers (xorg-server 1.7.7), following the\n'
           ' * server\'s modeline2c.awk. Do not edit. Fields: name, clock kHz, H display/\n'
           ' * sync start/sync end/total, V display/sync start/sync end/total, flags. */\n']
    row = '    {"%s", %d, {%d, %d, %d, %d}, {%d, %d, %d, %d}, %s},\n'
    for source in ('vesamodes', 'extramodes'):
        for line in (XSERVER / 'data' / source).read_text().splitlines():
            if line[:8].lower() != 'modeline':
                continue
            f = line.split()
            flags = FLAGS[MODELINE.sub('', line).lower().strip()]
            clock = float(f[2])
            h = [float(v) for v in f[3:7]]
            v = [float(x) for x in f[7:11]]
            # awk prints %d of a number by truncation toward zero
            out.append(row % (f[1].strip('"'), int(clock * 1000), *map(int, h), *map(int, v), flags))
            out.append(row % ('%dx%d' % (int(h[0] / 2), int(v[0] / 2)), int(clock * 500),
                              *(int(x / 2) for x in h), *(int(x / 2) for x in v), flags + ' | V_DBLSCAN'))
    return ''.join(out)



def render(sources, patches):
    out = {}
    for name, (path, label) in sources.items():
        text = path.read_text(encoding='latin-1')
        applied = []
        if name in SELECTIONS:
            prefix = text[:text.index('*/') + 2]
            selected = [prefix]
            for symbol in SELECTIONS[name]:
                matches = list(re.finditer(r'(?m)^[A-Za-z_][A-Za-z_ *]*\n' + re.escape(symbol) + r' ?\(', text))
                if len(matches) != 1:
                    raise ValueError('function selection changed: ' + symbol)
                start = matches[0].start()
                end = re.search(r'(?m)^}', text[matches[0].end():])
                if not end:
                    raise ValueError('function end absent: ' + symbol)
                selected.append(text[start:matches[0].end() + end.end()])
            text = '\n\n'.join(selected) + '\n'
            applied.append('MODE3')
        for ident, target, old, new in patches:
            if target != name:
                continue
            if text.count(old) != 1:
                raise ValueError('patch %s does not match exactly once' % ident)
            text = text.replace(old, new)
            applied.append(ident)
        text, includes = INCLUDE.subn(lambda m: '/* CiukiOS I1: ' + m.group(1).strip() + ' */', text)
        if includes:
            applied.insert(0, 'I1(%d)' % includes)
        head = ('/* Generated by generate.py from %s (sha256 %s).\n'
                ' * Patches applied: %s. See PATCHES.md. Do not edit. */\n#line 1 "%s"\n'
                % (label, digest(path), ' '.join(applied) or 'none', label))
        out[name] = (head + text).encode('latin-1')
    return out


def write(folder, views, check):
    for name, content in views.items():
        path = folder / (name + '.inc')  # .inc: never picked up as a kernel source
        if check:
            if not path.exists() or path.read_bytes() != content:
                raise ValueError('stale generated view: ' + str(path))
        else:
            path.write_bytes(content)
    if check:
        extra = {p.name for p in folder.iterdir()} - {name + '.inc' for name in views}
        if extra:
            raise ValueError('unexpected files in ' + str(folder) + ': ' + ', '.join(sorted(extra)))


def main():
    args = [a for a in sys.argv[1:] if not a.startswith('--')]
    trees = [(ROOT / a) if not Path(a).is_absolute() else Path(a) for a in args] or [XSERVER, ROOT / 'third_party/xf86-video-vesa-2.3.0', ROOT / 'third_party/xf86-video-s3virge-1.10.4']
    counted = [(t.name, verify(t, '--sums' in sys.argv)) for t in trees]
    write(HERE / 'gen', render(SOURCES, PATCHES), '--check' in sys.argv)
    target = HERE / 'defmodes.inc'
    text = defmodes()
    if '--check' in sys.argv:
        if not target.exists() or target.read_text() != text:
            raise SystemExit('stale generated file: xddx/defmodes.inc')
    else:
        target.write_text(text)
    print('xddx: ' + ', '.join('%s %d files verified' % c for c in counted) + '; default modes current')


if __name__ == '__main__':
    main()
