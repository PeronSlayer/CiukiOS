"""SiS 315/330 3D grammar evidence from SiS's own Windows OpenGL ICD (fx-sis315 round 3).

Runs sisgl.dll (A0400, 6.14.10.3652) from the owner's driver pack inside the CiukiOS capture harness
(tests/host/sis315_vendor/: CiukiOS-written i386 loader, Windows import stand-ins, a DirectDraw object
model and a stand-in for the display driver's private escape), regenerates the command-stream
captures into the ignored build/sis315-vendor/run, pins the facts that
docs/design/sis315-3d-commands.md cites for rounds 3 and 4, then runs the host test binary's diagnostic over
every capture: the CiukiOS verifier's coverage of the vendor streams and model renderings of the vendor
and CiukiOS streams for the same state (printed, not gates; the gates are tests/host/test_sis315.py).

The driver pack is owner-supplied (third_party/, ignored by git, never committed or redistributed);
the test skips when it is absent or when no i386 toolchain is installed. Legal basis: Directive
2009/24/EC art. 6, Italian L. 633/1941 art. 64-quater (docs/design/gpu-historical-ports.md, Round 18).
Bounded: one harness run at a time, 120 s each, the harness caps its log at 4 MiB, captures are
files (never accumulated in memory beyond one file), and the diagnostic prints at most 120 lines."""
from pathlib import Path
import hashlib
import math
import os
import re
import shutil
import struct
import subprocess
import sys
import unittest

sys.dont_write_bytecode = True
ROOT = Path(__file__).resolve().parents[2]
HARNESS = ROOT / 'tests/host/sis315_vendor'
OUT = ROOT / 'build/sis315-vendor'
RUN = OUT / 'run'
PACK_NAME = 'Ultimate Windows Driver Pack (for vista,xp,98,95,me,2000,2003)'
ICD = ('Driver/D/A0400/sisgl.dll', '2480ce94628389c6a484e81dd025b5f87326e5e07ef6eb7ac0a21be55b32fe15')
CHIPS = {'7': 0x400, '16': 0x800}       # SIS_CHIPVER -> ICD class (spec Section 2)
SCENES = ['tri', 'clip', 'cull', 'envc', 'filters', 'fog2', 'formats', 'mip', 'mtenv', 'multitex', 'mv',
          'narrow', 'texenv', 'wrap']
PF_SCENES = [('depthclr', '2'), ('depthclr', '6'), ('depthclr', '10'), ('stencil', '6'),
             ('zslayout', '6'), ('zslayout', '10'), ('zstrigger', '6'),
             # round 5: tests/host/sis315_vendor/zs_orders.inc
             ('zso_ds', '6'), ('zso_sd', '6'), ('zso_mask', '6'), ('zso_nodraw', '6'), ('zso_clr', '6'),
             ('zso_clr0', '6'), ('zso_clrmask', '6'), ('zso_trig', '6'), ('zsel', '6'), ('zstop', '6'),
             # round 6: zs_orders.inc (zpop, zpx*) and the vendor-only zgpa/zpxdepth (sisload_scene.inc)
             ('zpop', '6'), ('zpx', '6'), ('zpx_draw', '6'), ('zpx_copy', '6'), ('zpx_bitmap', '6'), ('zgpa', '6'),
             ('zpxdepth', '6')]
PITCH_ALIGN = ('4', '8')     # round 4: DirectDraw pitch alignments the harness hands the ICD
ZREAD = [('2', '16'), ('6', '32'), ('10', '32')]
TAG_MARK, TAG_CMDS = 0x4D41524B, 0x434D4453


def pack_dir():
    env = os.environ.get('SIS315_DRIVER_PACK')
    candidates = [Path(env)] if env else []
    candidates.append(ROOT / 'third_party' / PACK_NAME)
    try:
        common = subprocess.check_output(['git', '-C', str(ROOT), 'rev-parse', '--git-common-dir'], text=True).strip()
        candidates.append((ROOT / common).resolve().parent / 'third_party' / PACK_NAME)
    except (OSError, subprocess.CalledProcessError):
        pass
    for c in candidates:
        if (c / ICD[0]).is_file():
            return c
    return None


def records(path):
    data = path.read_bytes()
    i = 0
    while i + 8 <= len(data):
        tag, n = struct.unpack_from('<II', data, i)
        i += 8
        yield tag, list(struct.unpack_from('<%dI' % n, data, i))
        i += 4 * n


def marks(path):
    """mark name -> list of (register, value) writes of its 3D register records (type 0 records)."""
    out, current = {}, None
    for tag, words in records(path):
        if tag == TAG_MARK:
            current = struct.pack('<%dI' % len(words), *words).split(b'\0')[0].decode()
            out[current] = []
        elif tag == TAG_CMDS and current is not None:
            i = 0
            while i + 1 < len(words):
                h = words[i]
                if h == 0x168F0000:
                    i += 1
                elif (h & 0x1FF00000) == 0x16800000 and h >> 30 == 0:
                    out[current].append((h & 0xFFFF, words[i + 1]))
                    i += 2
                elif h >> 30 == 2:
                    out[current].append(('packet', words[i + 1] & 0xFFFFF))
                    i += 2 + (words[i + 1] & 0xFFFFF)
                else:
                    i += 1
    return out


def zs_summary(path):
    """Round 5: mark -> (packets, state, clear, bit11), parsed exactly as sis315_mesa_test.c parses
    the CiukiOS streams (tests/host/sis315_vendor/zs_orders.inc): packets counts the 2D and 3D
    packets; state is the last 0x8B0C written before the mark's first 3D packet or 3D clear block
    (0x8B00 = 0x00500000), ZS_NONE without either; clear is the 0x8B0C the first 3D clear block
    writes itself, ZS_NONE when it writes none, ZS_NOCLEAR without a 3D clear; bit11 is 0x8B04 bit 11
    in that block."""
    out, current = {}, None
    for tag, words in records(path):
        if tag == TAG_MARK:
            current = struct.pack('<%dI' % len(words), *words).split(b'\0')[0].decode()
            out[current] = {'packets': 0, 'state': 'ZS_NONE', 'clear': 'ZS_NOCLEAR', 'bit11': 0, 'last': None,
                            'inclear': False, 'stated': False}
        elif tag == TAG_CMDS and current is not None:
            m, i = out[current], 0
            while i < len(words):
                h = words[i]
                if h == 0x168F0000 or i + 1 >= len(words):
                    i += 1
                elif (h & 0x1FF00000) == 0x16800000 and h >> 30 == 0:
                    reg, val = h & 0xFFFF, words[i + 1]
                    if reg == 0x8B0C:
                        if m['inclear'] and m['clear'] == 'ZS_NONE':
                            m['clear'] = '0x%08xu' % val
                        elif not m['inclear']:
                            m['last'] = val
                    elif reg == 0x8B00 and val == 0x00500000 and m['clear'] == 'ZS_NOCLEAR':
                        if not m['stated'] and m['last'] is not None:
                            m['state'], m['stated'] = '0x%08xu' % m['last'], True
                        m['inclear'], m['clear'] = True, 'ZS_NONE'
                    elif reg == 0x8B04 and m['inclear']:
                        m['bit11'] = val >> 11 & 1
                    i += 2
                elif h >> 30 == 2:
                    m['packets'] += 1
                    if (h & 0xFFFF0000) == 0xB68A0000 and not m['stated'] and m['last'] is not None:
                        m['state'], m['stated'] = '0x%08xu' % m['last'], True
                    m['inclear'] = False
                    i += 2 + (words[i + 1] & 0xFFFFF)
                else:
                    i += 1
    return {k: (v['packets'], v['state'], v['clear'], v['bit11']) for k, v in out.items()}


def zs_table():
    """The expectation rows of tests/host/sis315_vendor/zs_orders.inc."""
    text = (HARNESS / 'zs_orders.inc').read_text()
    rows = re.findall(r'\{"(\w+)", "(\w+)", (\d+), (\w+), (\w+), (\d), (\w+)\}', text)
    return [(sc, mk, (int(p), st, cl, int(b)), fl) for sc, mk, p, st, cl, b, fl in rows]


def pix_table():
    """Round 6: the stored-value rows of tests/host/sis315_vendor/zs_orders.inc (zs_pix_expect)."""
    text = (HARNESS / 'zs_orders.inc').read_text()
    return [(sc, tag, int(i), int(v, 16)) for sc, tag, i, v in
            re.findall(r'\{"(\w+)", "(\w+)", (\d), 0x([0-9a-f]{8})u\}', text)]


def pix_log(path):
    """(scene, tag, i) -> value of the harness's ZSPIX lines."""
    out = {}
    for line in path.read_text(errors='replace').splitlines():
        if line.startswith('ZSPIX '):
            _, sc, tag, i, v = line.split()
            out[(sc, tag, int(i))] = int(v, 16)
    return out


def last(writes, reg):
    values = [v for r, v in writes if r == reg]
    return values[-1] if values else None


def f32(x):
    return struct.unpack('<I', struct.pack('<f', x))[0]


class SiS315Vendor(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        pack = pack_dir()
        if pack is None:
            raise unittest.SkipTest('owner driver pack not present')
        if shutil.which('gcc') is None:
            raise unittest.SkipTest('no gcc for the i386 harness')
        icd = pack / ICD[0]
        if hashlib.sha256(icd.read_bytes()).hexdigest() != ICD[1]:
            raise AssertionError('sisgl.dll differs from the pinned A0400 build')
        OUT.mkdir(parents=True, exist_ok=True)
        if RUN.is_dir():
            shutil.rmtree(RUN)     # stale captures of an earlier harness never mix with these
        RUN.mkdir()
        shutil.copyfile(icd, OUT / 'sisgl.dll')
        build = subprocess.run(['nice', '-n', '19', 'gcc', '-m32', '-O1', '-g', '-mstackrealign', '-o', str(OUT / 'sisload'),
                                str(HARNESS / 'sisload.c'), str(HARNESS / 'sisload_asm.S'), '-lm'],
                               capture_output=True, text=True, timeout=600)
        if build.returncode:
            raise unittest.SkipTest('i386 harness does not build here: ' + build.stderr[-400:])
        cls.failures = []
        for chip in CHIPS:
            for scene in SCENES:
                cls.run_scene(scene, chip, scene + '.' + chip, {})
            for scene, pf in PF_SCENES:
                cls.run_scene(scene, chip, f'{scene}.{chip}.pf{pf}', {'SIS_PF': pf})
        for pf, zbpp in ZREAD:
            cls.run_scene('zread', '7', f'zread.7.pf{pf}', {'SIS_PF': pf, 'SIS_ZBPP': zbpp})
        for align in PITCH_ALIGN:
            cls.run_scene('narrow', '7', f'narrow.7.al{align}', {'SIS_PITCHALIGN': align})

    @classmethod
    def run_scene(cls, scene, chip, name, extra):
        env = dict(os.environ, SIS_CHIPVER=chip, SIS_LOG=str(RUN / ('log.' + name)), SIS_CAP=str(RUN / ('cap.' + name)),
                   **extra)
        if scene in ('formats', 'narrow'):
            (RUN / 'tex').mkdir(exist_ok=True)
            env['SIS_TEXDIR'] = str(RUN / 'tex')
        with open(RUN / ('err.' + name), 'wb') as err:
            try:
                r = subprocess.run(['nice', '-n', '19', str(OUT / 'sisload'), str(OUT / 'sisgl.dll'), scene], cwd=RUN,
                                   env=env, stdout=err, stderr=subprocess.STDOUT, timeout=120)
                if r.returncode:
                    cls.failures.append((name, r.returncode))
            except subprocess.TimeoutExpired:
                cls.failures.append((name, 'timeout'))

    def capture(self, name):
        path = RUN / ('cap.' + name)
        self.assertTrue(path.is_file() and path.stat().st_size > 0, name)
        return marks(path)

    def test_harness_runs(self):
        self.assertEqual(self.failures, [])

    def test_formats(self):
        """Spec 6.4: the chip format the ICD chooses per GL internal format; the class's stage word."""
        expect = {'x_rgba4': 0x63, 'x_rgb5': 0x60, 'x_r3g3b2': 0x60, 'x_rgb_565': 0x60, 'x_rgb8': 0x74, 'x_l8': 0x74,
                  'x_3': 0x74, 'x_1': 0x74, 'x_l4': 0x74, 'x_rgba8': 0x73, 'x_rgb5a1': 0x73, 'x_a8': 0x73, 'x_i8': 0x73,
                  'x_l8a8': 0x73, 'x_bgra': 0x73, 'x_rgba_4444': 0x73, 'x_rgba_5551': 0x73, 'x_rgba2': 0x73}
        for chip, cls in CHIPS.items():
            m = self.capture('formats.' + chip)
            for name, fmt in expect.items():
                word = last(m[name], 0x8BA0)
                self.assertEqual((word >> 24, word & 0xFFFF), (fmt, 4 if cls == 0x400 else 1), (chip, name))
                self.assertEqual(last(m[name], 0x8BB4), 0xFFFFFFFF, (chip, name))   # first draw after upload

    def test_wrap_and_invalidate(self):
        """Spec 6.4: wrap fields; GL_CLAMP is sent as clamp to edge; 0x8BB4 only on the first draw."""
        codes = {'rep': (0x01, 0x02), 'clamp': (0x10, 0x20), 'edge': (0x10, 0x20), 'mirror': (0x04, 0x08),
                 'border': (0x44, 0x88)}
        for chip in CHIPS:
            m = self.capture('wrap.' + chip)
            for s, (cs, _) in codes.items():
                for t, (_, ct) in codes.items():
                    self.assertEqual(last(m[f'w_{s}_{t}'], 0x8BA0) >> 16 & 0xFF, cs | ct, (chip, s, t))
            e = self.capture('envc.' + chip)
            self.assertEqual(last(e['c_zero'], 0x8BB4), 0xFFFFFFFF)
            self.assertEqual(last(e['c_red'], 0x8BB4), 0)

    def test_fog(self):
        """Spec 6.6: 0x9A00 mode, linear end and 1/(end - start), -density (squared) * log2(e), 0x8B3C."""
        log2e = 1 / math.log(2)
        for chip in CHIPS:
            m = self.capture('fog2.' + chip)
            self.assertEqual(last(m['f_linear'], 0x9A00), 0x000E4000)
            self.assertEqual(last(m['f_linear'], 0x9A54), f32(6.0))
            self.assertEqual(last(m['f_linear'], 0x9A58), f32(0.25))
            self.assertEqual(last(m['f_exp'], 0x9A00), 0x00064000)
            self.assertEqual(last(m['f_exp'], 0x9A5C), f32(-0.25 * log2e))
            self.assertEqual(last(m['f_exp2'], 0x9A00), 0x000A4000)
            self.assertEqual(last(m['f_exp2'], 0x9A5C), f32(-0.0625 * log2e))
            self.assertEqual(last(m['f_linear'], 0x8B00) & 0x8, 0x8)
            self.assertEqual(last(m['f_linear'], 0x8B3C) >> 24, 0x04)

    def test_cull(self):
        """Spec 4 / 6.1: enable bit 11, 0x9404 bit 3 cleared, 0x8AE8 bit 31 selects the culled
        orientation; GL_FRONT_AND_BACK sends no vertex packet."""
        for chip in CHIPS:
            m = self.capture('cull.' + chip)
            for name, bit in (('c_back', 0), ('c_front', 1), ('c_cw_back', 1), ('c_cw_front', 0)):
                self.assertEqual(last(m[name], 0x8AE8) >> 31, bit, (chip, name))
                self.assertTrue(last(m[name], 0x8B00) & 0x800)
                self.assertEqual(last(m[name], 0x9404) & 0x8, 0)
            self.assertFalse(any(r == 'packet' for r, _ in m['c_both']))
            self.assertEqual(last(m['c_off'], 0x8B00) & 0x800, 0)

    def test_stencil_and_depth_layouts(self):
        """Spec 6.2 / 7.2: stencil words, the 3D clear, 32-bit depth modes, the Z32 read-back."""
        for chip, cls in CHIPS.items():
            m = self.capture(f'stencil.{chip}.pf6')
            self.assertEqual(last(m['s_refmask'], 0x8B50), 0x02005A3C)
            self.assertEqual(last(m['s_op_idi'], 0x8B54), 0xFF345000)
            self.assertEqual(last(m['s_op_wrap'], 0x8B54), 0xFF670000)
            self.assertEqual(last(m['s_wmask'], 0x8B54) >> 24, 0x0F)
            self.assertEqual(last(m['s_clear_zs'], 0x8B50), 0x0700A5FF)
            self.assertEqual(last(m['s_clear_zs'], 0x8B54), 0x00222000)
            self.assertIn((0x8ADC, 0x48), m['s_clear_zs'])
            self.assertEqual(last(m['s_clear_mask'], 0x8B0C), 0x0F000000)
            self.assertEqual(last(m['s_refmask'], 0x8B08) >> 20, 0xF0B if cls == 0x400 else 0xF1F)
            z = self.capture(f'depthclr.{chip}.pf10')
            self.assertEqual(last(z['d_clear1'], 0x8B08) >> 20, 0xF08 if cls == 0x400 else 0xF18)
        log = (RUN / 'log.zread.7.pf10').read_text(errors='replace')
        for word, value in ((0x02000000, 0x3F800000), (0x01F80000, 0x3F000000), (0x01F00000, 0x3E800000),
                            (0x01FC0000, 0x3F400000)):
            self.assertIn('ZREAD word=%08x depth=' % word, log)
            line = next(line for line in log.splitlines() if line.startswith('ZREAD word=%08x' % word))
            self.assertIn('(%08x)' % value, line)
            # The CiukiOS decode (sis315_depth32_decode): ((word & 0x03FFFFFF) + 0x01F80000) << 4.
            self.assertEqual(((word & 0x03FFFFFF) + 0x01F80000) << 4 & 0xFFFFFFFF, value)

    def test_depth_layout_switch(self):
        """Round 4, spec 6.2: the 24/8 surface stays in the 32-bit layout until the context's first
        stencil use (glEnable(GL_STENCIL_TEST) or glClearStencil(non-zero)); then the ICD shifts every
        depth word right by two (sisgl.dll 0x69077BB4) and keeps the stencil layout. A stencil clear to
        0 before the switch emits nothing; formats without stencil never switch."""
        for chip, cls in CHIPS.items():
            z32, zs = (0xF08, 0xF0B) if cls == 0x400 else (0xF18, 0xF1F)
            m = self.capture(f'zslayout.{chip}.pf6')
            for name in ('l_depth', 'l_zclear0'):
                self.assertEqual(last(m[name], 0x8B08) >> 20, z32, (chip, name))
            self.assertNotIn((0x8B00, 0x00500000), m['l_zclear0'])     # the 2D fill, not the 3D clear
            for name in ('l_sten_on', 'l_sten_off', 'l_zclear1', 'l_after_z1', 'l_sclear', 'l_after_s',
                         'l_zclear2', 'l_after_z2', 'l_nodepth', 'l_sten_on2'):
                self.assertEqual(last(m[name], 0x8B08) >> 20, zs, (chip, name))
            self.assertIn((0x8B00, 0x00500000), m['l_zclear1'])         # the 3D clear after the switch
            self.assertEqual(last(m['l_zclear1'], 0x8B0C), 0x00FFFFFF)
            words = {}
            for line in (RUN / f'log.zslayout.{chip}.pf6').read_text(errors='replace').splitlines():
                if line.startswith('ZSWORD '):
                    _, when, i, a, b = line.split()
                    words[(when, int(i))] = (int(a, 16), int(b, 16))
            for i in range(4):
                before, switched, again = words[('before', i)], words[('switched', i)], words[('again', i)]
                self.assertEqual(switched, (before[0] >> 2, before[1] >> 2), (chip, i))
                self.assertEqual(again, switched, (chip, i))                 # once only
            n = self.capture(f'zslayout.{chip}.pf10')
            self.assertTrue(all(last(w, 0x8B08) is None or last(w, 0x8B08) >> 20 == z32 for w in n.values()))
            t = self.capture(f'zstrigger.{chip}.pf6')
            self.assertFalse(any(r == 'packet' for r, _ in t['t_cs0']))
            self.assertEqual(last(t['t_tri0'], 0x8B08) >> 20, z32)
            self.assertEqual(last(t['t_cs5'], 0x8B08) >> 20, zs)

    def test_zs_call_orders(self):
        """Round 5, spec 6.2/7.2: the 0x8B0C word sisgl.dll sends depends on the GL call order (its
        per-context shadow, 0x69017DC3/0x690778D0/0x69070E74). Every row of zs_orders.inc's table,
        which sis315_mesa_test.c also checks against the CiukiOS renderer, against both classes."""
        rows = zs_table()
        self.assertEqual(len(rows), 89)
        for chip in CHIPS:
            for scene in sorted({r[0] for r in rows}):
                got = zs_summary(RUN / f'cap.{scene}.{chip}.pf6')
                for sc, mk, expect, _ in rows:
                    if sc == scene:
                        self.assertEqual(got[mk], expect, (chip, scene, mk))

    def test_stencil_clear_zero_and_select_mode(self):
        """Round 5, spec 6.2: a stencil clear before the switch emits nothing and leaves the words; the
        switch then shifts them right by two, so bits 26-31 (zero after any 32-bit depth write or fill)
        become the stencil, and planted non-zero top bits stay as stencil 0x3F (zstop). Calls made
        in GL_SELECT never switch: later stencil clears emit nothing and the stencil draw goes out in
        the 32-bit layout (zsel)."""
        for chip, cls in CHIPS.items():
            words = {}
            for line in (RUN / f'log.zstop.{chip}.pf6').read_text(errors='replace').splitlines():
                if line.startswith('ZSWORD '):
                    _, when, i, a, b = line.split()
                    words[(when, int(i))] = (int(a, 16), int(b, 16))
            for i in range(4):
                before = words[('before', i)]
                self.assertEqual(words[('cleared', i)], before, (chip, i))
                self.assertEqual(words[('switched', i)], (before[0] >> 2, before[1] >> 2), (chip, i))
                self.assertEqual(words[('switched', i)][0] >> 24, 0)
                self.assertEqual(words[('switched', i)][1] >> 24, 0x3F)
            z32 = 0xF08 if cls == 0x400 else 0xF18
            m = self.capture(f'zsel.{chip}.pf6')
            for name in ('q_depth', 'q_zsclear', 'q_sdraw'):
                self.assertEqual(last(m[name], 0x8B08) >> 20, z32, (chip, name))
            self.assertTrue(last(m['q_sdraw'], 0x8B00) & 0x400000)
            for name in ('q_sclear', 'q_sclear2'):
                self.assertFalse(any(r == 'packet' for r, _ in m[name]), (chip, name))

    def test_select_mode_pop_attrib(self):
        """Round 6, spec 6.2: glPopAttrib restoring a stencil test first enabled in GL_SELECT does
        not switch the layout (pushed with GL_ENABLE_BIT or GL_STENCIL_BUFFER_BIT); the stencil draws
        go out in the 32-bit layout with the stencil-test bit, as zsel/q_sdraw; a non-zero
        glClearStencil in GL_RENDER then switches (zpop)."""
        for chip, cls in CHIPS.items():
            z32, zs = (0xF08, 0xF0B) if cls == 0x400 else (0xF18, 0xF1F)
            m = self.capture(f'zpop.{chip}.pf6')
            for name in ('r_sel', 'r_pop', 'r_pop2'):
                self.assertEqual(last(m[name], 0x8B08) >> 20, z32, (chip, name))
                self.assertTrue(last(m[name], 0x8B00) & 0x400000, (chip, name))
            self.assertFalse(last(m['r_off'], 0x8B00) & 0x400000)
            for name in ('r_sclear', 'r_after'):
                self.assertEqual(last(m[name], 0x8B08) >> 20, zs, (chip, name))

    def test_pixel_operations(self):
        """Round 6, spec 6.2: sisgl.dll's glDrawPixels/glCopyPixels run on the CPU (no command) and
        store stencil in bits 31:24 in both layouts, under the write mask and without the stencil
        test for GL_STENCIL_INDEX, with the stencil operation for colour; glReadPixels returns that
        byte (zpx, the zs_pix_expect rows the Mesa test also checks). They validate the 0x8B0C
        shadow, glBitmap draws with the 3D engine and leaves the derive pending (zpx_draw/copy/
        bitmap rows of test_zs_call_orders). The separate-stencil entry points are not exported
        (zgpa). zpxdepth pins the CPU path's depth writes (the report's decision item): the whole
        word written as a 32-bit unsigned depth (raster z 0 -> 0x80000000, 0.5 -> 0xC0000000) in
        both layouts, then the stencil operation on bits 31:24; nothing written in the 32-bit layout
        with the default unpack alignment of 4."""
        rows = pix_table()
        self.assertEqual(len(rows), 28)
        depth = {'rgba32a4': 0x5C123456, 'rgba32': 0x80000000, 'rgba': 0x80000000, 'rgba_z': 0xC0000000,
                 'rgba_s': 0x8A000000}
        for chip in CHIPS:
            got = pix_log(RUN / f'log.zpx.{chip}.pf6')
            for sc, tag, i, value in rows:
                self.assertEqual(got[(sc, tag, i)], value, (chip, sc, tag, i))
            self.assertFalse(any(r == 'packet' for name in ('v_draw32', 'v_copy32', 'v_rgba', 'v_draw', 'v_copy')
                                 for r, _ in self.capture(f'zpx.{chip}.pf6')[name]))
            got = pix_log(RUN / f'log.zpxdepth.{chip}.pf6')
            for tag, value in depth.items():
                for i in range(4):
                    self.assertEqual(got[('zpxdepth', tag, i)], value, (chip, tag, i))
            b = self.capture(f'zpx_bitmap.{chip}.pf6')['w_op']
            self.assertIn((0x8AE8, 0x300000A8 if CHIPS[chip] == 0x400 else 0x30000428), b)
            log = (RUN / f'log.zgpa.{chip}.pf6').read_text(errors='replace')
            for name in ('glStencilFuncSeparate', 'glStencilOpSeparate', 'glStencilMaskSeparate',
                         'glStencilFuncSeparateATI', 'glStencilOpSeparateATI', 'glActiveStencilFaceEXT'):
                self.assertIn(f'GPA {name} null', log)
            self.assertIn('GPA glBlendColorEXT found', log)

    def test_texture_pitch_from_directdraw(self):
        """Round 4, spec 6.4: sisgl.dll programs log2 of the pitch DirectDraw returns, with no minimum
        of its own (4-byte and 8-byte pitches accepted); the vendor's 16-byte minimum is the display
        driver's (sisgrv.dll DdCreateSurface, cited in the specification)."""
        expect = {'4': {'n_rgba_1x1': 2, 'n_rgba_2x2': 3, 'n_rgba_4x4': 4, 'n_565_8x8': 4, 'n_rgba_1x16': 2},
                  '8': {'n_rgba_1x1': 3, 'n_rgba_2x2': 3, 'n_rgba_4x4': 4, 'n_565_8x8': 4, 'n_rgba_1x16': 3}}
        for align, marks_ in expect.items():
            m = self.capture(f'narrow.7.al{align}')
            for name, log2 in marks_.items():
                self.assertEqual(last(m[name], 0x8BE8) >> 16, log2 << 9 | 1, (align, name))

    def test_clip_sent_unclipped(self):
        """Spec 5 / E11: the ICD sends primitives crossing the near plane as they are (one packet)."""
        for chip in CHIPS:
            m = self.capture('clip.' + chip)
            packets = [n for r, n in m['k_near'] if r == 'packet']
            self.assertEqual(packets, [12])

    def test_diagnostic(self):
        """The host binary's vendor diagnostic over every capture (printed, not a gate)."""
        out = OUT / 'diag'
        out.mkdir(exist_ok=True)
        sis = ROOT / 'src/kernel/drivers/video/sis'
        binary = out / 'sis315'
        subprocess.run(['nice', '-n', '19', 'clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                        '-I', str(ROOT / 'src/kernel/include'), '-I', str(ROOT / 'sdk/mesa-historical'),
                        '-I', str(ROOT / 'tests/host'), str(ROOT / 'tests/host/sis315_test.c'),
                        str(ROOT / 'tests/host/sis315_model.c'), str(ROOT / 'sdk/mesa-historical/sis315_emit.c'),
                        str(sis / 'sis315_3d_verify.c'), str(sis / 'sis315_3d_exec.c'), str(sis / 'sis315_3d_owner.c'),
                        '-lm', '-o', str(binary)], check=True, timeout=600)
        log = out / 'diagnostic.txt'
        with open(log, 'wb') as f:
            subprocess.run(['nice', '-n', '19', str(binary)], check=True, timeout=900, stdout=f, stderr=subprocess.STDOUT,
                           env=dict(os.environ, SIS315_CAPTURE_DIR=str(RUN)))
        text = log.read_text()[-200000:]
        lines = [line for line in text.splitlines() if 'vendor' in line]
        print('\n'.join(lines[:120]), flush=True)
        self.assertIn('sis315: all host checks PASS', text)
        self.assertTrue(any('vendor coverage' in line for line in lines))
        self.assertTrue(any('vendor pixels' in line for line in lines))


if __name__ == '__main__':
    unittest.main()
