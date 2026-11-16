#!/usr/bin/env python3
"""Compilation views of pristine X.Org sources for the DDX ports.

Shared by every lane. upstream/ trees under third_party are never edited:
a view is the upstream text with every #include directive turned into a
comment on its line (I1: the X server headers do not exist in CiukiOS; the
including unit includes xddx/include/xserver.h and the views in dependency
order), with the listed replacements (each must match exactly once) and a
#line directive naming the upstream file.

Run directly, this module writes or checks (--check) the views of the X
server parts the layer itself owns in xddx/gen/: the vendored headers of
third_party/xorg-server-headers and the VBE module of
third_party/xorg-server-1.7.7-vbe (PATCHES.md in those directories).
A driver lane calls render()/verify()/write() from its own generate.py.
"""
from pathlib import Path
import hashlib
import re
import sys

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[4]
HEADERS = ROOT / 'third_party/xorg-server-headers'
VBE = ROOT / 'third_party/xorg-server-1.7.7-vbe'
INCLUDE = re.compile(r'(?m)^([ \t]*#[ \t]*include\b[^\n]*)$')

SOURCES = {
    'vbe.h': (HEADERS / 'upstream/hw/xfree86/vbe/vbe.h', 'xorg-server-1.7.7/hw/xfree86/vbe/vbe.h'),
    'vbeModes.h': (HEADERS / 'upstream/hw/xfree86/vbe/vbeModes.h', 'xorg-server-1.7.7/hw/xfree86/vbe/vbeModes.h'),
    'vbe.c': (VBE / 'upstream/hw/xfree86/vbe/vbe.c', 'xorg-server-1.7.7/hw/xfree86/vbe/vbe.c'),
    'vbeModes.c': (VBE / 'upstream/hw/xfree86/vbe/vbeModes.c', 'xorg-server-1.7.7/hw/xfree86/vbe/vbeModes.c'),
}
# (id, file, upstream text, replacement); explained in
# third_party/xorg-server-1.7.7-vbe/PATCHES.md
PATCHES = [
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


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def verify(root):
    """Every file under root/upstream matches root/SHA256SUMS, and nothing else is there."""
    listed = set()
    for row in (root / 'SHA256SUMS').read_text().splitlines():
        value, name = row.split('  ', 1)
        listed.add(name)
        if digest(root / name) != value:
            raise ValueError('upstream file changed: ' + str(root / name))
    actual = {str(p.relative_to(root)) for p in (root / 'upstream').rglob('*') if p.is_file()}
    if actual != listed:
        raise ValueError('upstream file inventory changed: ' + str(root))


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


def main():
    check = '--check' in sys.argv
    verify(HEADERS)
    verify(VBE)
    write(HERE / 'gen', render(SOURCES, PATCHES), check)
    print('xddx: pristine X server headers and VBE module, generated views PASS')


if __name__ == '__main__':
    main()
