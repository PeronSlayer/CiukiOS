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
    'ddc.c': (HEADERS / 'src/ddc.c', 'xorg-server-1.7.7/hw/xfree86/ddc/ddc.c'),
    'vbe.h': (HEADERS / 'include/vbe.h', 'xorg-server-1.7.7/hw/xfree86/vbe/vbe.h'),
    'vbeModes.h': (HEADERS / 'include/vbeModes.h', 'xorg-server-1.7.7/hw/xfree86/vbe/vbeModes.h'),
    'vbe.c': (HEADERS / 'src/vbe.c', 'xorg-server-1.7.7/hw/xfree86/vbe/vbe.c'),
    'vbeModes.c': (HEADERS / 'src/vbeModes.c', 'xorg-server-1.7.7/hw/xfree86/vbe/vbeModes.c'),
}
# (id, file, upstream text, replacement); explained in
# third_party/xorg-server-headers/PATCHES.md
PATCHES = [
    ('D1', 'ddc.c',
     '\t    EDID_block = xrealloc(EDID_block, EDID1_LEN * (1+n));',
     '\t    unsigned char *grown = xrealloc(EDID_block, EDID1_LEN * (1+n));\n'
     '\t    if (!grown) { xfree(EDID_block); return NULL; }\n'
     '\t    EDID_block = grown;'),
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


def native_views(check):
    """Whole-file native views (the #include lines stay) of two X server units
    the shared layer compiles once for every native port; PATCHES.md N1-N5."""
    def patch(text, ident, old, new):
        if text.count(old) != 1:
            raise SystemExit('%s: patch anchor changed' % ident)
        return text.replace(old, new)
    def emit(text, ids, label, target):
        text = ('/* Generated by xddx/generate.py, %s; see PATCHES.md. */\n#line 1 "%s"\n' % (ids, label)) + text
        if check:
            if not target.is_file() or target.read_text() != text:
                raise SystemExit('stale native view: %s' % target)
        else:
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_text(text)
    text = (XSERVER / 'src/vgaHW.c').read_text()
    old = '    hwp = VGAHWPTRLVAL(scrp) = xnfcalloc(sizeof(vgaHWRec), 1);\n'
    text = patch(text, 'N1', old, old + '    if (!hwp) return FALSE; /* CiukiOS N1: allocation can fail without exiting the server. */\n')
    text = patch(text, 'N4', '        xfree(hwp);\n\treturn FALSE;',
                 '        vgaHWFreeRegs(&hwp->SavedReg); /* CiukiOS N4 */\n        vgaHWFreeRegs(&hwp->ModeReg);\n'
                 '        VGAHWPTRLVAL(scrp) = NULL;\n        xfree(hwp);\n\treturn FALSE;')
    text = patch(text, 'N5', '    if (!vgaHWAllocRegs(dst))\n\treturn FALSE;',
                 '    if (!vgaHWAllocRegs(dst)) {\n        memset(dst, 0, sizeof(*dst)); /* CiukiOS N5 */\n        return FALSE;\n    }')
    emit(text, 'N1/N4/N5', 'xorg-server-1.7.7/hw/xfree86/vgahw/vgaHW.c', XSERVER / 'ciuki/gen/vgaHW.c')
    text = (XSERVER / 'src/xf86i2c.c').read_text()
    a = text.index('  struct timeval begin, cur;')
    b = text.index('\n}\n', a)
    text = text[:a] + '  if (usec > 0) xddx_usleep((unsigned)usec); /* CiukiOS N2: platform delay service. */' + text[b:]
    emit(text, 'N2', 'xorg-server-1.7.7/hw/xfree86/i2c/xf86i2c.c', XSERVER / 'ciuki/gen/xf86i2c.c')


def main():
    args = [a for a in sys.argv[1:] if not a.startswith('--')]
    trees = [(ROOT / a) if not Path(a).is_absolute() else Path(a) for a in args] or [XSERVER, ROOT / 'third_party/xf86-video-vesa-2.3.0', ROOT / 'third_party/xf86-video-s3virge-1.10.4']
    native_views('--check' in sys.argv)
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
