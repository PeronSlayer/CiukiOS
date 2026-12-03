#!/usr/bin/env python3
"""Whole-function compilation view of the pinned Glide VSA-100 routines.

No register algorithm is reimplemented. Original bodies, comments and their
license are retained; only the platform header and local symbol names change.
"""
from pathlib import Path
import hashlib
import sys

ROOT = Path(__file__).resolve().parents[1]
H5 = ROOT / 'glide3x/h5'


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
             ' * view; platform access macros and private symbol names only. */\n',
             '#include "../napalm_platform.h"\n',
             function(init, 'h3InitVga'), function(init, 'h3InitResetAll'), board,
             function(gsst, '_grEnableSliCtrl'), function(gsst, '_grDisableSliCtrl')]
    return '\n'.join(parts)


def main():
    # Verify original input bytes independently of the generated view.
    sums = dict(row.split('  ', 1)[::-1] for row in (ROOT / 'SHA256SUMS').read_text().splitlines())
    for path in ('glide3x/h5/minihwc/lin_mode.c', 'glide3x/h5/cinit/h3cinit.c', 'glide3x/h5/glide3/src/gsst.c'):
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
