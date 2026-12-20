#!/usr/bin/env python3
"""Whole-function compilation view of the pinned Glide VSA-100 routines.

No register algorithm is reimplemented. Original bodies, comments and their
license are retained; only the platform header and local symbol names change.
"""
from pathlib import Path
import hashlib
import re
import sys
from decimal import Decimal

ROOT = Path(__file__).resolve().parents[1]
H5 = ROOT / 'glide3x/h5'
AA_TABLE_SHA256 = '0ef0a3e377522f6513d8e9bb5f17ecec41531145b99e4ad047b9e3959d7a6d55'


def function(text, name):
    import re
    found = re.search(r'(?m)^(?:static\s+)?(?:void|FxU32|FxI32)\s+' + name + r'\s*\(', text)
    if not found:
        raise ValueError('missing upstream function ' + name)
    start = found.start()
    at = text.index('{', found.end())
    depth = 1
    # These pinned bodies contain balanced braces in comments as well.
    end = at + 1
    while depth:
        depth += (text[end] == '{') - (text[end] == '}')
        end += 1
    return text[start:end] + '\n'


def render():
    lin = (H5 / 'minihwc/lin_mode.c').read_text()
    init = (H5 / 'cinit/h3cinit.c').read_text()
    gsst = (H5 / 'glide3/src/gsst.c').read_text()
    hwc = (H5 / 'minihwc/minihwc.c').read_text()
    gpci = (H5 / 'glide3/src/gpci.c').read_text()
    defs = (H5 / 'incsrc/h3defs.h').read_text()
    tables = gpci[gpci.index('  _GlideRoot.environment.aaXOffset[1][0]'):gpci.index('  /*\n   * AJB-  Support the slightly silly')]
    # gpci.c has unrelated, listed identity-only patches. Pin the exact
    # original table block separately rather than accepting arbitrary edits.
    if hashlib.sha256(tables.encode()).hexdigest() != AA_TABLE_SHA256:
        raise ValueError('upstream AA table block changed')
    defaults = dict(re.findall(r'#define\s+((?:PRI|SEC)BUFVTX\w+)\s+"([^"]+)"', defs))
    def jitter_default(match):
        name, symbol = match.groups()
        scaled = Decimal(defaults[symbol])*16
        if scaled != int(scaled):
            raise ValueError('inexact fixed-point jitter default: ' + symbol)
        # gpci.c GLIDE_34GETENV adds 8 after the signed conversion. The
        # old *_DEF_VAL constants are different and explicitly deprecated.
        return 'GLIDE_34GETENV(' + name + ', ' + str((int(scaled)+8)&127) + 'u)'
    tables = re.sub(r'GLIDE_34GETENV\(("[^"]+"),\s*(\w+)\)', jitter_default, tables)
    # The legacy two-sample-per-chip table predates four-chip boards and
    # contains four entries. Repeat its existing pairs for chips 2/3.
    tables += ('\n  for (unsigned i = 4; i < 8; i++) {\n'
               '    _GlideRoot.environment.aaXOffset[1][i] = _GlideRoot.environment.aaXOffset[1][i-4];\n'
               '    _GlideRoot.environment.aaYOffset[1][i] = _GlideRoot.environment.aaYOffset[1][i-4];\n  }\n')
    selection = gsst[gsst.index('#if 0 /* Old Way */'):gsst.index('    /*\n    ** 2 pixel per clock')]
    broken_old = 'gc->sliCount          = 4; /* doesn\'t work yet */\n          gc->sampleOffsetIndex = 7;'
    if selection.count(broken_old) != 1:
        raise ValueError('upstream four-chip old-AA selection changed')
    selection = selection.replace(broken_old,
        'gc->sliCount          = 4; /* CiukiOS: four independent two-sample groups */\n'
        '          gc->sampleOffsetIndex = 1;')
    enable = function(gsst, '_grEnableSliCtrl')
    divisor = 'sliChipCountDivisor = (gc->grPixelSample == 2) ? 2 : 1;'
    if enable.count(divisor) != 1:
        raise ValueError('upstream four-chip old-AA mask selection changed')
    enable = enable.replace(divisor,
        'sliChipCountDivisor = (gc->grPixelSample == 2 && !_GlideRoot.environment.forceOldAA) ? 2 : 1;')
    configure = ('FxU32 tdfx_napalm_up_aa_configure(void)\n{\n'
        '  GR_BEGIN_NOFIFOCHECK("grSstWinOpen AA configuration", 85);\n'
        '  FxU32 hwPixelFormat = SST_OVERLAY_PIXEL_RGB565D;\n' + tables + selection + '\n  return 1;\n}\n')
    # Complete non-DRI board section, including all analog/digital SLI/AA
    # combinations and both enable/disable branches. No #if path removed.
    board = lin[lin.index('#define CFG_READ'):]
    # Register fields are unsigned. The original CFG_VIDEOCTRL macros
    # shift signed literal 0xff into bit 24 (C undefined behaviour).
    # Cast macro operands, preserving every field and the emitted bits.
    for operand in ('trueShift', 'falseShift', 'renderFetch', 'compareFetch', 'renderCRT',
                    'compareCRT', 'renderMask', 'compareMask'):
        board = board.replace('((' + operand + ') <<', '(((FxU32)(' + operand + ')) <<')
    notice = lin[:lin.index('#include')]
    parts = [notice, '/* MODIFIED by CiukiOS on 2026-12-03: generated kernel compilation\n'
             ' * view; checked platform accesses, private symbols, unsigned register\n'
             ' * shifts, offscreen readback and four-chip legacy-AA corrections. ciuki/PATCHES.md\n'
             ' * lists every adaptation; original upstream files are unchanged. */\n',
             '#include "../napalm_platform.h"\n',
             function(init, 'h3InitVga'), function(init, 'h3InitResetAll'), board,
             enable, function(gsst, '_grDisableSliCtrl'),
             '\n'.join(line.rstrip() for line in function(gsst, '_grAAOffsetValue').splitlines()) + '\n',
             '\n'.join(line.rstrip() for line in configure.splitlines()) + '\n']
    for name in ('hwcReadRegion565', 'hwcReadRegion1555', 'hwcReadRegion8888'):
        body = function(hwc, name)
        # LFB offsets remain integers, never forged kernel pointers. The
        # source's scalar branch is used: the kernel cannot execute MMX.
        body = body.replace('FxU8 *s;', 'uintptr_t s;')
        body = body.replace('(FxU8 *)(src + src_x*4)', '(uintptr_t)(src + src_x*4)')
        body = body.replace('(*(FxU16*) s)', 'tdfx_napalm_lfb_read(s, 2)')
        body = body.replace('(*(FxU32*) s)', 'tdfx_napalm_lfb_read(s, 4)')
        if name != 'hwcReadRegion8888':
            body = body.replace('src + src_x*4', 'src + src_x*2')
        # Called by the checked independent-aperture gather as well as by
        # the complete original remapping/AA transaction below.
        private = {'hwcReadRegion565': 'tdfx_napalm_up_read565',
                   'hwcReadRegion1555': 'tdfx_napalm_up_read1555',
                   'hwcReadRegion8888': 'tdfx_napalm_up_read8888'}[name]
        body = body.replace('static void ' + name, 'void ' + private)
        parts.append('#define ' + name + ' ' + private + '\n')
        parts.append('\n'.join(line.rstrip() for line in body.splitlines()) + '\n')
    body = function(hwc, 'hwcAAReadRegion16')
    body = body.replace('memset(buffer,', 'tdfx_napalm_zero(buffer,')
    body = body.replace('switch(vidProcCfg & SST_OVERLAY_PIXEL_FORMAT)',
                        'switch(tdfx_napalm_current->readback_format)')
    # An offscreen target has no scanout AA resolver; read its individual
    # samples even for 32-bit colour, using the original general path.
    body = body.replace('if ((bInfo->h3pixelSize == 2) ||',
                        'if (tdfx_napalm_current->readback_io || (bInfo->h3pixelSize == 2) ||')
    body = body.replace('memBase1[1]', 'tdfx_napalm_current->temporary_bar')
    parts.append('\n'.join(line.rstrip() for line in body.splitlines()) + '\n')
    return '\n'.join(parts)


def main():
    # Verify original input bytes independently of the generated view.
    sums = dict(row.split('  ', 1)[::-1] for row in (ROOT / 'SHA256SUMS').read_text().splitlines())
    for path in ('glide3x/h5/minihwc/lin_mode.c', 'glide3x/h5/cinit/h3cinit.c',
                 'glide3x/h5/glide3/src/gsst.c', 'glide3x/h5/minihwc/minihwc.c', 'glide3x/h5/incsrc/h3defs.h'):
        if hashlib.sha256((ROOT / path).read_bytes()).hexdigest() != sums[path]:
            raise ValueError('upstream input changed: ' + path)
    target = ROOT / 'ciuki/gen/napalm_upstream.c'
    target.parent.mkdir(exist_ok=True)
    code = render()
    if '--check' in sys.argv:
        if not target.is_file() or target.read_text() != code:
            raise ValueError('stale napalm compilation view')
    else:
        target.write_text(code)
    print('Glide Napalm whole-function compilation view PASS')


if __name__ == '__main__':
    main()
