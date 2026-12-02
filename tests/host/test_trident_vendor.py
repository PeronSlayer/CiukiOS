"""Trident Blade 3D grammar evidence (fx-tridentxp round 2).

Runs Trident's own Windows 2000 OpenGL ICDs (tridicdp.dll: Blade engine,
tridicdf.dll: Blade XP engine) inside the CiukiOS capture harness
(tests/host/trident_vendor/), decodes every recorded command stream with a
decoder that refuses anything it cannot place, pins the facts the design
document cites, and compares the CiukiOS builders field by field with the
vendor records for the same GL state (a diagnostic of the encodings; the
gates are the kernel verifiers and the chip models in test_gpuhist.py).

The driver files are the owner's driver pack (third_party/, ignored by git,
never committed or redistributed); the test skips when it is absent. Legal
basis and method: docs/design/trident-blade-3d-commands.md."""
from pathlib import Path
import ctypes
import hashlib
import math
import os
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest

sys.dont_write_bytecode = True   # nothing written next to the harness sources
ROOT = Path(__file__).resolve().parents[2]
HARNESS = ROOT / 'tests/host/trident_vendor'
PACK_NAME = 'Ultimate Windows Driver Pack (for vista,xp,98,95,me,2000,2003)'
# member -> (path inside the pack, SHA-256 of the file in the pack, SHA-256 once expanded)
MEMBERS = {
    'tridicdp.dll': ('UIU/tridicdp.dll', '7a740e47053a7b70ca0f5efc3509e5a5eef98010f72fd25dc7580a0afdff5920', None),
    'tridicdf.dll': ('UIU/tridicdf.dl_', 'dd90618688fa7cd5ea6acce5d08290dc8ac4a3b9fd25e8e0abe7b60ed7369c27',
                     '5cd9d8dc6bb6461cc2369ce0ecc5921bfacbfb62129f182e563325d31d2c1006'),
}
SCENES = ['clear', 'cleardepth', 'triangle', 'flat', 'depth', 'blend', 'alphatest', 'fog', 'fogexp', 'texture',
          'persp', 'strip', 'blendall', 'funcs', 'monofuncs', 'lines', 'points', 'cull', 'scissor', 'stipple',
          'colormask', 'dither', 'linestipple', 'fog2', 'fogexp2']
# fx-tridentxp round 4: parametric scenes (capture.c): Blade lines and points (smooth, flat, Z, blend, alpha test,
# style, wide, non-integer positions), strips and fans, polygon stipple, scissored clears, lighting with specular.
SCENES_R4 = ['line:4:4:60:40:ffffff00:ff00ffff', 'line:60:40:4:4:ff00ffff:ffffff00', 'line:4:4:40:60:80ffffff:ff000000',
             'line:4:4:4:60:ffffffff:ffffffff', 'line:4.25:4.75:60.5:40.5:ffffffff:ff000000',
             'line:4:4:8:5:ff000000:ffffffff', 'line:4:4:36:36:ffffffff:ff102030',
             'shade:flat,line:4:4:60:40:ffffff00:ff00ffff',
             'enable:0x0B71,zline:4:4:0.5:60:40:-0.5:ffffffff:ffffffff',
             'enable:0x0BE2,blendfunc:0x302:0x303,line:4:4:60:40:80ffffff:ffffffff',
             'enable:0x0BC0,alphafunc:0x204:0.5,line:4:4:60:40:80ffffff:ffffffff',
             'line:4:4:60:40:ffffffff:ffffffff:3:a5c3', 'slines:4:4:60:40:ffffffff:ffffffff:2:f0f0',
             'lw:3,line:4:4:60:40:ffffffff:ffffffff', 'lw:2,line:4:4:60:40:ffffffff:ffffffff',
             'lw:4,line:4:4:40:60:ffffffff:ffffffff', 'point:10.75:10.25:ff804020', 'point:20:30:ff00ff00',
             'enable:0x0B71,point:10:10:ff804020', 'stripn:8', 'fann:7', 'pstip:inc', 'pstip:one',
             'clearsc:4:8:32:16:cz', 'clearsc:0:0:64:64:c', 'specular', 'speculartex']
# XP texture unit, one field at a time (round 4: decoded, not admitted)
TEX_R4 = {(ifmt, size, mn, mg, env, lv): 'tex:%s:%s:%s:%s:0x2901:0x2901:%s:0:%d' % (ifmt, size, mn, mg, env, lv)
          for ifmt, size, mn, mg, env, lv in (
              ('0x1908', '16x16', '0x2600', '0x2600', '0x2100', 1), ('0x1908', '32x16', '0x2600', '0x2600', '0x2100', 1),
              ('0x1908', '16x64', '0x2600', '0x2600', '0x2100', 1), ('0x1908', '256x8', '0x2600', '0x2600', '0x2100', 1),
              ('0x1908', '16x16', '0x2601', '0x2600', '0x2100', 1), ('0x1908', '16x16', '0x2600', '0x2601', '0x2100', 1),
              ('0x1908', '16x16', '0x2703', '0x2601', '0x2100', 5), ('0x1908', '16x16', '0x2700', '0x2600', '0x2100', 5),
              ('0x1907', '16x16', '0x2600', '0x2600', '0x2100', 1), ('0x8057', '16x16', '0x2600', '0x2600', '0x2100', 1),
              ('0x1906', '16x16', '0x2600', '0x2600', '0x2100', 1), ('0x1909', '16x16', '0x2600', '0x2600', '0x2100', 1),
              ('0x190A', '16x16', '0x2600', '0x2600', '0x2100', 1), ('0x8049', '16x16', '0x2600', '0x2600', '0x2100', 1),
              ('0x1908', '16x16', '0x2600', '0x2600', '0x2101', 1), ('0x1908', '16x16', '0x2600', '0x2600', '0x1E01', 1),
              ('0x1908', '16x16', '0x2600', '0x2600', '0x0BE2', 1))}
SCENES_R4 += list(TEX_R4.values())
# fx-tridentxp round 5: the XP texture unit with complete mipmap chains (the harness's DirectDraw now builds them), every
# environment x internal format, sizes and filters; captured on the XP ICD only. Depth formats: 'scene|options'.
TEX_FORMATS = {'0x1908': 0, '0x1907': 1, '0x8057': 2, '0x1906': 3, '0x1909': 4, '0x190A': 5, '0x8049': 6}
TEX_ENVS = {'0x2100': 0, '0x2101': 1, '0x1E01': 2}
TEX_R5 = ['tex:%s:16x16:0x2600:0x2600:0x2901:0x2901:%s:0:1' % (f, e) for f in TEX_FORMATS for e in TEX_ENVS]
TEX_R5 += ['tex:0x1908:%s:0x2600:0x2600:0x2901:0x2901:0x2100:0:1' % sz for sz in ('1x1', '2x2', '4x4', '8x2', '128x64', '256x8')]
TEX_R5 += ['tex:0x1907:16x16:%s:%s:0x2901:0x2901:0x2100:0:%d' % (mn, mg, 1 if mn < '0x27' else 5)
           for mn in ('0x2600', '0x2601', '0x2700', '0x2701', '0x2702', '0x2703') for mg in ('0x2600', '0x2601')]
TEX_R5 += ['tex:0x1908:32x8:0x2703:0x2600:0x2901:0x2901:0x1E01:0:6', 'boundtex:16,enable:0x0DE1,persp']
DEPTH_R5 = ['clearsc:4:8:32:16:z|-z=24', 'clearsc:4:8:32:16:z|-z=32', 'clearsc:4:8:32:16:z|-z=24 -bpp=32',
            'enable:0x0B71,ztri:-1:0:0.5,zline:4:4:-1:60:40:1:ffffffff:ffffffff|-z=24',
            'enable:0x0B71,ztri:-1:0:0.5,zline:4:4:-1:60:40:1:ffffffff:ffffffff|-z=32',
            'enable:0x0B71,ztri:-1:0:0.5|-z=24 -bpp=32']
# fx-tridentxp round 6: textured Blade lines and points (tline:, tpoint:), wide points (ps:), the XP texture load once
# per state (texquad:), BLEND with the environment colour (texenvcolor:) and GL_CLAMP on the XP texture unit.
TL = 'boundtex:0x2100,enable:0x0DE1,'
SCENES_R6_BLADE = [TL + 'tline:4:4:0:0:1:60:40:2:1:1', TL + 'tline:4:4:0.5:0.25:1:60:40:2:1:1',
                   TL + 'tline:4:4:0:0:0.5:60:40:2:1:1', TL + 'tline:4:4:0:0:2:60:40:2:1:1',
                   TL + 'tline:4:4:0:0:1:60:40:2:1:0.25', TL + 'tline:4:4:0:0:1:20:60:2:1:1',
                   TL + 'tline:40:50:1.5:0.75:1:8:10:0.25:2:0.5', TL + 'lw:3,tline:4:4:0:0:1:60:40:2:1:1',
                   'enable:0x0B71,' + TL + 'tline:4:4:0:0:1:60:40:2:1:0.5', TL + 'tpoint:20:30:0.5:0.25:1',
                   TL + 'tpoint:20:30:0.5:0.25:0.5', TL + 'ps:3,tpoint:20:30:0.5:0.25:0.5',
                   'boundtex:0x2101,enable:0x0DE1,tpoint:20:30:0.5:0.25:1:80402010']
SCENES_R6_BLADE += ['ps:%d,point:%s:ff00ff00' % (n, p) for n in (2, 3, 4, 5, 8)
                    for p in ('20:30', '20.5:30.5', '20.49:30.49', '20.51:30.51')]
SCENES_R6_XP = ['boundtex:0x2100,enable:0x0DE1,texquad:3']
SCENES_R6_XP += ['texenvcolor:0.1:0.9:0.33:0.6,tex:%s:16x16:0x2600:0x2600:0x2901:0x2901:0x0BE2:0:1%s' % (f, o)
                 for f in TEX_FORMATS for o in ('', '|-bpp=32')]
SCENES_R6_XP += ['texenvcolor:0.25:0.5:0.75:1,tex:0x1908:16x16:0x2600:0x2600:0x2901:0x2901:0x2100:0:1',
                 'tex:0x1907:16x16:0x2600:0x2600:0x2900:0x2901:0x2100:0:1',
                 'tex:0x1907:16x16:0x2601:0x2601:0x2901:0x2900:0x1E01:0:1',
                 'tex:0x1908:16x16:0x2600:0x2600:0x2900:0x2900:0x0BE2:0:1']
# fx-tridentxp round 7: what each ICD offers (strings:, the GL 1.2 wraps and GL_SEPARATE_SPECULAR_COLOR with glGetError),
# and on the XP ICD textured lines and points (tline:, tpoint:, stippled, wide, fog, Z, 32 bpp), wide points (ps:N, the
# vendor's grid), wide lines (lw:2..5) and the textured wide point. (The harness's -bpp=32 mode keeps a 16 bpp-sized
# surface pitch, which no CiukiOS target has; line and point words do not depend on the colour depth.)
SCENES_R7 = ['strings',
             'boundtex:0x2100,wrap:0x812F:0x812F,geterror,gettexparam:0x2802,wrap:0x8370:0x8370,geterror,gettexparam:0x2802',
             'lightmodel:0x81F8:0x81FA,geterror,specular']
TL7 = 'tline:4:4:0:0:1:60:40:2:1:1'
SCENES_R7_XP = [TL + TL7, TL + 'tline:4:4:0:0:0.5:60:40:2:1:2', 'enable:0x0B71,' + TL + 'tline:4:4:0:0:1:60:40:2:1:0.5',
                TL + 'tline:4.5:4.25:0.5:0.25:1:60.75:40.5:2:1:1',
                'boundtex:0x2101,enable:0x0DE1,tline:4:4:0:0:1:60:40:2:1:1:ff102030:80405060',
                'enable:0x0B60,' + TL + TL7, TL + 'enable:0x0B24,' + TL7, TL + 'tpoint:20:30:0.5:0.25:0.5',
                TL + 'tpoint:20.75:30.25:0.5:0.25:1:80402010', TL + 'ps:3,tpoint:20:30:0.5:0.25:0.5',
                TL + 'lw:2,' + TL7, TL + 'lw:3,' + TL7, TL + 'lw:2,tline:4:4:0:0:1:40:60:2:1:1']
SCENES_R7_XP += ['ps:%d,point:%s:ff00ff00' % (n, p) for n in (2, 3, 4, 5, 8)
                 for p in ('20:30', '20.5:30.5', '20.49:30.49', '20.51:30.51')]
SCENES_R7_XP += ['lw:%d,line:4:4:%s:ffffffff:ffffffff' % (w, e) for w in (2, 3, 4, 5, 6) for e in ('60:40', '40:60')]
# fx-tridentxp round 8: GL_ARB_multitexture on the XP ICD (texdef:unit:ifmt:WxH:min:mag:wraps:wrapt:env:levels, mtri,
# mprim:, active:, mexts): unit 1 against every format, environment, filter, size and wrap, unit 0 beside it, the env
# colours, fog, Z, strips, fans, lines, points, wide points, stipple, 32 bpp, a state change, unit 1 alone, and the
# level-slot sharing over every pair of square mipmap chains 1..256 (81 pairs).
def _td(unit, ifmt='0x1907', size='8x8', mn='0x2600', mg='0x2600', ws='0x2901', wt='0x2901', env='0x2100', levels=1):
    return 'texdef:%d:%s:%s:%s:%s:%s:%s:%s:%d' % (unit, ifmt, size, mn, mg, ws, wt, env, levels)
T0 = _td(0, '0x1908', '16x16')
T1 = _td(1)
SCENES_R8_XP = ['mexts', T0 + ',' + T1 + ',mtri']
SCENES_R8_XP += [T0 + ',' + _td(1, ifmt=f, env=e) + ',mtri' for f in TEX_FORMATS for e in ('0x2100', '0x2101', '0x1E01', '0x0BE2')]
SCENES_R8_XP += [T0 + ',' + _td(1, mn=mn, mg=mg, levels=lv) + ',mtri'
                 for mn, mg, lv in (('0x2601', '0x2600', 1), ('0x2600', '0x2601', 1), ('0x2601', '0x2601', 1),
                                    ('0x2700', '0x2600', 4), ('0x2703', '0x2601', 4), ('0x2701', '0x2600', 4),
                                    ('0x2702', '0x2601', 4))]
SCENES_R8_XP += [T0 + ',' + _td(1, ws=ws, wt=wt, mn=mn) + ',mtri'
                 for ws, wt, mn in (('0x2900', '0x2901', '0x2600'), ('0x2901', '0x2900', '0x2600'),
                                    ('0x2900', '0x2900', '0x2601'), ('0x2900', '0x2901', '0x2601'))]
SCENES_R8_XP += [T0 + ',' + _td(1, size=sz) + ',mtri' for sz in ('1x1', '2x2', '8x2', '4x8', '32x4', '256x64', '16x16')]
SCENES_R8_XP += [_td(0, f, '16x16', env=e) + ',' + T1 + ',mtri'
                 for f, e in (('0x1907', '0x2100'), ('0x1908', '0x2101'), ('0x1906', '0x2100'), ('0x1908', '0x1E01'),
                              ('0x1907', '0x0BE2'), ('0x1908', '0x2100'))]
SCENES_R8_XP += [_td(0, '0x1908', '16x16', ws='0x2900', wt='0x2900', mn='0x2601') + ',' + _td(1, '0x1908') + ',mtri',
                 _td(0, '0x1908', '8x2') + ',' + T1 + ',mtri',
                 'texenvcolor:0.1:0.2:0.3:0.4,' + T0 + ',' + _td(1, env='0x0BE2') + ',texenvcolor:0.9:0.8:0.7:0.6,mtri',
                 _td(0, '0x1908', '16x16', env='0x0BE2') + ',texenvcolor:0.1:0.2:0.3:0.4,' + _td(1, env='0x0BE2') +
                 ',texenvcolor:0.1:0.2:0.3:0.4,mtri',
                 _td(0, '0x1908', '16x16', env='0x0BE2') + ',texenvcolor:0.1:0.2:0.3:0.4,' + _td(1, env='0x0BE2') +
                 ',texenvcolor:0.1:0.2:0.3:0.4,mtri|-bpp=32',
                 T0 + ',' + T1 + ',mtri|-bpp=32', 'enable:0x0B60,' + T0 + ',' + T1 + ',mtri',
                 'enable:0x0B71,' + T0 + ',' + T1 + ',mtri', 'enable:0x0B71,enable:0x0B60,' + T0 + ',' + T1 + ',mtri',
                 T0 + ',' + T1 + ',mtri:3', T0 + ',' + T1 + ',mprim:5', T0 + ',' + T1 + ',mprim:6',
                 T0 + ',' + T1 + ',mprim:1', T0 + ',' + T1 + ',mprim:0', 'ps:3,' + T0 + ',' + T1 + ',mprim:0',
                 'lw:2,' + T0 + ',' + T1 + ',mprim:1', 'enable:0x0B24,' + T0 + ',' + T1 + ',mprim:1',
                 T0 + ',' + T1 + ',mtri,active:1,texenv:0x2101,mtri,active:0,texenv:0x1E01,mtri',
                 T0 + ',disable:0x0DE1,' + T1 + ',mtri', T0 + ',' + T1 + ',disable:0x0DE1,mtri']
# fx-tridentxp round 9 (lead decision 3): unit 1 enabled alone (unit 0 disabled), the ICD's first stage: which
# GL_TEXTURE_ENV_COLOR it programs (each unit its own colour, BLEND on unit 1), formats, environments, filters, wraps,
# mipmaps, 16 and 32 bpp, and the primitives (triangles, strip, fan, lines, points).
U1A = T0 + ',disable:0x0DE1,'
SCENES_R9_XP = ['texenvcolor:0.1:0.2:0.3:0.4,' + U1A + _td(1, env='0x0BE2') + ',texenvcolor:0.9:0.8:0.7:0.6,mtri',
                'texenvcolor:0.1:0.2:0.3:0.4,' + U1A + _td(1, env='0x0BE2') + ',texenvcolor:0.9:0.8:0.7:0.6,mtri|-bpp=32',
                'texenvcolor:0.1:0.2:0.3:0.4,' + U1A + _td(1, '0x1909', env='0x0BE2') + ',texenvcolor:0.3:0.5:0.7:0.2,mtri',
                U1A + _td(1, '0x1909') + ',mtri', U1A + _td(1, '0x1908', env='0x1E01') + ',mtri',
                U1A + _td(1, '0x1908', env='0x2101') + ',mtri', U1A + _td(1, '0x8049') + ',mtri',
                U1A + _td(1, '0x1908', '16x16', mn='0x2703', mg='0x2601', levels=5) + ',mtri',
                U1A + _td(1, ws='0x2900', wt='0x2900', mn='0x2601') + ',mtri',
                U1A + _td(1, size='32x4', mn='0x2600', mg='0x2601') + ',mtri',
                U1A + T1 + ',mtri|-bpp=32', 'enable:0x0B71,' + U1A + T1 + ',mtri', 'enable:0x0B60,' + U1A + T1 + ',mtri',
                U1A + T1 + ',mprim:5', U1A + T1 + ',mprim:6', U1A + T1 + ',mprim:1', U1A + T1 + ',mprim:0']
SLOT_PAIRS = [(a, b) for a in range(9) for b in range(9)]
SCENES_R8_SLOTS = [_td(0, size='%dx%d' % (1 << a, 1 << a), mn='0x2700', levels=a + 1) + ',' +
                   _td(1, size='%dx%d' % (1 << b, 1 << b), mn='0x2700', levels=b + 1) + ',mtri' for a, b in SLOT_PAIRS]
SCENES_R8_SLOTS += [_td(0, size=s0, mn=m0) + ',' + _td(1, size=s1, mn=m1) + ',mtri'
                    for s0, m0, s1, m1 in (('256x256', '0x2601', '8x8', '0x2601'), ('256x256', '0x2601', '256x256', '0x2601'),
                                           ('256x256', '0x2600', '256x256', '0x2601'), ('128x128', '0x2601', '16x16', '0x2600'),
                                           ('32x8', '0x2601', '64x64', '0x2600'), ('16x16', '0x2601', '8x8', '0x2600'))]
OUTPUT_CAP = 8 << 20   # bytes of capture text kept per scene


def pack_dir():
    env = os.environ.get('TRIDENT_DRIVER_PACK')
    candidates = [Path(env)] if env else []
    candidates.append(ROOT / 'third_party' / PACK_NAME)
    try:
        common = subprocess.check_output(['git', '-C', str(ROOT), 'rev-parse', '--git-common-dir'], text=True).strip()
        candidates.append((ROOT / common).resolve().parent / 'third_party' / PACK_NAME)
    except (OSError, subprocess.CalledProcessError):
        pass
    for c in candidates:
        if (c / 'UIU').is_dir():
            return c
    return None


def szdd_expand(data):
    """Microsoft COMPRESS.EXE 'SZDD' (LZSS, 4 KiB window primed with spaces)."""
    if data[:8] != b'SZDD\x88\xf0\x27\x33' or data[8] != ord('A'):
        raise ValueError('not an SZDD file')
    size = struct.unpack_from('<I', data, 10)[0]
    window = bytearray(b' ' * 4096)
    pos, out, i = 4096 - 16, bytearray(), 14
    while i < len(data) and len(out) < size:
        flags = data[i]
        i += 1
        for bit in range(8):
            if i >= len(data) or len(out) >= size:
                break
            if flags >> bit & 1:
                out.append(data[i]); window[pos] = data[i]; pos = (pos + 1) & 4095; i += 1
            else:
                if i + 1 >= len(data):
                    break
                lo, hi = data[i], data[i + 1]
                i += 2
                src, length = lo | (hi & 0xf0) << 4, (hi & 15) + 3
                for k in range(length):
                    c = window[(src + k) & 4095]
                    out.append(c); window[pos] = c; pos = (pos + 1) & 4095
    if len(out) != size:
        raise ValueError('short SZDD stream')
    return bytes(out)


class Target(ctypes.Structure):
    _fields_ = [(n, ctypes.c_uint) for n in ('device', 'width', 'height', 'pitch_pixels', 'cpp', 'offset',
                                             'depth_offset', 'depth_pitch_pixels', 'framebuffer_bytes', 'x1',
                                             'y1', 'x2', 'y2', 'depth_cpp', 'texture_offset', 'texture_bytes',
                                             'depth_bits')]   # round 6


class Vertex(ctypes.Structure):
    _fields_ = [('x', ctypes.c_float), ('y', ctypes.c_float), ('z', ctypes.c_float), ('argb', ctypes.c_uint32)]


class SceneVertex(ctypes.Structure):
    _fields_ = [('x', ctypes.c_float), ('y', ctypes.c_float), ('z', ctypes.c_float), ('argb', ctypes.c_uint32),
                ('w', ctypes.c_float), ('u', ctypes.c_float), ('v', ctypes.c_float)]


class Texture(ctypes.Structure):
    _fields_ = [(n, ctypes.c_uint) for n in ('log2_width', 'log2_height', 'texel_format', 'levels', 'wrap_u',
                                             'wrap_v', 'magnify_bilinear', 'minify_bilinear', 'mip_interpolate',
                                             'colour_key_enable')] + \
               [('colour_key', ctypes.c_uint32), ('constant_alpha', ctypes.c_uint8),
                ('colour_function', ctypes.c_uint), ('alpha_function', ctypes.c_uint), ('base', ctypes.c_uint * 9)]


class I1State(ctypes.Structure):
    _fields_ = [(n, ctypes.c_uint) for n in ('z_test', 'z_write', 'z_function', 'blend', 'src_factor',
                                             'dst_factor', 'alpha_test', 'alpha_function')] + \
               [('alpha_reference', ctypes.c_uint8), ('texture', ctypes.c_uint), ('perspective', ctypes.c_uint),
                ('tex', Texture)]


class XPTexture(ctypes.Structure):
    _fields_ = [(n, ctypes.c_uint) for n in ('format', 'env', 'log2_width', 'log2_height', 'levels', 'minify_linear',
                                             'magnify_linear', 'mipmap')] + [('base', ctypes.c_uint32 * 12)] + \
               [('clamp_s', ctypes.c_uint), ('clamp_t', ctypes.c_uint), ('env_colour', ctypes.c_uint32)]   # round 6


class TexCoord(ctypes.Structure):
    _fields_ = [('w', ctypes.c_float), ('u', ctypes.c_float), ('v', ctypes.c_float),
                ('u1', ctypes.c_float), ('v1', ctypes.c_float)]   # round 8: unit 1's s, t


class XPState(ctypes.Structure):
    _fields_ = [(n, ctypes.c_uint) for n in ('z_test', 'z_write', 'z_function', 'blend', 'src_factor',
                                             'dst_factor', 'alpha_test', 'alpha_function')] + \
               [('alpha_reference', ctypes.c_uint8), ('fog', ctypes.c_uint), ('fog_colour', ctypes.c_uint32),
                ('fog_start', ctypes.c_uint32), ('fog_scale', ctypes.c_uint32),
                ('line_stipple', ctypes.c_uint), ('stipple_reset', ctypes.c_uint), ('stipple_factor', ctypes.c_uint),
                ('stipple_pattern', ctypes.c_uint16), ('polygon_stipple', ctypes.c_uint),
                ('texture', ctypes.c_uint), ('tex', XPTexture),   # round 5
                ('texture_resident', ctypes.c_uint),              # round 6
                ('texture1', ctypes.c_uint), ('tex1', XPTexture)]   # round 8


class XPSlots(ctypes.Structure):
    _fields_ = [(n, ctypes.c_uint) for n in ('offset', 'last0', 'last1', 'keep0', 'keep1')]


class BladePrim(ctypes.Structure):
    _fields_ = [('primitive', ctypes.c_uint), ('x', ctypes.c_int * 2), ('y', ctypes.c_int * 2),
                ('argb', ctypes.c_uint32 * 2), ('z', ctypes.c_float * 2), ('flat', ctypes.c_uint),
                ('width', ctypes.c_uint), ('stipple', ctypes.c_uint), ('stipple_reset', ctypes.c_uint),
                ('stipple_factor', ctypes.c_uint), ('stipple_pattern', ctypes.c_uint16),
                ('q', ctypes.c_float * 2), ('u', ctypes.c_float * 2), ('v', ctypes.c_float * 2)]   # round 6


class Pair(ctypes.Structure):
    _fields_ = [('reg', ctypes.c_uint32), ('value', ctypes.c_uint32), ('width', ctypes.c_uint32)]


def f32(w):
    return struct.unpack('<f', struct.pack('<I', w))[0]


@unittest.skipIf(os.environ.get("CIUKI_SKIP_I386") == "1", "i386 vendor harness: lead reruns outside sandbox")
class TridentVendorGrammar(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        (ROOT / 'build/host').mkdir(parents=True, exist_ok=True)
        cls.temp = tempfile.TemporaryDirectory(prefix='trident-vendor-', dir=ROOT / 'build/host')
        cls.out = Path(cls.temp.name)
        cls.captures = None
        cls.notes = {}   # round 7: (icd, scene) -> the capture's string/error/texparam notes (a few lines)

    @classmethod
    def tearDownClass(cls):
        cls.temp.cleanup()

    def _vendor(self):
        pack = pack_dir()
        if pack is None:
            self.skipTest('owner driver pack (third_party/, ignored) not present')
        # untrusted data: its own empty directory, members checked by hash
        target = self.out / 'vendor'
        if target.is_dir():
            return target
        target.mkdir()
        for name, (rel, packed, expanded) in MEMBERS.items():
            data = (pack / rel).read_bytes()
            self.assertEqual(hashlib.sha256(data).hexdigest(), packed, rel)
            if expanded:
                data = szdd_expand(data)
                self.assertEqual(hashlib.sha256(data).hexdigest(), expanded, name)
            (target / name).write_bytes(data)
        return target

    def _capture_all(self):
        if type(self).captures is not None:
            return type(self).captures
        vendor = self._vendor()
        if shutil.which('gcc') is None:
            self.skipTest('no gcc for the i386 capture harness')
        harness = self.out / 'tridcapture'
        try:
            subprocess.run(['gcc', '-m32', '-O1', '-g', '-fno-pie', '-no-pie', '-mstackrealign', '-Wall', '-Wextra',
                            '-Wno-unused-parameter', '-Wno-misleading-indentation', '-o', str(harness),
                            *(str(HARNESS / f) for f in ('pe32.c', 'shims.c', 'ddraw.c', 'capture.c')), '-lm'],
                           check=True, capture_output=True, text=True)
        except subprocess.CalledProcessError:
            self.skipTest('no i386 multilib toolchain')
        sys.path.insert(0, str(HARNESS))
        import decode
        caps = {}
        for icd in ('tridicdp.dll', 'tridicdf.dll'):
            for scene in SCENES + SCENES_R4 + DEPTH_R5 + SCENES_R7 + \
                    (TEX_R5 + SCENES_R6_XP + SCENES_R7_XP + SCENES_R8_XP + SCENES_R8_SLOTS + SCENES_R9_XP if icd == 'tridicdf.dll'
                     else SCENES_R6_BLADE):
                name, _, opts = scene.partition('|')
                path = self.out / ('%s-%s.txt' % (icd[:8], hashlib.sha256(scene.encode()).hexdigest()[:16]))
                r = subprocess.run([str(harness), str(vendor), icd, str(path), name + ',finish', *opts.split()],
                                   capture_output=True, text=True, timeout=120)
                self.assertEqual(r.returncode, 0, '%s %s: %s' % (icd, scene, r.stderr[-400:]))
                self.assertLess(path.stat().st_size, OUTPUT_CAP)
                caps[(icd, scene)] = decode.decode_file(path)   # refuses any unplaced word
                with open(path) as fh:
                    type(self).notes[(icd, scene)] = [l.rstrip('\n').split(None, 2)[1:] for l in fh
                                                      if l.startswith(('note string', 'note error', 'note texparam'))][:16]
        type(self).captures = caps
        return caps

    def _lib(self):
        lib = self.out / 'libtridentbuild.so'
        if not lib.exists():
            subprocess.run(['clang', '-std=c17', '-O1', '-shared', '-fPIC', '-I', str(ROOT / 'src/kernel/include'),
                            str(ROOT / 'sdk/mesa-historical/trident_render.c'),
                            str(ROOT / 'sdk/mesa-historical/trident_xp.c'), '-lm', '-o', str(lib)], check=True)
        return ctypes.CDLL(str(lib))

    # ------------------------------------------------------------------ Blade
    def _blade_triangles(self, scene):
        """(register state, primitive type, vertex dwords) of every setup-engine triangle."""
        out, st = [], {}
        for kind, head, items in self._capture_all()[('tridicdp.dll', scene)]:
            for it in items:
                if it[0] == 'reg':
                    st[it[1]] = it[2]
                elif it[0] == 'prim' and not (it[1] >> 28 & 1) and it[1] >> 21 & 1:
                    # full triangles; not the closing 'last' flush record nor strip continuations
                    out.append((dict(st), it[1], it[2]))
        return out

    def test_blade_engine_facts(self):
        caps = self._capture_all()
        commands, z16 = set(), []
        for scene in SCENES:
            for kind, head, items in caps[('tridicdp.dll', scene)]:
                st = {}
                for it in items:
                    if it[0] == 'reg':
                        st[it[1]] = it[2]
                        if it[1] == 0x44:
                            commands.add(it[2] >> 28)
                    if it[0] == 'prim' and it[1] >> 30 == 1:
                        attr = st[0x30]
                        self.assertTrue(attr & 8 and not attr & 0x40, hex(attr))   # sub-pixel on, Z normalisation off
                    if it[0] == 'reg' and it[1] == 0x80 and st.get(0x44, 0) >> 25 & 1:
                        self.assertEqual(it[2] >> 8 & 7, 0)                         # alpha reference bits 2-0 clear
        self.assertEqual(commands, {0x2, 0x4, 0x5})   # fill, RE line/point, polygon; never the manual's 0xE
        # Z in buffer units: depth scene, window z 0.75/0.5/0.25 into a 16-bit Z buffer.
        st, typ, v = self._blade_triangles('depth')[0]
        self.assertEqual(st[0xd8] >> 30, 0)
        self.assertEqual([f32(v[k * 4 + 1]) for k in range(3)], [0.75 * 0xffff00, 0.5 * 0xffff00, 0.25 * 0xffff00])
        # Texture function/boundary carry the 16x16 map's U/V ranges with map shift on, cache off.
        st, typ, v = self._blade_triangles('texture')[0]
        self.assertEqual(st[0x50] >> 22, 15)
        self.assertEqual(st[0xac], (15 << 22) | 0x20)
        # Alpha test: test-alpha bit 6 of the Z function and the blend unit (ONE, ZERO).
        st, typ, v = self._blade_triangles('monofuncs')[0]
        self.assertTrue(st[0x4c] & 0x40 and st[0x44] >> 23 & 1 and st[0x80] & 0xff == 0x01)
        print('Blade engine (vendor ICD): opcodes {2,4,5}, sub-pixel/no-normalisation attribute, Z units, '
              'texture ranges, alpha encodings PASS', flush=True)

    def test_blade_builder_matches_vendor(self):
        lib = self._lib()
        compared = refused = decal = 0
        for scene in ('triangle', 'blend', 'texture', 'monofuncs', 'depth', 'alphatest', 'funcs'):
            for st, typ, v in self._blade_triangles(scene):
                cmd, attr = st[0x44], st[0x30]
                decal += bool(cmd >> 24 & 1 and (st[0x50] & 3) == 3)   # round 3: the vendor's DECAL admitted
                dst = st[0xc0]
                z, atest, tex, blend = cmd >> 26 & 1, cmd >> 25 & 1, cmd >> 24 & 1, cmd >> 23 & 1
                persp = attr >> 29 & 1
                t = Target(device=0x9880, width=64, height=64, pitch_pixels=(dst >> 20 & 0x1ff) * 8, cpp=2,
                           offset=(dst & 0xfffff) * 8, framebuffer_bytes=8 << 20, x2=64, y2=64)
                s = I1State(z_test=z, z_write=not st.get(0x4c, 0) >> 5 & 1, z_function=st.get(0x4c, 0) & 7,
                            blend=blend and not atest, alpha_test=atest)
                if blend or atest:
                    af = st[0x80]
                    s.src_factor, s.dst_factor = af & 15, af >> 4 & 15
                    s.alpha_function, s.alpha_reference = af >> 16 & 7, af >> 8 & 255
                    if atest and (af & 0xff) != 0x01:
                        s.blend = 1
                if z:
                    t.depth_offset = (st[0xd8] & 0xfffff) * 8
                    t.depth_pitch_pixels = (st[0xd8] >> 20 & 0x1ff) * 8
                    t.depth_cpp = 4 if st[0xd8] >> 30 & 1 else 2
                if tex:
                    c = st[0xa0]
                    s.texture, s.perspective = 1, persp
                    s.tex.log2_width, s.tex.log2_height, s.tex.texel_format = c & 15, c >> 4 & 15, c >> 12 & 7
                    s.tex.wrap_u, s.tex.wrap_v = c >> 28 & 3, c >> 26 & 3
                    s.tex.magnify_bilinear, s.tex.minify_bilinear = c >> 20 & 1, c >> 22 & 1
                    s.tex.colour_function, s.tex.alpha_function = st[0x50] & 3, st[0x50] >> 2 & 3
                    s.tex.constant_alpha, s.tex.colour_key = st[0xa4] >> 24, st[0xa4] & 0xffffff
                    s.tex.base[0] = st[0xdc]
                    t.texture_offset, t.texture_bytes = st[0xdc], 1 << 20
                per = (len(v) // 3)
                verts = (SceneVertex * 3)()
                for k in range(3):
                    q, i = v[k * per:(k + 1) * per], 0
                    verts[k].argb = q[i]; i += 1
                    if persp:
                        verts[k].w = f32(q[i]); i += 1
                    if tex:
                        verts[k].u, verts[k].v = f32(q[i]), f32(q[i + 1]); i += 2
                    if z:
                        verts[k].z = f32(q[i]) / (0x800000 if t.depth_cpp == 4 else 0xffff00); i += 1
                    verts[k].x, verts[k].y = f32(q[i]), f32(q[i + 1])
                pairs = (Pair * 64)()
                n = lib.gpuhist_trident_i1_scene_packet(ctypes.byref(t), ctypes.byref(s), verts, pairs, 64)
                # round 3, lead decision 1: no setup-limit gate, every vendor triangle is built
                self.assertGreater(n, 0, scene)
                head = next(i for i in range(n) if pairs[i].reg == 0x213c)
                mine = {pairs[i].reg: pairs[i].value for i in range(head + 1)}   # state; vertices alias 0x2140+
                # destination: base 0 in CiukiOS, base 2 in the vendor ICD, same encoding
                self.assertEqual(mine[0x21b8], dst, scene)
                # command: opcode and every enable bit; surfaces/lit/dither bits are the vendor's choice
                self.assertEqual(mine[0x2144] & 0xf7e00001, cmd & 0xf7e00001, scene)
                self.assertEqual(mine[0x2130], attr & ~0x20, scene)   # flat bit 5 is not a CiukiOS state
                for reg in (0x214c, 0x21d8, 0x2150, 0x21a0, 0x21ac, 0x21dc):
                    if reg in mine:
                        self.assertEqual(mine[reg], st[reg - 0x2100], '%s %#x' % (scene, reg))
                if 0x2180 in mine:
                    self.assertEqual(mine[0x2180] & 0x0007ffff, st[0x80] & 0x0007ffff, scene)
                words = [pairs[i].value for i in range(head + 1, n)]
                self.assertEqual(words, list(v), scene)   # identical vertex dwords, Z in buffer units
                compared += 1
        self.assertGreater(compared, 10)
        self.assertEqual(refused, 0)
        self.assertGreater(decal, 0)
        print('Blade builder vs vendor ICD: %d triangle records identical field by field (no setup-limit gate; '
              '%d DECAL) PASS' % (compared, decal), flush=True)

    def test_blade_cpu_fog(self):
        """Round 3: the Blade ICD fogs on the CPU. For the same GL scene its vertex colours equal the vertex colour
        blended toward the fog colour by the per-vertex factor the XP ICD sends in its fog dword (+-1): the rule
        trident_probe.c blade_fogged applies with Mesa's tnl factor."""
        caps = self._capture_all()
        checked = 0
        for scene in ('fog', 'fog2', 'fogexp', 'fogexp2'):
            st, factors = {}, None
            for kind, head, items in caps[('tridicdf.dll', scene)]:
                for it in items:
                    if it[0] == 'reg':
                        st[it[1]] = it[2]
                    elif it[0] == 'draw' and factors is None:
                        factors = [it[2][k * 4 + 3] >> 24 for k in range(3)]   # X Y ARGB fog
            fog_colour = st[0x2c0c]
            gl = [0xffff0000, 0xff00ff00, 0xff0000ff]                         # capture.c tri(): red, green, blue
            colours = [v[k * 3] for st_, typ, v in self._blade_triangles(scene)[:1] for k in range(3)]
            self.assertEqual(len(colours), 3, scene)
            for c, g, f in zip(colours, gl, factors):
                self.assertEqual(c >> 24, g >> 24, scene)                     # alpha unchanged
                for shift in (16, 8, 0):
                    want = (f / 255) * (g >> shift & 255) + (1 - f / 255) * (fog_colour >> shift & 255)
                    self.assertLessEqual(abs((c >> shift & 255) - want), 1.0, '%s %08x' % (scene, c))
                checked += 1
        print('Blade CPU fog (vendor ICD): %d vertex colours = colour blended toward the fog colour by the XP '
              'factor (+-1) PASS' % checked, flush=True)

    # ------------------------------------------------------------ round 4: Blade
    @staticmethod
    def _gl_line(scene):
        """GL window endpoints and colours of a line:/point:/zline: scene, and the vendor's integer pixels for
        them: x and 63 - y of the truncated window position (64x64 window)."""
        part = [p for p in scene.split(',') if p.split(':')[0] in ('line', 'point', 'zline', 'slines')][0]
        f = part.split(':')
        if f[0] == 'point':
            return [(int(float(f[1])), 63 - int(float(f[2])))]
        if f[0] == 'zline':
            return [(int(float(f[1])), 63 - int(float(f[2]))), (int(float(f[4])), 63 - int(float(f[5])))]
        return [(int(float(f[1])), 63 - int(float(f[2]))), (int(float(f[3])), 63 - int(float(f[4])))]

    def _blade_records(self, scene):
        """[(register state, RE type, data)] of every rasterization-engine record of a scene."""
        out, st = [], {}
        for kind, head, items in self._capture_all()[('tridicdp.dll', scene)]:
            for it in items:
                if it[0] == 'reg':
                    st[it[1]] = it[2]
                elif it[0] == 'rprim':
                    out.append((dict(st), it[1], list(it[2])))
        return out

    def test_blade_lines_points_match_vendor(self):
        """Round 4: the Blade RE line/point records (VT8601A pp.119-121) from Trident's ICD and from the CiukiOS
        builder for the same pixels, colours and Z: geometry, command, attribute, style and colour start identical;
        gradients within 2 LSB (the ICD derives them from float colours, CiukiOS from the 8-bit ones); Z within
        2^-20 of the range. The vendor's placement: truncated window positions, y flipped."""
        lib = self._lib()
        compared = 0
        scenes = [sc for sc in SCENES_R4 if any(k in sc for k in ('line:', 'point:'))] + ['lines', 'points', 'linestipple']
        for scene in scenes:
            recs = self._blade_records(scene)
            self.assertTrue(recs, scene)
            gl = self._gl_line(scene) if ':' in scene else None
            width = int(scene.split('lw:')[1].split(',')[0]) if 'lw:' in scene else 1
            for idx, (st, typ, d) in enumerate(recs):
                cmd, attr = st[0x44], st[0x30]
                point = d[1] == 0 and d[2] == 0
                flat, z = attr >> 5 & 1, attr >> 31
                def c12(v):
                    v &= 0xffff
                    return (v - 0x10000 if v & 0x8000 else v) // 16
                ys, xs, end = c12(d[0] >> 16), c12(d[0]), c12(typ)
                swap = d[1] >> 29 & 1
                prim = BladePrim(primitive=1 if point else 0, width=1)
                if point:
                    prim.x[0], prim.y[0] = xs, ys
                else:
                    k2 = (d[1] & 0x1fff) - (0x2000 if d[1] & 0x1000 else 0)
                    dmin, dmaj = -k2 // 2, abs(end - ys)
                    me = xs + (-dmin if d[1] >> 30 & 1 else dmin)
                    (x0, y0), (x1, y1) = ((ys, xs), (end, me)) if swap else ((xs, ys), (me, end))
                    prim.x[0], prim.y[0], prim.x[1], prim.y[1] = x0, y0, x1, y1
                    if gl and width == 1 and not scene.startswith('slines') or (gl and 'slines' in scene and idx == 0):
                        self.assertEqual([(x0, y0), (x1, y1)], gl, scene)          # placement convention
                    if gl and width > 1:
                        off = idx - ((width - 1) >> 1)                               # vendor lw: offsets
                        xm = abs(gl[1][0] - gl[0][0]) > abs(gl[1][1] - gl[0][1])
                        want = [(gx, gy + off) if xm else (gx + off, gy) for gx, gy in gl]
                        self.assertEqual([(x0, y0), (x1, y1)], want, scene)
                if point and gl:
                    self.assertEqual([(xs, ys)], gl, scene)
                prim.argb[0] = d[3]
                if not flat and not point:
                    grads = [d[5 + 2 * q] - (1 << 32 if d[5 + 2 * q] >> 31 else 0) for q in range(4)]
                    end_c = 0
                    for q in range(4):
                        c = (d[3] >> (8 * q) & 255) + round(grads[q] * dmaj / 4096)
                        end_c |= max(0, min(255, c)) << (8 * q)
                    prim.argb[1] = end_c
                else:
                    prim.argb[1] = d[3]
                    prim.flat = flat
                zscale = 16776960.0 * 128
                if z:
                    zq = d[4:] if flat else d[12:]
                    zg = zq[2] - (1 << 32 if zq[2] >> 31 else 0)
                    prim.z[0] = zq[0] / zscale
                    prim.z[1] = (zq[0] + zg * (0 if point else dmaj)) / zscale
                stip = bool(cmd >> 27 & 1)
                if stip:
                    prim.stipple = prim.stipple_reset = 1
                    prim.stipple_factor, prim.stipple_pattern = (st[0x6c] >> 16 & 255) + 1, st[0x6c] & 0xffff
                s = I1State(z_test=z, z_write=not st.get(0x4c, 0) >> 5 & 1, z_function=st.get(0x4c, 0) & 7)
                if cmd >> 23 & 1:
                    af = st[0x80]
                    s.alpha_test = cmd >> 25 & 1
                    s.alpha_function, s.alpha_reference = af >> 16 & 7, af >> 8 & 255
                    s.blend = int((af & 0xff) != 0x01 or not s.alpha_test)
                    s.src_factor, s.dst_factor = af & 15, af >> 4 & 15
                dst = st[0xc0]
                t = Target(device=0x9880, width=64, height=64, pitch_pixels=(dst >> 20 & 0x1ff) * 8, cpp=2,
                           offset=(dst & 0xfffff) * 8, framebuffer_bytes=8 << 20, x2=64, y2=64)
                if z:
                    t.depth_offset, t.depth_cpp = (st[0xd8] & 0xfffff) * 8, 2
                    t.depth_pitch_pixels = (st[0xd8] >> 20 & 0x1ff) * 8
                pairs = (Pair * 64)()
                n = lib.gpuhist_trident_i1_prim_packet(ctypes.byref(t), ctypes.byref(s), ctypes.byref(prim), pairs, 64)
                self.assertGreater(n, 0, scene)
                mine = [(pairs[i].reg, pairs[i].value) for i in range(n)]
                head = next(i for i, (r, v) in enumerate(mine) if r == 0x213c)
                regs = dict(mine[:head + 1])
                self.assertEqual(regs[0x21b8], dst, scene)                       # base 0 here, base 2 in the ICD
                # command: CiukiOS draws on surface 0 without the ICD's dither and lit-texture bits
                self.assertEqual(regs[0x2144] & 0xfff80001, cmd & 0xfff80001 & ~0x00050000, scene)
                self.assertEqual(regs[0x2130], attr, scene)
                self.assertEqual(regs[0x213c], typ, scene)
                if 0x216c in regs:
                    self.assertEqual(regs[0x216c], st[0x6c], scene)
                for reg in (0x214c, 0x21d8):
                    if reg in regs:
                        self.assertEqual(regs[reg], st[reg - 0x2100], scene)
                if 0x2180 in regs:
                    self.assertEqual(regs[0x2180] & 0x0007ffff, st[0x80] & 0x0007ffff, scene)
                words = [v for r, v in mine[head + 1:]]
                self.assertEqual(len(words), len(d), scene)
                self.assertEqual(words[:4], d[:4], scene)                         # edge and colour start
                for i in range(4, len(d)):
                    a, b = words[i], d[i]
                    a -= (1 << 32) if a >> 31 else 0
                    b -= (1 << 32) if b >> 31 else 0
                    zword = z and i >= (4 if flat else 12)
                    # colour gradients: the ICD derives them from its float colour (1.0 -> 254.99.., its start byte
                    # truncated to 254), CiukiOS from the 8-bit colours: at most 1.5 colour units over the line
                    tol = (abs(b) >> 20) + 64 if zword else 2 + (6144 // max(1, dmaj) if not point else 0)
                    self.assertLessEqual(abs(a - b), tol, '%s word %d: %08x vs %08x' % (scene, i, words[i], d[i]))
                compared += 1
        self.assertGreater(compared, 25)
        print('Blade RE lines/points vs vendor ICD: %d records (smooth, flat, Z, blend, alpha test, style, wide, '
              'points, non-integer positions): edge words, command, attribute, type, colour start identical; '
              'gradients within 1.5 colour units, Z within 2^-20 PASS' % compared,
              flush=True)

    def test_blade_strips_fills_match_vendor(self):
        """Round 4: strip and fan continuation words (VT8601A p.117 working vertex index) and the glClear fill of
        Trident's Blade ICD against the CiukiOS builders; the ICD folds lighting (specular included) into the
        vertex colour (no specular parameter: attribute bit 27 never set)."""
        lib = self._lib()
        caps = self._capture_all()
        for scene, fan in (('stripn:8', 0), ('fann:7', 1), ('strip', 0)):
            recs = [it for kind, head, items in caps[('tridicdp.dll', scene)] for it in items if it[0] == 'prim']
            first = next(i for i, it in enumerate(recs) if it[1] == 0x40200000)
            cont = []
            for it in recs[first + 1:]:
                if it[1] >> 21 & 1:
                    break
                cont.append(it)
            verts = [recs[first][2][k * 3:(k + 1) * 3] for k in range(3)] + [it[2] for it in cont]
            sv = (SceneVertex * len(verts))()
            for k, q in enumerate(verts):
                sv[k].argb, sv[k].x, sv[k].y = q[0], f32(q[1]), f32(q[2])
            t = Target(device=0x9880, width=64, height=64, pitch_pixels=64, cpp=2, framebuffer_bytes=8 << 20,
                       x2=64, y2=64)
            pairs = (Pair * 256)()
            n = lib.gpuhist_trident_i1_strip_packet(ctypes.byref(t), ctypes.byref(I1State()), sv, len(verts), fan,
                                                    pairs, 256)
            self.assertGreater(n, 0, scene)
            mine = [(pairs[i].reg, pairs[i].value) for i in range(n)]
            types = [v for r, v in mine if r == 0x213c]
            self.assertEqual([v >> 19 & 3 for v in types[1:]], [it[1] >> 19 & 3 for it in cont], scene)
            self.assertEqual([v & 0xeffffffc for v in types[1:]], [it[1] for it in cont], scene)   # but last/flat
            words = [v for i, (r, v) in enumerate(mine) if i > next(j for j, (rr, _) in enumerate(mine) if rr == 0x213c)
                     and r != 0x213c]
            self.assertEqual(words, [w for q in verts for w in q], scene)
        fills = 0
        for scene in ('clear', 'cleardepth', 'clearsc:4:8:32:16:cz', 'clearsc:0:0:64:64:c'):
            st = {}
            for kind, head, items in caps[('tridicdp.dll', scene)]:
                for it in items:
                    if it[0] != 'reg':
                        continue
                    st[it[1]] = it[2]
                    if it[1] != 0x0c:
                        continue
                    dst = st[0xc0]
                    depth = (dst & 0xfffff) * 8 == 0x98000
                    t = Target(device=0x9880, width=64, height=64, pitch_pixels=64, cpp=2,
                               offset=0x96000, depth_offset=0x98000, depth_pitch_pixels=64, depth_cpp=2,
                               framebuffer_bytes=8 << 20, x2=64, y2=64)
                    x1, y1, x2, y2 = st[0x08] & 0xffff, st[0x08] >> 16, st[0x0c] & 0xffff, st[0x0c] >> 16
                    pairs = (Pair * 8)()
                    n = lib.gpuhist_trident_i1_fill_packet(ctypes.byref(t), int(depth), st[0x60] & 0xffff,
                                                           x1, y1, x2, y2, pairs, 8)
                    self.assertEqual(n, 6, scene)
                    mine = {pairs[i].reg: pairs[i].value for i in range(n)}
                    self.assertEqual(mine[0x21b8], dst, scene)
                    self.assertEqual(mine[0x2160], st[0x60], scene)
                    self.assertEqual(mine[0x2180], st[0x80], scene)
                    self.assertEqual(mine[0x2144] ^ st[0x44], 0x00050000, scene)  # surface 0 vs the ICD's 2
                    self.assertEqual((mine[0x2108], mine[0x210c]), (st[0x08], st[0x0c]), scene)
                    fills += 1
        self.assertEqual(fills, 1 + 2 + 2 + 1)   # clear, cleardepth, clearsc colour+Z, clearsc colour
        for scene in ('specular', 'speculartex'):
            attrs = [v for kind, head, items in caps[('tridicdp.dll', scene)] for it in items
                     if it[0] == 'reg' and it[1] == 0x30 for v in [it[2]]]
            self.assertTrue(attrs and not any(a >> 27 & 1 for a in attrs), scene)
        print('Blade strips/fans (continuation slots and vertex words), glClear fills (%d) vs vendor ICD; lighting '
              'folded into the vertex colour (no specular parameter) PASS' % fills, flush=True)

    def test_xp_texture_unit_fields(self):
        """Round 4: the XP texture-unit fields the design document decodes (docs/design/trident-blade-3d-commands.md
        "XP texture unit"): pitch, sizes and their logarithms, filters, texel format codes, normalised U/V. The unit is
        not admitted (combiner, wrap and level bases undecoded); this pins the evidence."""
        caps = self._capture_all()

        def state(key):
            st, fmt, draw = {}, None, None
            for kind, head, items in caps[('tridicdf.dll', TEX_R4[key])]:
                for it in items:
                    if it[0] == 'reg':
                        st[it[1]] = it[2]
                    elif it[0] == 'fmt':
                        fmt = it[1]
                    elif it[0] == 'draw':
                        draw = it
            return st, fmt, draw
        base = ('0x1908', '16x16', '0x2600', '0x2600', '0x2100', 1)
        st, fmt, draw = state(base)
        self.assertEqual(fmt & 0xfffff, 0x36c20)                        # X Y W ARGB U V
        self.assertEqual([f32(draw[2][k * 6 + 4]) for k in range(3)], [0.0, 2.0, 1.0])   # U = s (capture.c tex:)
        self.assertEqual([f32(draw[2][k * 6 + 5]) for k in range(3)], [0.0, 0.0, 3.0])
        self.assertTrue(st[0x2c04] >> 8 & 1 and st[0x2c04] >> 10 & 1)
        for (w, h), key in (((16, 16), base), ((32, 16), ('0x1908', '32x16') + base[2:]),
                            ((16, 64), ('0x1908', '16x64') + base[2:]), ((256, 8), ('0x1908', '256x8') + base[2:])):
            st, _, _ = state(key)
            lw, lh = w.bit_length() - 1, h.bit_length() - 1
            self.assertEqual(st[0x2d80], (w * 2) << 16, key)              # pitch bytes << 16 (4444 texels)
            self.assertEqual(st[0x2d98], lw << 28 | w << 16, key)
            self.assertEqual(st[0x2db0], lh << 28 | h << 16, key)
            self.assertEqual(st[0x2dc8], lw << 28 | lh << 20 | 0xff, key)
            self.assertEqual(st[0x2dd4], (4096 // w) << 16 | 4096 // h, key)
        # round 5: with the harness's mipmap chain the ICD writes bits 31-28 = 4 (the last level of a 16x16 chain) for
        # the mip filters too (round 4 saw 0x02092400 / 0x01000000 without one)
        filters = {('0x2601', '0x2600', 1): 0x40090000, ('0x2600', '0x2601', 1): 0x40002400,
                   ('0x2703', '0x2601', 5): 0x42092400, ('0x2700', '0x2600', 5): 0x41000000}
        for (mn, mg, lv), want in filters.items():
            self.assertEqual(state(('0x1908', '16x16', mn, mg, '0x2100', lv))[0][0x2d30], want, (mn, mg))
        codes = {'0x1908': 0x8c, '0x8057': 0x88, '0x1907': 0x84, '0x1906': 0x40, '0x1909': 0x20, '0x190A': 0x28,
                 '0x8049': 0x30}
        for ifmt, code in codes.items():
            self.assertEqual(state((ifmt,) + base[1:])[0][0x2d00] >> 8 & 0xff, code, ifmt)
        envs = {'0x2100': 0x00101204, '0x2101': 0x0ca82112, '0x1E01': 0x04002224, '0x0BE2': 0x04d01214}
        for env, want in envs.items():
            self.assertEqual(state(base[:4] + (env, 1))[0][0x2d04], want, env)
        print('XP texture unit (vendor ICD): pitch, sizes, logarithms, reciprocals, filters, 7 texel formats and 4 '
              'environment words as decoded PASS', flush=True)

    def test_xp_texture_matches_vendor(self):
        """Round 5: the XP texture unit admitted from the vendor's own records. For every captured texture scene the
        CiukiOS builder, fed the decoded state (format, environment, size, levels, filters and the vendor's level
        bases), reproduces both texture blocks word for word in the ICD's register order, and the textured vertex
        words (X Y [Z] W ARGB U V); the cases CiukiOS leaves to Mesa are the ones the ICD disables (DECAL on
        A/L/LA/I) or whose vendor word departs from GL (REPLACE on ALPHA)."""
        lib = self._lib()
        caps = self._capture_all()
        compared = skipped = 0
        mins = {'0x2600': (0, 0), '0x2601': (1, 0), '0x2700': (0, 1), '0x2701': (1, 1), '0x2702': (0, 2), '0x2703': (1, 2)}
        for scene in TEX_R5[:-1]:
            f = scene.split(':')
            ifmt, size, mn, mg, env, levels = f[1], f[2], f[3], f[4], f[7], int(f[9])
            seq, fmt, draw = [], None, None
            for kind, head, items in caps[('tridicdf.dll', scene)]:
                for it in items:
                    if it[0] == 'reg' and 0x2d00 <= it[1] <= 0x2dfc:
                        seq.append((it[1], it[2]))
                    elif it[0] == 'fmt':
                        fmt = it[1]
                    elif it[0] == 'draw':
                        draw = it
            w, h = (int(x) for x in size.split('x'))
            fmt_code, env_code = TEX_FORMATS[ifmt], TEX_ENVS.get(env)
            if not seq or seq[0][1] & 0xffff00 == 0:      # the ICD disabled texturing (DECAL on A/L/LA/I)
                self.assertEqual(env, '0x2101')
                self.assertIn(ifmt, ('0x1906', '0x1909', '0x190A', '0x8049'))
                skipped += 1
                continue
            vend = {}
            for r, v in seq[:42]:
                vend[r] = v
            x = XPTexture(format=fmt_code, env=env_code, log2_width=w.bit_length() - 1, log2_height=h.bit_length() - 1,
                          levels=levels, minify_linear=mins[mn][0], magnify_linear=mg == '0x2601', mipmap=mins[mn][1])
            for l in range(levels):
                x.base[l] = vend[0x2d50 + 4 * l]
            out = (ctypes.c_uint32 * 104)()
            n = lib.gpuhist_trident_xp_texture_block(ctypes.byref(x), out, 104)
            if env == '0x1E01' and ifmt == '0x1906':
                self.assertEqual(n, -22, scene)            # REPLACE on ALPHA: the vendor keeps the fragment alpha
                self.assertEqual(vend[0x2d04], 0x04001112)
                skipped += 1
                continue
            self.assertEqual(n, 104, scene)
            mine = [(0x2000 + ((out[2 * i] >> 4) & 0xfff) * 4, out[2 * i + 1]) for i in range(52)]
            self.assertEqual(mine, seq[:52], scene)
            self.assertEqual(fmt & 0xfffff, 0x36c20, scene)
            # the textured vertex words: the builder's X Y W ARGB U V from the vendor's own vertex values
            t = Target(device=0x9910, width=64, height=64, pitch_pixels=64, cpp=2, offset=0x96000,
                       framebuffer_bytes=8 << 20, x2=64, y2=64)
            st = XPState(texture=1, tex=x)
            verts, tcs = (Vertex * 3)(), (TexCoord * 3)()
            for k in range(3):
                q = draw[2][k * 6:(k + 1) * 6]
                verts[k].x, verts[k].y, verts[k].argb = f32(q[0]), f32(q[1]), q[3]
                tcs[k].w, tcs[k].u, tcs[k].v = f32(q[2]), f32(q[4]), f32(q[5])
            words = (ctypes.c_uint32 * 256)()
            m = lib.gpuhist_trident_xp_tex_words(ctypes.byref(t), ctypes.byref(st), verts, tcs, None, words, 256)
            self.assertGreater(m, 0, scene)
            self.assertEqual(list(words[m - 20:m]), [fmt, draw[1]] + list(draw[2]), scene)
            compared += 1
        # perspective: W = 1 / clip w and Z before W (C:persp with texture)
        for kind, head, items in caps[('tridicdf.dll', TEX_R5[-1])]:
            for it in items:
                if it[0] == 'fmt':
                    self.assertEqual(it[1] & 0xfffff, 0x3ec20)
                if it[0] == 'draw':
                    self.assertEqual([round(f32(it[2][k * 7 + 3]), 6) for k in range(3)], [0.5, 0.25, 0.125])
        self.assertGreaterEqual(compared, 30)
        print('XP texture unit vs vendor: %d records with both texture blocks and the textured vertex words identical; '
              '%d cases left to Mesa as decided (DECAL on A/L/LA/I disabled by the ICD, REPLACE on ALPHA) PASS'
              % (compared, skipped), flush=True)

    def test_depth_formats_vendor(self):
        """Round 5: the vendors' depth encodings (lead decision 1) and the XP '24-bit' finding. Blade 24-bit Z in a
        32-bit slot: vertices (1 - z) x 0xffffff / 2, RE Z likewise in 25.7, clear (1 - z) x 0xffffff | 0x80000000,
        compare codes unchanged; the Blade -z=32 format programs the same registers with z x 2^23 and a clear of
        z x 0x7fffff80. XP 32-bit Z: vertices z, clear z x 0xffffffff, 32-bit fill. XP -z=24: the 16-bit Z unit
        (0x2c28 bit 17 clear) at a 3 x width pitch, 1 - z vertices, the 24-bit clear value through a 16-bit fill."""
        lib = self._lib()
        caps = self._capture_all()

        def regs(icd, scene):
            out, prims = [], []
            for kind, head, items in caps[(icd, scene)]:
                for it in items:
                    if it[0] == 'reg':
                        out.append((it[1], it[2]))
                    elif it[0] in ('prim', 'rprim', 'draw'):
                        prims.append(it)
            return out, prims
        r, p = regs('tridicdp.dll', DEPTH_R5[3])
        st = dict(r)
        self.assertEqual(st[0xd8] >> 30, 1)
        tri = next(x for x in p if x[0] == 'prim' and x[1] >> 21 & 1)
        zs = [f32(tri[2][k * 4 + 1]) for k in range(3)]                    # window z 1, 0.5, 0.25
        self.assertEqual(zs, [0.0, float(struct.unpack('<f', struct.pack('<f', 0.5 * 16777215 / 2))[0]),
                              float(struct.unpack('<f', struct.pack('<f', 0.75 * 16777215 / 2))[0])])
        self.assertEqual(st[0x4c] & 7, 1)                                 # GL_LESS: the code is unchanged
        # the CiukiOS builder sends the same vertex Z for a 24-bit slot
        t = Target(device=0x9880, width=64, height=64, pitch_pixels=64, cpp=2, offset=0x96000, depth_offset=0x98000,
                   depth_pitch_pixels=64, framebuffer_bytes=8 << 20, x2=64, y2=64, depth_cpp=4)
        s = I1State(z_test=1, z_write=1, z_function=1)
        verts = (SceneVertex * 3)()
        for k, z in enumerate((1.0, 0.5, 0.25)):
            verts[k].x, verts[k].y, verts[k].z, verts[k].argb = 8 + 20 * k, 8 + 10 * (k & 1), z, 0xffffffff
        pairs = (Pair * 64)()
        n = lib.gpuhist_trident_i1_scene_packet(ctypes.byref(t), ctypes.byref(s), verts, pairs, 64)
        head = next(i for i in range(n) if pairs[i].reg == 0x213c)
        self.assertEqual([f32(pairs[head + 1 + k * 4 + 1].value) for k in range(3)], zs)
        rp = next(x for x in p if x[0] == 'rprim')
        self.assertEqual(rp[2][12], 0)                                    # RE Z of window z 1.0: 0 (1 - z)
        clear = dict(regs('tridicdp.dll', DEPTH_R5[0])[0])
        self.assertEqual(clear[0x60], 0x807fffff)                         # ClearDepth 0.5
        z32 = dict(regs('tridicdp.dll', DEPTH_R5[1])[0])
        self.assertEqual(z32[0x60], 0x3fffffc0)                           # -z=32 ClearDepth 0.5
        r32, p32 = regs('tridicdp.dll', DEPTH_R5[4])                      # -z=32: the same Z register, z x 2^23
        tri32 = next(x for x in p32 if x[0] == 'prim' and x[1] >> 21 & 1)
        self.assertEqual(dict(r32)[0xd8], st[0xd8])
        for k, want in enumerate((1 << 23, 1 << 22, 1 << 21)):              # window z 1, 0.5, 0.25 x 2^23
            self.assertLess(abs(f32(tri32[2][k * 4 + 1]) - want), 8)
        # XP
        xp24 = dict(regs('tridicdf.dll', DEPTH_R5[0])[0])
        self.assertEqual((xp24[0x2150] >> 18, xp24[0x2158], xp24[0x2124]), (192, 0x807fffff, 0xf0010102))
        xp32 = dict(regs('tridicdf.dll', DEPTH_R5[1])[0])
        self.assertEqual((xp32[0x2150] >> 18, xp32[0x2158], xp32[0x2124]), (256, 0x7fffffff, 0xf0010202))
        r, p = regs('tridicdf.dll', DEPTH_R5[3])
        self.assertEqual(dict(r)[0x2c28], 0x200000c0)                     # bit 17 clear, pitch 3 x 64
        self.assertEqual([f32(p[0][2][k * 4 + 2]) for k in range(3)], [0.0, 0.5, 0.75])
        r, p = regs('tridicdf.dll', DEPTH_R5[4])
        self.assertEqual(dict(r)[0x2c28], 0x20020100)
        self.assertEqual([f32(p[0][2][k * 4 + 2]) for k in range(3)], [1.0, 0.5, 0.25])
        r, p = regs('tridicdf.dll', DEPTH_R5[5])
        self.assertEqual(dict(r)[0x2c28], 0x200000c0)                     # also in a 32-bit mode
        print('Depth formats (vendor ICDs): Blade 24-bit 1 - z (vertices, RE, clear) = the CiukiOS builder, Blade -z=32 '
              'on the same registers, XP 32-bit z / z x 0xffffffff, XP "24-bit" = 16-bit Z unit at a 3w pitch PASS',
              flush=True)

    def test_xp_round4_match_vendor(self):
        """Round 4: XP line stipple (0x2c8c, enable bit 11, draw bit 20 on a pattern restart), the polygon-stipple
        table (0x2cbc/0x2cc0), strip/fan continuation words, the 2D glClear fill, and the placement of non-integer
        points and lines (truncated) against Trident's Blade XP ICD."""
        lib = self._lib()
        caps = self._capture_all()
        checked = 0
        # stippled lines: the builder from the same state reproduces the vendor's record words
        for scene in ('line:4:4:60:40:ffffffff:ffffffff:3:a5c3', 'slines:4:4:60:40:ffffffff:ffffffff:2:f0f0',
                      'linestipple'):
            st, fmt = {}, None
            for kind, head, items in caps[('tridicdf.dll', scene)]:
                for it in items:
                    if it[0] == 'reg':
                        st[it[1]] = it[2]
                    elif it[0] == 'fmt':
                        fmt = it[1]
                    elif it[0] == 'draw':
                        en = st[0x2c04]
                        self.assertTrue(en >> 11 & 1, scene)
                        t = Target(device=0x9910, width=64, height=64, pitch_pixels=(st[0x2c54] & 0xffff) // 2, cpp=2,
                                   offset=st[0x2c50], framebuffer_bytes=8 << 20, x1=st[0x2c84] >> 16,
                                   x2=st[0x2c84] & 0xfff, y1=st[0x2c80] >> 16 & 0xfff, y2=st[0x2c80] & 0xfff)
                        x = XPState(line_stipple=1, stipple_reset=it[1] >> 20 & 1, stipple_factor=st[0x2c8c] & 0xffff,
                                    stipple_pattern=st[0x2c8c] >> 16)
                        v = (Vertex * 3)()
                        for k in range(2):
                            q = it[2][k * 3:(k + 1) * 3]
                            v[k].x, v[k].y, v[k].argb = f32(q[0]), f32(q[1]), q[2]
                        words = (ctypes.c_uint32 * 64)()
                        n = lib.gpuhist_trident_xp_prim_words(ctypes.byref(t), ctypes.byref(x), 1, v, None, words, 64)
                        self.assertGreater(n, 0, scene)
                        w = list(words[:n])
                        regs = {0x2000 + ((w[i] >> 4) & 0xfff) * 4: w[i + 1] for i in range(0, n - 8, 2)}
                        for reg, value in regs.items():
                            self.assertEqual(value, st[reg] & ~1 if reg == 0x2c04 else st[reg], '%s %#x' % (scene, reg))
                        self.assertEqual(w[n - 8:], [fmt, it[1]] + list(it[2]), scene)
                        checked += 1
        draws = [it[1] for kind, head, items in caps[('tridicdf.dll', 'slines:4:4:60:40:ffffffff:ffffffff:2:f0f0')]
                 for it in items if it[0] == 'draw']
        self.assertEqual(draws, [0xfff88081, 0xffe88081])              # restart on the first segment only
        # polygon stipple table
        for scene in ('pstip:inc', 'pstip:one', 'stipple'):
            seq = [it for kind, head, items in caps[('tridicdf.dll', scene)] for it in items if it[0] == 'reg']
            i = max(k for k, it in enumerate(seq) if it[1] == 0x2cbc and it[2] == 0x30000)
            table = [it[2] for it in seq[i + 1:i + 33]]
            if scene == 'pstip:inc':
                mask = bytes((k + 1) & 255 for k in range(128))
            elif scene == 'pstip:one':
                mask = bytes([0x80] + [0] * 127)
            else:
                mask = bytes(0xaa if k & 4 else 0x55 for k in range(128))
            words = (ctypes.c_uint32 * 66)()
            self.assertEqual(lib.gpuhist_trident_xp_stipple_words(mask, words, 66), 66)
            self.assertEqual([words[2 + 2 * k + 1] for k in range(32)], table, scene)
            self.assertTrue(any(it[1] == 0x2c04 and it[2] >> 12 & 1 for it in seq), scene)
            checked += 1
        # strips and fans: continuation words and vertices
        for scene, fan in (('stripn:8', 0), ('fann:7', 1)):
            items = [it for kind, head, its in caps[('tridicdf.dll', scene)] for it in its if it[0] == 'draw']
            verts = [items[0][2][k * 3:(k + 1) * 3] for k in range(3)] + [it[2] for it in items[1:]]
            v = (Vertex * len(verts))()
            for k, q in enumerate(verts):
                v[k].x, v[k].y, v[k].argb = f32(q[0]), f32(q[1]), q[2]
            t = Target(device=0x9910, width=64, height=64, pitch_pixels=64, cpp=2, offset=0x96000,
                       framebuffer_bytes=8 << 20, x2=64, y2=64)
            words = (ctypes.c_uint32 * 256)()
            n = lib.gpuhist_trident_xp_strip_words(ctypes.byref(t), ctypes.byref(XPState()), v, None, len(verts), fan,
                                                   words, 256)
            self.assertGreater(n, 0, scene)
            tail = list(words[n - 4 * (len(verts) - 3):n])
            self.assertEqual(tail, [w for it in items[1:] for w in [it[1]] + list(it[2])], scene)
            checked += 1
        # 2D fills of glClear
        for scene in ('clear', 'cleardepth', 'clearsc:4:8:32:16:cz', 'clearsc:0:0:64:64:c'):
            seq = [it for kind, head, items in caps[('tridicdf.dll', scene)] for it in items if it[0] == 'reg']
            starts = [k for k, it in enumerate(seq) if it[1] == 0x2150]
            self.assertTrue(starts, scene)
            for k in starts:
                rec = seq[k:k + 11]
                d = {it[1]: it[2] for it in rec[:7]}
                depth = (d[0x2150] & 0x3ffff) << 4 == 0x98000
                t = Target(device=0x9910, width=64, height=64, pitch_pixels=64, cpp=2, offset=0x96000,
                           depth_offset=0x98000, depth_pitch_pixels=64, depth_cpp=2, framebuffer_bytes=8 << 20,
                           x2=64, y2=64)
                words = (ctypes.c_uint32 * 22)()
                n = lib.gpuhist_trident_xp_fill_words(ctypes.byref(t), int(depth), d[0x2158], d[0x2138] >> 16,
                                                      d[0x2138] & 0xffff, d[0x2140] >> 16, d[0x2140] & 0xffff,
                                                      words, 22)
                self.assertEqual(n, 22, scene)
                self.assertEqual([(0x2000 + ((words[i] >> 4) & 0xfff) * 4, words[i + 1]) for i in range(0, 22, 2)],
                                 [(it[1], it[2]) for it in rec], scene)
                checked += 1
        # placement of non-integer positions: truncated, y flipped (x, 63 - y)
        for scene, want in (('point:10.75:10.25:ff804020', [(10.0, 53.0)]),
                            ('line:4.25:4.75:60.5:40.5:ffffffff:ff000000', [(4.0, 59.0), (60.0, 23.0)])):
            d = [it for kind, head, items in caps[('tridicdf.dll', scene)] for it in items if it[0] == 'draw'][0]
            self.assertEqual([(f32(d[2][k * 3]), f32(d[2][k * 3 + 1])) for k in range(len(want))], want, scene)
        # lighting: the specular term is folded into the vertex colour (no specular word in the format)
        fmts = [it[1] for kind, head, items in caps[('tridicdf.dll', 'specular')] for it in items if it[0] == 'fmt']
        self.assertTrue(fmts and all(f & 0xfffff == 0x32020 for f in fmts))
        print('XP round 4 vs vendor ICD: %d stippled lines, stipple tables, strips/fans and glClear fills identical; '
              'truncated placement; lighting folded into the colour PASS' % checked, flush=True)

    # --------------------------------------------------------------------- XP
    # ------------------------------------------------------------------ round 6
    @staticmethod
    def _point_origin(x, y, size):
        """The top-left vendor pixel of a point of `size` at GL (x, y) in a 64-row window: the OpenGL 1.1 section 3.3
        square (odd sizes around the pixel centre, even sizes around the nearest corner), rows from the top (the
        rule of trident_render.h gpuhist_trident_blade_point_origin)."""
        if size & 1:
            return math.floor(x) - (size - 1) // 2, math.ceil(64 - y) - (size + 1) // 2
        return math.floor(x + .5) - size // 2, math.ceil(64 - y - .5) - size // 2

    def _rprims(self, scene):
        out, st = [], {}
        for kind, head, items in self._capture_all()[('tridicdp.dll', scene)]:
            for it in items:
                if it[0] == 'reg':
                    st[it[1]] = it[2]
                elif it[0] == 'rprim':
                    out.append((dict(st), it[1], list(it[2])))
        return out

    def test_round6_blade_match_vendor(self):
        """Round 6: textured Blade RE lines and points (tline:, tpoint:; VT8601A p.122 texture and perspective
        parameters), wide points (ps:) and the -z=32 path (lead decision 2), from Trident's Blade ICD against the
        CiukiOS builder: texture words, edge words, attribute, type and command bits identical; W = 0.5 q / max q on
        a line and q on a point, U = u W, V = v W; a point of size n > 1 is n columns from the GL 1.1 square's
        top-left pixel, each ending n + 1 rows below with error term 1."""
        lib = self._lib()
        compared = 0
        for scene in SCENES_R6_BLADE:
            part = [p for p in scene.split(',') if p.startswith(('tline:', 'tpoint:'))]
            if not part:
                continue
            f = [float(x) for x in part[0].split(':')[1:]]
            recs = self._rprims(scene)
            self.assertTrue(recs, scene)
            point = part[0].startswith('tpoint')
            lw = int(scene.split('lw:')[1].split(',')[0]) if 'lw:' in scene else 1
            ps = int(scene.split('ps:')[1].split(',')[0]) if 'ps:' in scene else 1
            self.assertEqual(len(recs), ps if point else lw, scene)
            for idx, (st, typ, d) in enumerate(recs):
                attr, cmd = st[0x30], st[0x44]
                self.assertEqual(attr & 0x70000000, 0x70000000, scene)        # texture, perspective, colour
                self.assertTrue(cmd >> 24 & 1, scene)
                z = attr >> 31
                prim = BladePrim(primitive=1 if point else 0, width=ps if point else lw)
                if point:
                    prim.x[0], prim.y[0] = self._point_origin(f[0], f[1], ps)
                    prim.q[0], prim.u[0], prim.v[0] = 1 / f[4], f[2] * 16, f[3] * 16
                else:
                    prim.x[0], prim.y[0], prim.x[1], prim.y[1] = int(f[0]), 63 - int(f[1]), int(f[5]), 63 - int(f[6])
                    prim.q[0], prim.q[1] = 1 / f[4], 1 / f[9]
                    prim.u[0], prim.v[0], prim.u[1], prim.v[1] = f[2] * 16, f[3] * 16, f[7] * 16, f[8] * 16
                    prim.z[0] = prim.z[1] = 0.5
                prim.argb[0] = prim.argb[1] = 0xffffffff
                s = I1State(texture=1, z_test=z, z_write=1, z_function=st.get(0x4c, 0) & 7)
                tc = st[0xa0]
                s.tex.log2_width, s.tex.log2_height, s.tex.texel_format = tc & 15, tc >> 4 & 15, tc >> 12 & 7
                s.tex.constant_alpha, s.tex.colour_key = st[0xa4] >> 24, st[0xa4] & 0xffffff
                s.tex.colour_function, s.tex.alpha_function = st[0x50] & 3, st[0x50] >> 2 & 3
                s.tex.base[0] = st[0xdc]
                dst = st[0xc0]
                t = Target(device=0x9880, width=64, height=64, pitch_pixels=(dst >> 20 & 0x1ff) * 8, cpp=2,
                           offset=(dst & 0xfffff) * 8, framebuffer_bytes=8 << 20, x2=64, y2=64,
                           texture_offset=st[0xdc], texture_bytes=0x10000)
                if z:
                    t.depth_offset, t.depth_cpp = (st[0xd8] & 0xfffff) * 8, 2
                    t.depth_pitch_pixels = (st[0xd8] >> 20 & 0x1ff) * 8
                pairs = (Pair * 512)()
                n = lib.gpuhist_trident_i1_prim_packet(ctypes.byref(t), ctypes.byref(s), ctypes.byref(prim), pairs, 512)
                self.assertGreater(n, 0, scene)
                heads = [i for i in range(n) if pairs[i].reg == 0x213c]
                self.assertEqual(len(heads), len(recs), scene)
                h = heads[idx]
                words = []
                for i in range(h + 1, n):
                    if pairs[i].reg != 0x2140 + 4 * len(words):
                        break
                    words.append(pairs[i].value)
                self.assertEqual(pairs[h].value, typ, scene)
                prev = {pairs[i].reg: pairs[i].value for i in range(heads[idx - 1] + 1 if idx else 0, h)}
                self.assertEqual(prev[0x2130], attr, scene)
                self.assertEqual(prev[0x2144] & 0xfff80001, cmd & 0xfff80001 & ~0x00050000, scene)
                self.assertEqual((prev[0x21a0], prev[0x21ac], prev[0x2150] & 0xffc0000f), (st[0xa0], st[0xac], st[0x50] & 0xffc0000f), scene)
                self.assertEqual(len(words), len(d), scene)
                self.assertEqual(words[:12], d[:12], scene)                     # edge, U/V/W words: identical
                compared += 1
        # wide untextured points: the same columns and rows as the vendor (ps:N, point:x:y)
        for scene in SCENES_R6_BLADE:
            if not scene.startswith('ps:') or 'tpoint' in scene:
                continue
            ps = int(scene.split(':')[1].split(',')[0])
            x, y = (float(v) for v in scene.split('point:')[1].split(':')[:2])
            recs = self._rprims(scene)
            self.assertEqual(len(recs), ps, scene)
            px, py = self._point_origin(x, y, ps)
            prim = BladePrim(primitive=1, width=ps)
            prim.x[0], prim.y[0], prim.argb[0] = px, py, recs[0][2][3]
            t = Target(device=0x9880, width=64, height=64, pitch_pixels=64, cpp=2, offset=0x96000,
                       framebuffer_bytes=8 << 20, x2=64, y2=64)
            pairs = (Pair * 512)()
            n = lib.gpuhist_trident_i1_prim_packet(ctypes.byref(t), ctypes.byref(I1State()), ctypes.byref(prim), pairs, 512)
            heads = [i for i in range(n) if pairs[i].reg == 0x213c]
            mine = [(pairs[h].value, [pairs[h + 1 + k].value for k in range(4)]) for h in heads]
            self.assertEqual(mine, [(typ, d) for st, typ, d in recs], scene)
            compared += 1
        # the -z=32 path (lead decision 2): vertex Z z x 2^23 and RE Z its 25.7, as the vendor's -z=32 format
        caps = self._capture_all()
        prims = [it for kind, head, items in caps[('tridicdp.dll', DEPTH_R5[4])] for it in items
                 if it[0] in ('prim', 'rprim')]
        tri = next(x for x in prims if x[0] == 'prim' and x[1] >> 21 & 1)
        t = Target(device=0x9880, width=64, height=64, pitch_pixels=64, cpp=2, offset=0x96000, depth_offset=0x98000,
                   depth_pitch_pixels=64, framebuffer_bytes=8 << 20, x2=64, y2=64, depth_cpp=4, depth_bits=32)
        s = I1State(z_test=1, z_write=1, z_function=1)
        verts = (SceneVertex * 3)()
        for k, zz in enumerate((1.0, 0.5, 0.25)):
            verts[k].x, verts[k].y, verts[k].z, verts[k].argb = 8 + 20 * k, 8 + 10 * (k & 1), zz, 0xffffffff
        pairs = (Pair * 64)()
        n = lib.gpuhist_trident_i1_scene_packet(ctypes.byref(t), ctypes.byref(s), verts, pairs, 64)
        head = next(i for i in range(n) if pairs[i].reg == 0x213c)
        for k in range(3):
            self.assertLess(abs(f32(pairs[head + 1 + k * 4 + 1].value) - f32(tri[2][k * 4 + 1])), 8)
        rp = next(x for x in prims if x[0] == 'rprim')
        zl = BladePrim(primitive=0, width=1)
        zl.x[0], zl.y[0], zl.x[1], zl.y[1], zl.argb[0], zl.argb[1] = 4, 59, 60, 23, 0xffffffff, 0xffffffff
        zl.z[0], zl.z[1] = 1.0, 0.0                                   # zline:..:-1..:1 -> window z 1 .. 0
        n = lib.gpuhist_trident_i1_prim_packet(ctypes.byref(t), ctypes.byref(s), ctypes.byref(zl), pairs, 64)
        head = next(i for i in range(n) if pairs[i].reg == 0x213c)
        self.assertEqual(pairs[head + 1 + 12].value, rp[2][12])          # RE Z start, 25.7: z x 0xffffff x 64
        self.assertEqual(rp[2][12], 0x3fffffc0)
        self.assertGreater(compared, 15)
        print('Blade round 6 vs vendor ICD: %d textured line/point and wide-point records (edge, U/V/W words, type, '
              'attribute, command and texture registers identical), the -z=32 vertex and RE Z PASS' % compared,
              flush=True)

    def test_round6_xp_match_vendor(self):
        """Round 6: the XP texture blocks once per texture state (texquad:, C:texture), BLEND with the environment
        colour (texenvcolor: x formats x 16/32 bpp), GL_CLAMP (0x2d00 bits 1 and 4) and the triangle placement (GL
        minus half a pixel, y minus 2^-11) from Trident's Blade XP ICD against the CiukiOS builder."""
        lib = self._lib()
        caps = self._capture_all()
        # 1. once per state: three textured triangles, one load (both blocks), then three draws
        seq = [it for kind, head, items in caps[('tridicdf.dll', 'boundtex:0x2100,enable:0x0DE1,texquad:3')]
               for it in items]
        loads = [i for i, it in enumerate(seq) if it[0] == 'reg' and it[1] == 0x2d00]
        draws = [i for i, it in enumerate(seq) if it[0] == 'draw']
        self.assertEqual(len(loads), 2)
        self.assertEqual(len(draws), 3)
        self.assertLess(loads[-1], draws[0])
        # a state change (C:texture: GL_LINEAR and GL_DECAL) reloads block 1 before the next draw
        seq = [it for kind, head, items in caps[('tridicdf.dll', 'texture')] for it in items]
        d2x = [it[2] for it in seq if it[0] == 'reg' and it[1] == 0x2d00]
        self.assertEqual([v & 0xff for v in d2x], [0x09, 0x80, 0x0b])
        # 2. the placement: GL (8, 8), (56, 8), (32, 56) in a 64-row window
        tri = next(it for kind, head, items in caps[('tridicdf.dll', 'triangle')] for it in items if it[0] == 'draw')
        self.assertEqual([round(f32(tri[2][k * 3 + j]), 6) for k in range(3) for j in range(2)],
                         [7.5, 55.499512, 55.5, 55.499512, 31.5, 7.499512])
        # 3. BLEND and the environment colour; 4. GL_CLAMP: the builder's blocks equal the vendor's
        compared = 0
        for scene in SCENES_R6_XP:
            name, _, opts = scene.partition('|')
            part = [p for p in name.split(',') if p.startswith('tex:')]
            if not part:
                continue
            f = part[0].split(':')[1:]
            ifmt, env, ws, wt = f[0], f[6], f[4], f[5]
            seq = [it for kind, head, items in caps[('tridicdf.dll', scene)] for it in items]
            blk = [(it[1], it[2]) for it in seq if it[0] == 'reg' and 0x2d00 <= it[1] <= 0x2dfc][:52]
            vend = dict(blk[:42])
            env_code = {'0x2100': 0, '0x2101': 1, '0x1E01': 2, '0x0BE2': 3}[env]
            x = XPTexture(format=TEX_FORMATS[ifmt], env=env_code, log2_width=4, log2_height=4, levels=1,
                          minify_linear=int(f[2] == '0x2601'), magnify_linear=int(f[3] == '0x2601'),
                          clamp_s=int(ws == '0x2900'), clamp_t=int(wt == '0x2900'), env_colour=vend[0x2d08])
            x.base[0] = vend[0x2d50]
            if '-bpp=32' in opts:
                c = [float(v) for v in name.split('texenvcolor:')[1].split(',')[0].split(':')] if 'texenvcolor:' in name else [0] * 4
                q = [int(min(1, max(0, v)) * 255 + .5) for v in c]
                self.assertEqual(vend[0x2d08], q[3] << 24 | q[0] << 16 | q[1] << 8 | q[2], scene)
            elif 'texenvcolor:' in name:
                c = [float(v) for v in name.split('texenvcolor:')[1].split(',')[0].split(':')]
                q = [int(min(1, max(0, v)) * (255 if i == 3 else 63 if i == 1 else 31) + .5) for i, v in enumerate(c)]
                self.assertEqual(vend[0x2d08], q[3] << 24 | q[0] << 16 | q[1] << 8 | q[2], scene)
            out = (ctypes.c_uint32 * 104)()
            n = lib.gpuhist_trident_xp_texture_block(ctypes.byref(x), out, 104)
            if env == '0x0BE2' and ifmt == '0x1906':
                self.assertEqual(n, -22, scene)                 # A8: GL's BLEND is MODULATE (the glue sends that)
                self.assertEqual(vend[0x2d04], 0x04d01212, scene)
                continue
            if env == '0x0BE2' and ifmt in ('0x190A', '0x8049'):   # round 7: A8L8, I8 with the vendor's own words
                self.assertEqual(vend[0x2d04], 0x04d01212, scene)
                self.assertEqual(vend[0x2d00] >> 28, 1, scene)
            self.assertEqual(n, 104, scene)
            mine = [(0x2000 + ((out[2 * i] >> 4) & 0xfff) * 4, out[2 * i + 1]) for i in range(52)]
            self.assertEqual(mine, blk, scene)
            compared += 1
        self.assertGreaterEqual(compared, 12)
        print('XP round 6 vs vendor ICD: one texture load for three triangles, block 1 reloaded on a state change, '
              'the -0.5 / 2^-11 placement, %d BLEND/GL_CLAMP/environment-colour blocks identical (round 7: A8L8/I8 BLEND '
              'included), A8 BLEND refused (sent as GL\'s equal MODULATE) PASS' % compared, flush=True)

    # ------------------------------------------------------------------ round 7
    def test_round7_offers(self):
        """Round 7: what each ICD drives. Blade "1.1.0", Blade XP "1.2.1"; neither offers an edge-clamp, mirrored-repeat
        or separate-specular extension, and both answer GL_INVALID_ENUM to GL_CLAMP_TO_EDGE (0x812F), GL_MIRRORED_REPEAT
        (0x8370) and GL_LIGHT_MODEL_COLOR_CONTROL / GL_SEPARATE_SPECULAR_COLOR, the wrap staying GL_REPEAT: the vendor
        never programs them, so Mesa draws them."""
        self._capture_all()
        notes = type(self).notes
        for icd, version in (('tridicdp.dll', '1.1.0'), ('tridicdf.dll', '1.2.1')):
            strings = dict(n[1].split('=', 1) for n in notes[(icd, 'strings')])
            self.assertEqual(strings['0x1f02'], version, icd)
            for absent in ('edge_clamp', 'mirrored', 'separate_specular'):
                self.assertNotIn(absent, strings['0x1f03'], icd)
            self.assertEqual(notes[(icd, SCENES_R7[1])], [['error', '0x500'], ['texparam', '0x2802=0x2901'],
                                                          ['error', '0x500'], ['texparam', '0x2802=0x2901']], icd)
            self.assertEqual(notes[(icd, SCENES_R7[2])], [['error', '0x500']], icd)
        print('ICD offers: Blade 1.1.0, Blade XP 1.2.1; GL_CLAMP_TO_EDGE, GL_MIRRORED_REPEAT and GL_SEPARATE_SPECULAR_COLOR '
              'refused with GL_INVALID_ENUM by both (never programmed) PASS', flush=True)

    def test_round7_xp_match_vendor(self):
        """Round 7: Trident's Blade XP ICD draws textured lines (stippled, wide, fogged, with Z, perspective W, 16 and
        32 bpp) and points with the textured triangle's vertex layout, a point wider than one pixel as a grid of
        one-pixel points over OpenGL 1.1's square, and wide lines from the minor offset -(w >> 1). The CiukiOS
        builder reproduces each record from the decoded state: registers, texture blocks, format, draw and vertex
        words."""
        lib = self._lib()
        caps = self._capture_all()
        compared = grids = 0
        for scene in SCENES_R7_XP:
            name, _, opts = scene.partition('|')
            if not ('tline:' in name or 'tpoint:' in name or ',point:' in name or name.startswith('ps:')):
                continue
            seq = [it for kind, head, items in caps[('tridicdf.dll', scene)] for it in items]
            st, tex, groups = {}, [], []
            for it in seq:
                if it[0] == 'reg':
                    st[it[1]] = it[2]
                    if 0x2d00 <= it[1] <= 0x2dfc:
                        tex.append((it[1], it[2]))
                elif it[0] == 'fmt':
                    groups.append([it[1]])
                elif it[0] == 'draw':
                    groups[-1] += [it[1]] + list(it[2])
            en, cpp = st[0x2c04], 4 if '-bpp=32' in opts else 2
            textured = en >> 8 & 1
            fmt = groups[0][0]
            prim = {0x10: 1, 0x00: 2}[fmt & 0xf0]
            z, fog = en >> 20 & 1, en >> 2 & 1
            per = 3 + z + fog + (3 if textured else 0)
            t = Target(device=0x9910, width=64, height=64, pitch_pixels=(st[0x2c54] & 0xffff) // cpp, cpp=cpp,
                       offset=st[0x2c50], depth_offset=st.get(0x2c24, 0), depth_pitch_pixels=64, depth_cpp=2,
                       framebuffer_bytes=8 << 20, x1=st[0x2c84] >> 16, x2=st[0x2c84] & 0xfff,
                       y1=st[0x2c80] >> 16 & 0xfff, y2=st[0x2c80] & 0xfff)
            x = XPState(z_test=z, z_write=en >> 19 & 1, z_function=st.get(0x2c28, 0) >> 29, fog=fog,
                        fog_colour=st.get(0x2c0c, 0), fog_start=st.get(0x2c10, 0), fog_scale=st.get(0x2c14, 0),
                        line_stipple=en >> 11 & 1, stipple_reset=groups[0][1] >> 20 & 1,
                        stipple_factor=st.get(0x2c8c, 0) & 0xffff, stipple_pattern=st.get(0x2c8c, 0) >> 16,
                        texture=textured)
            if textured:
                vend = dict(tex[-52:][:42])   # the record's blocks: the last texture writes
                fcode = {0x8c: 0, 0x84: 1, 0x88: 2, 0x40: 3, 0x20: 4, 0x28: 5, 0x30: 6}[vend[0x2d00] >> 8 & 0xff]
                ecode = {0x00101204: 0, 0x00101212: 0, 0x0ca82112: 1, 0x04002212: 2 if 'boundtex:0x1E01' in name else 1,
                         0x04002224: 2}[vend[0x2d04]]
                x.tex = XPTexture(format=fcode, env=ecode, log2_width=4, log2_height=4, levels=1,
                                  env_colour=vend[0x2d08])
                x.tex.base[0] = vend[0x2d50]
                blk = (ctypes.c_uint32 * 104)()
                self.assertEqual(lib.gpuhist_trident_xp_texture_block(ctypes.byref(x.tex), blk, 104), 104, scene)
                self.assertEqual([(0x2000 + ((blk[2 * i] >> 4) & 0xfff) * 4, blk[2 * i + 1]) for i in range(52)],
                                 tex[-52:], scene)
            for g in groups:
                self.assertEqual(g[0], fmt, scene)
            words = (ctypes.c_uint32 * 1024)()
            if prim == 2 and len(groups) > 1:
                # the grid: n x n points, rows then columns, from the top-left pixel of GL's square
                size = math.isqrt(len(groups))
                self.assertEqual(size * size, len(groups), scene)
                pos = [(f32(g[2]), f32(g[3])) for g in groups]
                gl = name.split('point:')[1].split(':')
                ox, oy = self._point_origin(float(gl[0]), float(gl[1]), size)
                self.assertEqual(pos, [(float(ox + k % size), float(oy + k // size)) for k in range(size * size)], scene)
                v = Vertex(x=f32(groups[0][2]), y=f32(groups[0][3]), argb=groups[0][2 + 2 + z + textured])
                tc = TexCoord(w=f32(groups[0][4 + z]), u=f32(groups[0][2 + per - 2]), v=f32(groups[0][2 + per - 1])) \
                    if textured else None
                n = lib.gpuhist_trident_xp_point_grid_words(ctypes.byref(t), ctypes.byref(x), ctypes.byref(v),
                                                            ctypes.byref(tc) if tc else None, None, size, words, 1024)
                self.assertGreater(n, 0, scene)
                self.assertEqual(list(words[n - len(groups) * (2 + per):n]), [w for g in groups for w in g], scene)
                grids += 1
                continue
            for g in groups:
                nv = 2 if prim == 1 else 1
                vs, tcs = (Vertex * 2)(), (TexCoord * 2)()
                fogb = (ctypes.c_uint8 * 2)()
                for k in range(nv):
                    q = g[2 + k * per:2 + (k + 1) * per]
                    vs[k].x, vs[k].y = f32(q[0]), f32(q[1])
                    if z:
                        vs[k].z = f32(q[2])
                    vs[k].argb = q[2 + z + textured]
                    if fog:
                        fogb[k] = q[3 + z + textured] >> 24
                    if textured:
                        tcs[k].w, tcs[k].u, tcs[k].v = f32(q[2 + z]), f32(q[per - 2]), f32(q[per - 1])
                if textured:
                    n = lib.gpuhist_trident_xp_tex_prim_words(ctypes.byref(t), ctypes.byref(x), prim, vs, tcs,
                                                              fogb if fog else None, words, 1024)
                else:
                    n = lib.gpuhist_trident_xp_prim_words(ctypes.byref(t), ctypes.byref(x), prim, vs,
                                                          fogb if fog else None, words, 1024)
                self.assertGreater(n, 0, scene)
                w = list(words[:n])
                self.assertEqual(w[n - len(g):], g, scene)
                regs = {0x2000 + ((w[i] >> 4) & 0xfff) * 4: w[i + 1] for i in range(0, n - len(g), 2)}
                for reg, value in regs.items():
                    if reg in (0x2c28, 0x2c24) or 0x2d00 <= reg <= 0x2dfc:
                        continue   # Z layout follows the target; texture blocks compared above
                    self.assertEqual(value, st[reg] & ~1 if reg == 0x2c04 else st[reg], '%s %#x' % (scene, reg))
                compared += 1
        # the line placement of a non-integer textured line: the truncated window position (round 4's rule)
        d = [it for kind, head, items in caps[('tridicdf.dll', TL + 'tline:4.5:4.25:0.5:0.25:1:60.75:40.5:2:1:1')]
             for it in items if it[0] == 'draw'][0]
        self.assertEqual([f32(d[2][0]), f32(d[2][1]), f32(d[2][6]), f32(d[2][7])], [4.0, 59.0, 60.0, 23.0])
        # wide lines: XP minor offsets in the vendor's coordinates from -(w >> 1) on an x-major line (along
        # height - 1 - y) and from -((w + 1) >> 1) on a y-major line (along x), textured or not; the Blade ICD's from
        # -((w - 1) >> 1) on both (round 4)
        offsets = 0
        for scene in [sc for sc in SCENES_R7_XP if 'lw:' in sc]:
            w = int(scene.split('lw:')[1].split(',')[0])
            ds = [it for kind, head, items in caps[('tridicdf.dll', scene)] for it in items if it[0] == 'draw']
            per = 6 if 'tline' in scene else 3
            xmajor = ':60:40' in scene
            base0 = 59.0 if xmajor else 4.0
            got = [f32(dd[2][1 if xmajor else 0]) - base0 for dd in ds]
            first = -(w >> 1) if xmajor else -((w + 1) >> 1)
            want = [float(k) for k in range(first, first + w)]
            self.assertEqual(sorted(got), want, scene)
            self.assertEqual(len(ds[0][2]), 2 * per, scene)
            offsets += 1
        for w in (2, 3):
            rs = self._rprims('lw:%d,line:4:4:60:40:ffffffff:ffffffff' % w)
            minors = sorted((r[2][0] & 0xffff) / 16 - 59 for r in rs)
            self.assertEqual(minors, [float(k) for k in range(-((w - 1) >> 1), w - ((w - 1) >> 1))])
        self.assertGreaterEqual(compared, 16)
        self.assertEqual(grids, 21)
        print('XP round 7 vs vendor ICD: %d textured line/point records (stippled, fog, Z, perspective) and %d '
              'wide-point grids identical to the builder; %d wide lines from -(w >> 1) x-major / -((w + 1) >> 1) '
              'y-major (the Blade ICD: -((w - 1) >> 1)) PASS' % (compared, grids, offsets), flush=True)

    def test_xp_builder_matches_vendor(self):
        lib = self._lib()
        sys.path.insert(0, str(HARNESS))
        import decode
        codes = {0x0000: 0, 0x4100: 1, 0x0420: 2, 0x4520: 3, 0x0820: 4, 0x4920: 5, 0x0c40: 6, 0x4d40: 7,
                 0x1040: 8, 0x5140: 9, 0x1500: 10}
        compared = 0
        prims = {0x20: (0, 3), 0x10: (1, 2), 0x00: (2, 1)}   # format low byte -> (TRIDENT_XP_*, vertices)
        kinds = set()
        for scene in ('triangle', 'depth', 'blend', 'alphatest', 'funcs', 'monofuncs', 'scissor', 'blendall', 'flat',
                      'lines', 'points', 'fog', 'fog2', 'fogexp', 'fogexp2'):
            st, fmt = {}, None
            for kind, head, items in self._capture_all()[('tridicdf.dll', scene)]:
                for it in items:
                    if it[0] == 'reg':
                        st[it[1]] = it[2]
                    elif it[0] == 'fmt':
                        fmt = it[1]
                    elif it[0] == 'draw':
                        en = st[0x2c04]
                        z = en >> 20 & 1
                        t = Target(device=0x9910, width=64, height=64, pitch_pixels=(st[0x2c54] & 0xffff) // 2,
                                   cpp=2, offset=st[0x2c50], framebuffer_bytes=8 << 20,
                                   x1=st[0x2c84] >> 16, x2=st[0x2c84] & 0xfff,
                                   y1=st[0x2c80] >> 16 & 0xfff, y2=st[0x2c80] & 0xfff)
                        s = XPState(z_test=z, z_write=en >> 19 & 1, z_function=st[0x2c28] >> 29,
                                    blend=en >> 1 & 1, alpha_test=en >> 15 & 1,
                                    alpha_function=st.get(0x2c34, 0) >> 29,
                                    alpha_reference=st.get(0x2c34, 0) >> 16 & 255)
                        if s.blend:
                            s.src_factor, s.dst_factor = codes[st[0x2c3c] >> 16], codes[st[0x2c3c] & 0xffff]
                        if z:
                            t.depth_offset, t.depth_cpp = st[0x2c24], 2
                            t.depth_pitch_pixels = (st[0x2c28] & 0xffff) // 2
                        fog = en >> 2 & 1
                        if fog:   # round 3: per-vertex fog (C:fog, C:fog2, C:fogexp2)
                            s.fog, s.fog_colour = 1, st[0x2c0c]
                            s.fog_start, s.fog_scale = st.get(0x2c10, 0), st.get(0x2c14, 0)
                        prim, nv = prims[fmt & 0xf0]
                        kinds.add((prim, fog))
                        per = decode.xp_words_per_vertex(fmt)
                        verts, fogs = (Vertex * 3)(), (ctypes.c_uint8 * 3)()
                        for k in range(nv):
                            q = it[2][k * per:(k + 1) * per]
                            verts[k].x, verts[k].y = f32(q[0]), f32(q[1])
                            verts[k].z = f32(q[2]) if z else 0
                            verts[k].argb = q[2 + z]
                            if fog:
                                self.assertEqual(q[3 + z] & 0xffffff, 0, scene)   # factor only
                                fogs[k] = q[3 + z] >> 24
                        words = (ctypes.c_uint32 * 44)()
                        n = lib.gpuhist_trident_xp_prim_words(ctypes.byref(t), ctypes.byref(s), prim, verts,
                                                              fogs if fog else None, words, 44)
                        self.assertGreater(n, 0, scene)
                        w = list(words[:n])
                        regs = {0x2000 + ((w[i] >> 4) & 0xfff) * 4: w[i + 1] for i in range(0, n - 2 - nv * per, 2)}
                        for reg, value in regs.items():
                            expect = st[reg] & ~1 if reg == 0x2c04 else st[reg]   # dither stays off
                            self.assertEqual(value, expect, '%s %#x' % (scene, reg))
                        self.assertEqual(w[n - 2 - nv * per:], [fmt, it[1]] + list(it[2]), scene)
                        compared += 1
        self.assertGreater(compared, 20)
        # triangles, lines and points without fog, triangles with fog
        self.assertEqual(kinds, {(0, 0), (1, 0), (2, 0), (0, 1)})
        print('XP builder vs vendor ICD: %d records identical (state registers incl. fog, format, draw, vertices; '
              'triangles, lines, points, fogged triangles) PASS' % compared, flush=True)


    # ------------------------------------------------------------------ round 8
    MINS = {'0x2600': (0, 0), '0x2601': (1, 0), '0x2700': (0, 1), '0x2701': (1, 1), '0x2702': (0, 2), '0x2703': (1, 2)}
    ENVS = {'0x2100': 0, '0x2101': 1, '0x1E01': 2, '0x0BE2': 3}

    @staticmethod
    def _r8_units(name):
        """The GL state a round-8 scene leaves on each unit: texdef spec, environment, enabled, env colour."""
        units, active = [None, None], 0
        colour = [[0.0] * 4, [0.0] * 4]
        for cmd in name.split(','):
            if cmd.startswith('texdef:'):
                f = cmd.split(':')[1:]
                active = int(f[0])
                units[active] = {'ifmt': f[1], 'size': f[2], 'min': f[3], 'mag': f[4], 'ws': f[5], 'wt': f[6],
                                 'env': f[7], 'levels': int(f[8]), 'on': True}
            elif cmd.startswith('active:'):
                active = int(cmd[7:])
            elif cmd.startswith('texenv:') and units[active]:
                units[active]['env'] = cmd[7:]
            elif cmd == 'disable:0x0DE1' and units[active]:
                units[active]['on'] = False
            elif cmd.startswith('texenvcolor:'):
                colour[active] = [float(v) for v in cmd[12:].split(':')]
        return units, colour

    def _r8_texture(self, u, bases, colour=0):
        w, h = (int(x) for x in u['size'].split('x'))
        mn = self.MINS[u['min']]
        x = XPTexture(format=TEX_FORMATS[u['ifmt']], env=self.ENVS[u['env']], log2_width=w.bit_length() - 1,
                      log2_height=h.bit_length() - 1, levels=u['levels'], minify_linear=mn[0],
                      magnify_linear=int(u['mag'] == '0x2601'), mipmap=mn[1], clamp_s=int(u['ws'] == '0x2900'),
                      clamp_t=int(u['wt'] == '0x2900'), env_colour=colour)
        for l in range(u['levels']):
            x.base[l] = bases[l] if l < len(bases) and bases[l] else 0x100000 + 0x1000 * l   # dropped levels: unused
        return x

    @staticmethod
    def _r8_loads(seq):
        """Each texture load (the 52 writes from a block-1 0x2d00) in the order of the stream."""
        loads = []
        for i, it in enumerate(seq):
            if it[0] == 'reg' and it[1] == 0x2d00 and not it[2] & 0x80:
                blk = [(x[1], x[2]) for x in seq[i:i + 60] if x[0] == 'reg' and 0x2d00 <= x[1] <= 0x2dfc][:52]
                loads.append(blk)
        return loads

    def _r8_blocks(self, lib, x0, x1):
        out = (ctypes.c_uint32 * 104)()
        n = lib.gpuhist_trident_xp_texture_blocks(ctypes.byref(x0), ctypes.byref(x1) if x1 is not None else None, out, 104)
        return n, [(0x2000 + ((out[2 * i] >> 4) & 0xfff) * 4, out[2 * i + 1]) for i in range(52)] if n == 104 else None

    def test_round8_offers(self):
        """Round 8: the Blade XP ICD offers GL_ARB_multitexture with two texture units and its entry points through
        DrvGetProcAddress (and no texture_env_combine/add)."""
        self._capture_all()
        notes = dict(n[1].split('=', 1) for n in type(self).notes[('tridicdf.dll', 'mexts')])
        self.assertEqual(notes['max_texture_units'], '2')
        for name in ('glActiveTextureARB', 'glClientActiveTextureARB', 'glMultiTexCoord2fARB'):
            self.assertEqual(notes[name], 'present', name)
        strings = dict(n[1].split('=', 1) for n in type(self).notes[('tridicdf.dll', 'strings')])
        self.assertIn('GL_ARB_multitexture', strings['0x1f03'])
        self.assertNotIn('env_combine', strings['0x1f03'])
        self.assertNotIn('env_add', strings['0x1f03'])
        print('XP ICD offers GL_ARB_multitexture: 2 units, ActiveTexture/ClientActiveTexture/MultiTexCoord present, '
              'no env_combine/env_add PASS', flush=True)

    def test_round8_xp_multitexture_match_vendor(self):
        """Round 8: the Blade XP ICD's second texture unit. For every captured two-unit scene the CiukiOS builder, fed the
        decoded GL state and the vendor's level bases, reproduces both texture blocks word for word (unit 1's format,
        combiner, filter, wrap, sizes, reciprocals, the shared level slots, the env colour) and the record's format,
        draw and vertex words (X Y [Z] W ARGB [fog] U V U1 V1) for triangles, strips, fans, lines, stippled and wide
        lines and points; unit 1 alone is the vendor's stage 0; the slot sharing matches all 81 + 6 size pairs."""
        lib = self._lib()
        caps = self._capture_all()
        sys.path.insert(0, str(HARNESS))
        import decode
        blocks = records = refused = alone = 0
        for scene in SCENES_R8_XP[1:]:
            name, _, opts = scene.partition('|')
            seq = [it for kind, head, items in caps[('tridicdf.dll', scene)] for it in items]
            units, colour = self._r8_units(name)
            loads = self._r8_loads(seq)
            self.assertTrue(loads, scene)
            if 'active:1,texenv:0x2101' in name:
                # a state change re-sends both blocks with two units (one load per state, three states)
                self.assertEqual(len(loads), 3, scene)
                states = [('0x2100', '0x2100'), ('0x2100', '0x2101'), ('0x1E01', '0x2101')]
            else:
                states = [(units[0]['env'], units[1]['env'])]
            admitted = True
            for k, (e0, e1) in enumerate(states):
                vend = dict(loads[k][:42])
                u0, u1 = dict(units[0], env=e0), dict(units[1], env=e1)
                on0, on1 = u0['on'], u1['on']
                c32 = '-bpp=32' in opts
                # the ICD's encoding: the binary32 product c x max rounded to nearest, ties to even (0.3 x 255 = 76.5
                # -> 76 in u01envcol_blend32; round 6's half-up rule gave 77)
                q = [round(struct.unpack('<f', struct.pack('<f', min(1, max(0, struct.unpack('<f', struct.pack('<f', v))[0])) *
                                                          (255 if c32 or i == 3 else 63 if i == 1 else 31)))[0])
                     for i, v in enumerate(colour[0])]
                enc0 = q[3] << 24 | q[0] << 16 | q[1] << 8 | q[2]
                if not on0 and on1:
                    # unit 1 alone: the ICD programs it as stage 0 (its texture, its coordinates, one U/V pair)
                    x = self._r8_texture(u1, [vend[0x2d50]], enc0)
                    n, mine = self._r8_blocks(lib, x, None)
                    self.assertEqual(mine, loads[k], scene)
                    fmt = next(it[1] for it in seq if it[0] == 'fmt')
                    draw = next(it for it in seq if it[0] == 'draw')
                    self.assertEqual(fmt & 0xfffff, 0x36c20, scene)
                    self.assertEqual([f32(draw[2][j]) for j in (4, 5, 10, 11, 16, 17)], [0.25, 0.5, 1.5, 0.75, 0.125, 2.5])
                    alone += 1
                    continue
                x0 = self._r8_texture(u0, [vend[0x2d50 + 4 * l] for l in range(12)], enc0)
                self.assertEqual(vend[0x2d08], enc0, scene)
                if not on1:
                    n, mine = self._r8_blocks(lib, x0, None)
                    self.assertEqual(mine, loads[k], scene)
                    alone += 1
                    continue
                offset = vend[0x2d38] >> 24
                x1 = self._r8_texture(u1, [vend[0x2d50 + 4 * (offset + l)] if offset + l < 12 else 0
                                           for l in range(12)])
                n, mine = self._r8_blocks(lib, x0, x1)
                f1, e1c = u1['ifmt'], e1
                if e1c == '0x2101' and f1 in ('0x1906', '0x1909', '0x190A', '0x8049'):
                    self.assertEqual(n, -22, scene)              # DECAL on A/L/LA/I: the ICD disables unit 1
                    self.assertEqual(vend[0x2d0c], 0x30000000, scene)
                    refused += 1
                    admitted = False
                    continue
                if f1 == '0x1906' and e1c in ('0x1E01', '0x0BE2'):
                    self.assertEqual(n, -22, scene)              # A8 REPLACE keeps the previous alpha; A8 BLEND
                    self.assertEqual(dict(loads[k])[0x2d14], 0x04008412 if e1c == '0x1E01' else 0x04d08212, scene)
                    refused += 1
                    admitted = False
                    continue
                self.assertEqual(n, 104, scene)
                self.assertEqual(mine, loads[k], scene)
                # unit 1's own GL_TEXTURE_ENV_COLOR is never programmed: 0x2d2c carries unit 0's colour for a BLEND
                self.assertEqual(dict(loads[k])[0x2d2c], enc0 if '0x0BE2' in (e0, e1) else 0, scene)
                blocks += 1
            if not (units[0]['on'] and units[1]['on'] and admitted):
                continue
            # the record's words: rebuild each draw from the vendor's own vertex values
            st, fmt, grid = {}, None, []
            draws = []
            for it in seq:
                if it[0] == 'reg':
                    st[it[1]] = it[2]
                elif it[0] == 'fmt':
                    fmt = it[1]
                elif it[0] == 'draw':
                    draws.append((dict(st), fmt, it))
            if not draws or not draws[0][1] & 0x300:
                continue
            for st, fmt, it in draws[:1]:
                en = st[0x2c04]
                self.assertEqual(en & 0x700, 0x700, scene)
                self.assertEqual(fmt & 0xf00, 0xf00, scene)
                self.assertEqual(it[1] & 0x10, 0x10, scene)
                z, fog = en >> 20 & 1, en >> 2 & 1
                t = Target(device=0x9910, width=64, height=64, pitch_pixels=(st[0x2c54] & 0xffff) // (4 if '-bpp=32' in opts else 2),
                           cpp=4 if '-bpp=32' in opts else 2, offset=st[0x2c50], framebuffer_bytes=8 << 20,
                           x1=st[0x2c84] >> 16, x2=st[0x2c84] & 0xfff, y1=st[0x2c80] >> 16 & 0xfff, y2=st[0x2c80] & 0xfff)
                if '-bpp=32' in opts:
                    t.pitch_pixels = (st[0x2c54] & 0xffff) // 4
                    if t.pitch_pixels < 64:
                        continue   # the harness's 32 bpp mode keeps a 16 bpp-sized pitch (see SCENES_R7)
                x0 = self._r8_texture(units[0], [st[0x2d50 + 4 * l] for l in range(12)], st[0x2d08])
                offset = st[0x2d38] >> 24
                x1 = self._r8_texture(units[1], [st[0x2d50 + 4 * (offset + l)] if offset + l < 12 else 0 for l in range(12)])
                s = XPState(z_test=z, z_write=en >> 19 & 1, z_function=st.get(0x2c28, 0) >> 29, texture=1, tex=x0,
                            texture1=1, tex1=x1)
                if z:
                    t.depth_offset, t.depth_cpp, t.depth_pitch_pixels = st[0x2c24], 2, (st[0x2c28] & 0xffff) // 2
                if fog:
                    s.fog, s.fog_colour, s.fog_start, s.fog_scale = 1, st[0x2c0c], st.get(0x2c10, 0), st.get(0x2c14, 0)
                if en >> 11 & 1:
                    s.line_stipple, s.stipple_reset = 1, it[1] >> 20 & 1
                    s.stipple_factor, s.stipple_pattern = st[0x2c8c] & 0xffff, st[0x2c8c] >> 16
                per = decode.xp_words_per_vertex(fmt)
                self.assertEqual(per, 2 + z + 1 + 1 + fog + 4, scene)
                prim = {0x20: 0, 0x10: 1, 0x00: 2}[fmt & 0xf0]
                strip = [d for d in draws if not d[2][1] & 0x8000]
                nv = (3, 2, 1)[prim] + len(strip)
                verts, tcs, fogs = (Vertex * 8)(), (TexCoord * 8)(), (ctypes.c_uint8 * 8)()
                flat = list(it[2]) + [w for d in strip for w in d[2][2]]
                for k in range(nv):
                    q = flat[k * per:(k + 1) * per]
                    verts[k].x, verts[k].y, verts[k].z = f32(q[0]), f32(q[1]), f32(q[2]) if z else 0
                    tcs[k].w, verts[k].argb = f32(q[2 + z]), q[3 + z]
                    if fog:
                        fogs[k] = q[4 + z] >> 24
                    tcs[k].u, tcs[k].v, tcs[k].u1, tcs[k].v1 = (f32(v) for v in q[4 + z + fog:8 + z + fog])
                words = (ctypes.c_uint32 * 1024)()
                if strip:
                    m = lib.gpuhist_trident_xp_tex_strip_words(ctypes.byref(t), ctypes.byref(s), verts, tcs,
                                                               fogs if fog else None, nv, int('mprim:6' in name), words, 1024)
                    expect = [fmt, it[1]] + list(it[2]) + [w for d in strip for w in [d[2][1]] + list(d[2][2])]
                elif 'ps:3' in name:
                    sz = 3
                    m = lib.gpuhist_trident_xp_point_grid_words(ctypes.byref(t), ctypes.byref(s), verts, tcs,
                                                                fogs if fog else None, sz, words, 1024)
                    expect = [w for d in draws[:9] for w in [d[1], d[2][1]] + list(d[2][2])]
                else:
                    m = lib.gpuhist_trident_xp_tex_prim_words(ctypes.byref(t), ctypes.byref(s), prim, verts, tcs,
                                                              fogs if fog else None, words, 1024)
                    expect = [fmt, it[1]] + list(it[2])
                self.assertGreater(m, 0, scene)
                self.assertEqual(list(words[m - len(expect):m]), expect, scene)
                head = {}
                for i in range(0, m - 1, 2):
                    if (words[i] & 0xffff000f) != 0x7f88000f:
                        break
                    head.setdefault(0x2000 + ((words[i] >> 4) & 0xfff) * 4, words[i + 1])
                self.assertEqual(head[0x2c04], en & ~1, scene)   # dither stays off
                records += 1
        self.assertGreaterEqual(blocks, 45)
        self.assertGreaterEqual(records, 12)
        # the level-slot sharing: every pair of square mipmap chains 1..256 and the non-mipmap full layouts
        slots = 0
        for scene in SCENES_R8_SLOTS:
            seq = [it for kind, head, items in caps[('tridicdf.dll', scene)] for it in items]
            units, _ = self._r8_units(scene)
            blk = self._r8_loads(seq)[0]
            vend = dict(blk[:42])
            offset = vend[0x2d38] >> 24
            x0 = self._r8_texture(units[0], [vend[0x2d50 + 4 * l] for l in range(12)], vend[0x2d08])
            x1 = self._r8_texture(units[1], [vend[0x2d50 + 4 * (offset + l)] if offset + l < 12 else 0 for l in range(12)])
            r = XPSlots()
            self.assertEqual(lib.gpuhist_trident_xp_unit_slots(ctypes.byref(x0), ctypes.byref(x1), ctypes.byref(r)), 0)
            self.assertEqual((r.offset, r.last0, r.last1), (offset, vend[0x2d30] >> 28, dict(blk)[0x2d34] >> 28), scene)
            n, mine = self._r8_blocks(lib, x0, x1)
            self.assertEqual(mine, blk, scene)
            slots += 1
        print('XP round 8 (GL_ARB_multitexture unit 1) vs vendor ICD: %d two-unit loads identical (formats, environments, '
              'filters, wraps, sizes, env colour, 16 and 32 bpp), %d records identical (triangles, strips, fans, lines, stippled/wide '
              'lines, points, the point grid; fog, Z), %d one-unit cases (unit 1 alone as stage 0, unit 1 '
              'disabled), %d refused as decided (DECAL on A/L/LA/I, A8 REPLACE/BLEND), %d slot-sharing pairs identical PASS'
              % (blocks, records, alone, refused, slots), flush=True)

    def test_round9_unit1_alone_match_vendor(self):
        """Round 9 (lead decision 3): unit 1 enabled alone. The Blade XP ICD programs it as the first stage: unit 0's
        blocks with unit 1's texture, environment and coordinates (one U/V pair). For every captured scene the builder,
        fed unit 1's GL state as stage 0 and the vendor's level bases, reproduces the 52-write load word for word, and
        the record words (format, draw, X Y [Z] W ARGB [fog] U V) for triangles, strips, fans, lines and points. Also
        settles the environment colour the ICD writes for unit 1 alone (0x2d08/0x2d2c): unit 1's own."""
        lib = self._lib()
        caps = self._capture_all()
        sys.path.insert(0, str(HARNESS))
        import decode
        loads_ok = records = own_colour = 0
        for scene in SCENES_R9_XP:
            name, _, opts = scene.partition('|')
            seq = [it for kind, head, items in caps[('tridicdf.dll', scene)] for it in items]
            units, colour = self._r8_units(name)
            self.assertFalse(units[0]['on'], scene)
            self.assertTrue(units[1]['on'], scene)
            c32 = '-bpp=32' in opts
            def enc(c):
                q = [round(struct.unpack('<f', struct.pack('<f', min(1, max(0, struct.unpack('<f', struct.pack('<f', v))[0])) *
                                                          (255 if c32 or i == 3 else 63 if i == 1 else 31)))[0])
                     for i, v in enumerate(c)]
                return q[3] << 24 | q[0] << 16 | q[1] << 8 | q[2]
            loads = self._r8_loads(seq)
            self.assertTrue(loads, scene)
            vend = dict(loads[0][:42])
            # the colour: unit 1's own where the two units' colours differ
            if colour[0] != colour[1]:
                self.assertEqual(vend[0x2d08], enc(colour[1]), scene)
                self.assertNotEqual(vend[0x2d08], enc(colour[0]), scene)
                own_colour += 1
            x = self._r8_texture(units[1], [vend[0x2d50 + 4 * l] for l in range(12)], enc(colour[1]))
            n, mine = self._r8_blocks(lib, x, None)
            if units[1]['env'] == '0x2101' and units[1]['ifmt'] not in ('0x1907', '0x1908'):
                self.assertEqual(n, -22, scene)   # DECAL on A/L/LA/I, as unit 0 (the glue leaves it to Mesa)
                continue
            self.assertEqual(n, 104, scene)
            self.assertEqual(mine, loads[0], scene)
            loads_ok += 1
            st, fmt, draws = {}, None, []
            for it in seq:
                if it[0] == 'reg':
                    st[it[1]] = it[2]
                elif it[0] == 'fmt':
                    fmt = it[1]
                elif it[0] == 'draw':
                    draws.append((dict(st), fmt, it))
            self.assertTrue(draws, scene)
            st, fmt, it = draws[0]
            en = st[0x2c04]
            self.assertEqual(en & 0x700, 0x500, scene)     # stage 0 only (bit 9, the second unit, stays clear)
            self.assertEqual(fmt & 0x300, 0, scene)        # one U/V pair
            self.assertEqual(it[1] & 0x10, 0, scene)
            if c32:
                continue   # the harness's 32 bpp mode keeps a 16 bpp-sized pitch (see SCENES_R7); the load is compared
            z, fog = en >> 20 & 1, en >> 2 & 1
            t = Target(device=0x9910, width=64, height=64, pitch_pixels=(st[0x2c54] & 0xffff) // 2, cpp=2,
                       offset=st[0x2c50], framebuffer_bytes=8 << 20,
                       x1=st[0x2c84] >> 16, x2=st[0x2c84] & 0xfff, y1=st[0x2c80] >> 16 & 0xfff, y2=st[0x2c80] & 0xfff)
            s = XPState(z_test=z, z_write=en >> 19 & 1, z_function=st.get(0x2c28, 0) >> 29, texture=1,
                        tex=self._r8_texture(units[1], [st[0x2d50 + 4 * l] for l in range(12)], st[0x2d08]))
            if z:
                t.depth_offset, t.depth_cpp, t.depth_pitch_pixels = st[0x2c24], 2, (st[0x2c28] & 0xffff) // 2
            if fog:
                s.fog, s.fog_colour, s.fog_start, s.fog_scale = 1, st[0x2c0c], st.get(0x2c10, 0), st.get(0x2c14, 0)
            per = decode.xp_words_per_vertex(fmt)
            self.assertEqual(per, 2 + z + 1 + 1 + fog + 2, scene)
            prim = {0x20: 0, 0x10: 1, 0x00: 2}[fmt & 0xf0]
            strip = [d for d in draws if not d[2][1] & 0x8000]
            nv = (3, 2, 1)[prim] + len(strip)
            verts, tcs, fogs = (Vertex * 8)(), (TexCoord * 8)(), (ctypes.c_uint8 * 8)()
            flat = list(it[2]) + [w for d in strip for w in d[2][2]]
            for k in range(nv):
                q = flat[k * per:(k + 1) * per]
                verts[k].x, verts[k].y, verts[k].z = f32(q[0]), f32(q[1]), f32(q[2]) if z else 0
                tcs[k].w, verts[k].argb = f32(q[2 + z]), q[3 + z]
                if fog:
                    fogs[k] = q[4 + z] >> 24
                tcs[k].u, tcs[k].v = f32(q[4 + z + fog]), f32(q[5 + z + fog])
            if 'mtri' in name:   # unit 1's coordinates (mtri gives unit 0 and unit 1 different ones)
                self.assertEqual([tcs[k].u for k in range(3)] + [tcs[k].v for k in range(3)],
                                 [0.25, 1.5, 0.125, 0.5, 0.75, 2.5], scene)
            words = (ctypes.c_uint32 * 1024)()
            if strip:
                m = lib.gpuhist_trident_xp_tex_strip_words(ctypes.byref(t), ctypes.byref(s), verts, tcs,
                                                           fogs if fog else None, nv, int('mprim:6' in name), words, 1024)
                expect = [fmt, it[1]] + list(it[2]) + [w for d in strip for w in [d[2][1]] + list(d[2][2])]
            else:
                m = lib.gpuhist_trident_xp_tex_prim_words(ctypes.byref(t), ctypes.byref(s), prim, verts, tcs,
                                                          fogs if fog else None, words, 1024)
                expect = [fmt, it[1]] + list(it[2])
            self.assertGreater(m, 0, scene)
            self.assertEqual(list(words[m - len(expect):m]), expect, scene)
            records += 1
        self.assertEqual(own_colour, 3)
        self.assertGreaterEqual(loads_ok, 15)
        self.assertGreaterEqual(records, 12)
        print('XP round 9 (unit 1 alone) vs vendor ICD: the first stage with unit 1\'s texture and coordinates; '
              '%d loads identical, %d records identical (triangles, strip, fan, lines, points; Z, fog), unit 1\'s own '
              'environment colour in %d scenes with differing colours PASS' % (loads_ok, records, own_colour), flush=True)

if __name__ == '__main__':
    unittest.main()
