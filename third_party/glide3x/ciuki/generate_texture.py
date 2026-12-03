#!/usr/bin/env python3
"""Original Glide texture layout tables and complete size/base routines.

Internal linkage and a small integer-only type environment permit using the
same upstream layout at the kernel's memory-containment boundary.
"""
from pathlib import Path
import hashlib
import re
import sys
from generate_napalm import function

ROOT = Path(__file__).resolve().parents[1]
SOURCE = 'glide3x/h5/glide3/src/ditex.c'


def render():
    source = (ROOT / SOURCE).read_bytes()
    sums = dict(row.split('  ', 1)[::-1] for row in (ROOT / 'SHA256SUMS').read_text().splitlines())
    if hashlib.sha256(source).hexdigest() != sums[SOURCE]:
        raise ValueError('texture upstream input changed')
    text = source.decode()
    tables = text[text.index('const FxU32 _grBitsPerTexel'):text.index('/*---------------------------------------------------------------------------\n**  This is not DI')]
    bodies = function(text, '_grTexTextureMemRequired') + function(text, '_grTexCalcBaseAddress')
    tiled_source = (ROOT / 'glide3x/h5/glide3/src/gtex.c').read_bytes()
    if hashlib.sha256(tiled_source).hexdigest() != sums['glide3x/h5/glide3/src/gtex.c']:
        raise ValueError('tiled texture upstream input changed')
    tiled = function(tiled_source.decode(), '_grTexCalcMipmapLevelOffsetTiled')
    tiled = tiled.replace('_grTexCalcMipmapLevelOffsetTiled(GrChipID_t tmu,',
                          '_grTexCalcMipmapLevelOffsetTiled(FxU32 layout_stride, GrChipID_t tmu,')
    bodies += tiled
    # Internal linkage prevents duplication with the user-space Glide copy.
    tables = re.sub(r'(?m)^(?:static )?const ', 'static const __attribute__((unused)) ', tables)
    bodies = re.sub(r'(?m)^FxU32', 'static __attribute__((unused)) FxU32', bodies)
    defs = '''#ifndef CIUKI_GLIDE_TEXTURE_UPSTREAM_H
#define CIUKI_GLIDE_TEXTURE_UPSTREAM_H
#include <stdint.h>
typedef uint32_t FxU32;
typedef int32_t FxI32;
typedef int GrLOD_t;
typedef int GrAspectRatio_t;
typedef unsigned GrTextureFormat_t;
typedef unsigned GrChipID_t;
typedef int FxBool;
#define GR_LOD_LOG2_2048 11
#define GR_LOD_LOG2_1024 10
#define GR_LOD_LOG2_512 9
#define GR_LOD_LOG2_256 8
#define GR_LOD_LOG2_128 7
#define GR_LOD_LOG2_64 6
#define GR_LOD_LOG2_32 5
#define GR_LOD_LOG2_16 4
#define GR_LOD_LOG2_8 3
#define GR_LOD_LOG2_4 2
#define GR_LOD_LOG2_2 1
#define GR_LOD_LOG2_1 0
#define GR_ASPECT_LOG2_1x1 0
#define GR_ASPECT_LOG2_1x8 (-3)
#define GR_TEXFMT_ARGB_CMP_FXT1 17
#define GR_TEXFMT_ARGB_CMP_DXT1 22
#define GR_TEXFMT_ARGB_CMP_DXT2 23
#define GR_TEXFMT_ARGB_CMP_DXT3 24
#define GR_TEXFMT_ARGB_CMP_DXT4 25
#define GR_TEXFMT_ARGB_CMP_DXT5 26
#define GR_MIPMAPLEVELMASK_EVEN 1
#define GR_MIPMAPLEVELMASK_ODD 2
#define GR_MIPMAPLEVELMASK_BOTH 3
#define SST_TEXTURE_ALIGN_MASK 15u
#define SST_LOD_ASPECT_SHIFT 21
#define SST_LOD_S_IS_WIDER (1u << 20)
#define SST_LOD_ODD (1u << 18)
#define SST_LOD_TSPLIT (1u << 19)
#define G3_ASPECT_TRANSLATE(aspect) (3 - (aspect))
#define GDBG_INFO(...) ((void)0)
#define GR_CHECK_F(...) ((void)0)
#define GR_CHECK_W(...) ((void)0)
#define GR_CHECK_TMU(...) ((void)0)
#define GR_ASSERT(...) ((void)0)
#define GR_BEGIN_NOFIFOCHECK_RET(...) \\
    struct { struct { FxU32 texStrideBytes; } tmuMemInfo[1]; } local_gc = {{{layout_stride * 128u}}}; \\
    __typeof__(local_gc) *gc = &local_gc
#define WIDTH_BY_ASPECT_LOD(a, l) _grMipMapHostWH[G3_ASPECT_TRANSLATE(a)][l][0]
#define HEIGHT_BY_ASPECT_LOD(a, l) _grMipMapHostWH[G3_ASPECT_TRANSLATE(a)][l][1]
#define WIDTH_BY_ASPECT_LOD_FXT1(a, l) _grMipMapHostWHCmp4Bit[G3_ASPECT_TRANSLATE(a)][l][0]
#define HEIGHT_BY_ASPECT_LOD_FXT1(a, l) _grMipMapHostWHCmp4Bit[G3_ASPECT_TRANSLATE(a)][l][1]
#define WIDTH_BY_ASPECT_LOD_DXT(a, l) _grMipMapHostWHDXT[G3_ASPECT_TRANSLATE(a)][l][0]
#define HEIGHT_BY_ASPECT_LOD_DXT(a, l) _grMipMapHostWHDXT[G3_ASPECT_TRANSLATE(a)][l][1]
'''
    return (text[:text.index('#include')] +
            '/* MODIFIED by CiukiOS on 2026-12-03: generated kernel compilation\n'
            ' * view; internal linkage and integer type environment only. */\n' + defs + tables + bodies + '\n#endif\n')


def main():
    path = ROOT / 'ciuki/gen/texture_upstream.h'
    code = render()
    if '--check' in sys.argv:
        if not path.is_file() or path.read_text() != code:
            raise ValueError('stale texture layout compilation view')
    else:
        path.parent.mkdir(exist_ok=True)
        path.write_text(code)
    print('Glide texture original tables and complete size/base routines PASS')


if __name__ == '__main__':
    main()
