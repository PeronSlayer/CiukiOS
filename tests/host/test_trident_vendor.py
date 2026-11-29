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
                                             'y1', 'x2', 'y2', 'depth_cpp', 'texture_offset', 'texture_bytes')]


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


class XPState(ctypes.Structure):
    _fields_ = [(n, ctypes.c_uint) for n in ('z_test', 'z_write', 'z_function', 'blend', 'src_factor',
                                             'dst_factor', 'alpha_test', 'alpha_function')] + \
               [('alpha_reference', ctypes.c_uint8), ('fog', ctypes.c_uint), ('fog_colour', ctypes.c_uint32),
                ('fog_start', ctypes.c_uint32), ('fog_scale', ctypes.c_uint32)]


class Pair(ctypes.Structure):
    _fields_ = [('reg', ctypes.c_uint32), ('value', ctypes.c_uint32), ('width', ctypes.c_uint32)]


def f32(w):
    return struct.unpack('<f', struct.pack('<I', w))[0]


class TridentVendorGrammar(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        (ROOT / 'build/host').mkdir(parents=True, exist_ok=True)
        cls.temp = tempfile.TemporaryDirectory(prefix='trident-vendor-', dir=ROOT / 'build/host')
        cls.out = Path(cls.temp.name)
        cls.captures = None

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
            for scene in SCENES:
                path = self.out / ('%s-%s.txt' % (icd[:8], scene))
                r = subprocess.run([str(harness), str(vendor), icd, str(path), scene + ',finish'],
                                   capture_output=True, text=True, timeout=120)
                self.assertEqual(r.returncode, 0, '%s %s: %s' % (icd, scene, r.stderr[-400:]))
                self.assertLess(path.stat().st_size, OUTPUT_CAP)
                caps[(icd, scene)] = decode.decode_file(path)   # refuses any unplaced word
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

    # --------------------------------------------------------------------- XP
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


if __name__ == '__main__':
    unittest.main()
