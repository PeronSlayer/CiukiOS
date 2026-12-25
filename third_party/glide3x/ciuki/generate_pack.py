#!/usr/bin/env python3
"""Whole original Glide final SLI/AA resolve packers, with caller-owned RAM."""
from pathlib import Path
import hashlib
import sys
from generate_napalm import function
ROOT = Path(__file__).resolve().parents[1]
SOURCE = 'glide3x/h5/minihwc/minihwc.c'


def render():
    text = (ROOT / SOURCE).read_text()
    names = ['hwcCopyBuffer'+fmt+suffix for fmt in ('8888','565','1555')
             for suffix in ('','Shifted','Dithered')]
    parts = [text[:text.index('#include')],
             '/* MODIFIED by CiukiOS on 2026-12-03: generated kernel view;\n'
             ' * caller-owned resolve components/output, unsigned masks, bounded\n'
             ' * row pointers and corrected RGB1555 dither red shift. See\n'
             ' * ciuki/PATCHES.md. Original source bytes remain unchanged. */\n',
             '#include "../napalm_platform.h"\n'
             '#define min(a,b) ((a) < (b) ? (a) : (b))\n']
    for name in names:
        body = function(text,name).replace('~((~0) <<','~(UINT32_MAX <<')
        # Never construct an endline pointer past the caller's allocation.
        body = body.replace('endline += stride_dest;\n      dst += stride_diff;',
                            'dst += stride_diff;\n      if (dst < end) endline += stride_dest;')
        if name == 'hwcCopyBuffer1555Dithered':
            if 'rshift = 8 - aaShift;' not in body:
                raise ValueError('hwcCopyBuffer1555Dithered: original red shift not found')
            body = body.replace('rshift = 8 - aaShift;','rshift = 7 - aaShift;')
        parts.append(body)
    body = function(text,'hwcAAReadRegion')
    start = body.index('  FxU32 aaShift = 0;')
    end = body.index('  if (bpp == 32)', start)
    body = ('void tdfx_napalm_up_pack(FxU16 *buffer, FxU32 src_width, FxU32 src_height,\n'
            '    FxU32 dst_stride, void *dst_data, FxU32 bpp, FxBool dither,\n'
            '    FxU32 aaShift, FxU32 source_format)\n{\n'
            '  hwcBoardInfo *bInfo = 0; /* packers do not access the board */\n'+body[end:])
    body = body.replace('HWC_IO_LOAD(bInfo->regInfo, vidProcCfg, vidProcCfg);','vidProcCfg = source_format;')
    body = body.replace('  _aligned_free (buffer);','  /* Resolve storage belongs to the caller. */')
    parts.append(body)
    return '\n'.join(parts)


def main():
    sums = dict(row.split('  ',1)[::-1] for row in (ROOT/'SHA256SUMS').read_text().splitlines())
    if hashlib.sha256((ROOT/SOURCE).read_bytes()).hexdigest()!=sums[SOURCE]:
        raise SystemExit(f'{SOURCE}: SHA-256 does not match SHA256SUMS')
    target=ROOT/'ciuki/gen/napalm_pack_upstream.c'
    code='\n'.join(line.rstrip() for line in render().splitlines())+'\n'
    if '--check' in sys.argv:
        if target.read_text()!=code:
            raise SystemExit('stale original packer view')
    else:
        target.write_text(code)
    print('Glide final SLI/AA original packers and dispatcher PASS')


if __name__=='__main__': main()
