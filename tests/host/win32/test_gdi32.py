"""Production scalar GDI, independent reference pixels, pinned frames and ABI."""
# SPDX-License-Identifier: LGPL-2.1-or-later
import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys
import unittest

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT))
from sdk.freetype import build as freetype
from scripts.win32 import gdi32, census

HERE = Path(__file__).with_name('gdi32')
PIN = HERE/'frames/manifest.json'
FONT = ROOT/'assets/fonts/liberation/LiberationSans-Regular.ttf'

def single_value(bits):
    """Exact rational value of a finite IEEE binary32."""
    from fractions import Fraction
    exponent, fraction = (bits >> 23) & 255, bits & 0x7fffff
    value = Fraction(fraction, 1 << 23) * Fraction(2) ** -126 if not exponent else \
        (1 + Fraction(fraction, 1 << 23)) * Fraction(2) ** (exponent - 127)
    return -value if bits >> 31 else value

def round_single(value, negative_zero=False):
    """Bits of VALUE rounded once to binary32, nearest-even (fx-gap61 w32r4)."""
    from fractions import Fraction
    sign = 0x80000000 if value < 0 or (value == 0 and negative_zero) else 0
    v = abs(value)
    if not v:
        return sign
    e = v.numerator.bit_length() - v.denominator.bit_length()
    while Fraction(2) ** e > v:
        e -= 1
    while Fraction(2) ** (e + 1) <= v:
        e += 1
    e = max(e, -126)
    q = v / Fraction(2) ** (e - 23)
    n = q.numerator // q.denominator
    r = q - n
    if r > Fraction(1, 2) or (r == Fraction(1, 2) and n & 1):
        n += 1
    if n >> 24:
        n >>= 1
        e += 1
    if e > 127:
        return sign | 0x7f800000
    if n < (1 << 23):
        return sign | n
    return sign | ((e + 127) << 23) | (n - (1 << 23))

def digest(data):
    return hashlib.sha256(data).hexdigest()

def authored(x, y):
    return (((x*37+y*19)&255)<<16)|(((x*13+y*43)&255)<<8)|((x*61+y*7)&255)

def expand565(v):
    r, g, b = (v>>11)&31, (v>>5)&63, v&31
    return (((r<<3)|(r>>2))<<16)|(((g<<2)|(g>>4))<<8)|((b<<3)|(b>>2))

def encode565(rgb):
    return ((rgb>>8)&0xf800)|((rgb>>5)&0x7e0)|((rgb>>3)&31)

def frame_oracle(name, m):
    width, height, bpp, pitch = (m[k] for k in ('width', 'height', 'bpp', 'pitch'))
    result = bytearray([0xa5])*m['size']
    def put(x, y, c):
        at = y*pitch+x*(bpp//8)
        if bpp == 16:
            result[at:at+2] = encode565(c).to_bytes(2, 'little')
        else:
            result[at:at+3] = c.to_bytes(3, 'little')
    if name.startswith(('rop-', 'rop16-')):
        rop = int(name.split('-')[1])
        for y in range(height):
            for x in range(width):
                p, s, d = authored((x+3)%8+2, (y-2)%8+5), authored(x,y), authored(x+7,y+9)
                if bpp==16:
                    p,s,d=map(encode565,(p,s,d))
                out = 0
                for bit in range(16 if bpp==16 else 24):
                    index = (((p>>bit)&1)<<2)|(((s>>bit)&1)<<1)|((d>>bit)&1)
                    out |= ((rop>>index)&1)<<bit
                if bpp==16:
                    at=y*pitch+x*2
                    result[at:at+2]=out.to_bytes(2,'little')
                else:
                    put(x, y, out)
    elif name.startswith(('format-', 'format555-')):
        depth = int(name.split('-')[1])
        for y in range(height):
            for x in range(width):
                if depth <= 8:
                    index = (x*7+y*11)%(1<<depth)
                    c = (0xffffff if index else 0) if depth == 1 else ((index*53&255)<<16)|((index*97&255)<<8)|(index*193&255)
                else:
                    c = authored(x, y)
                    if depth == 16:
                        if name.startswith('format555-'):
                            r,g,b=(c>>19)&31,(c>>11)&31,(c>>3)&31
                            c=(((r<<3)|(r>>2))<<16)|(((g<<3)|(g>>2))<<8)|((b<<3)|(b>>2))
                        else:
                            c = expand565(encode565(c))
                put(x, y, c)
    elif name.startswith('stretch-'):
        mode = int(name.split('-')[1])
        for y in range(height):
            for x in range(width):
                x0, y0 = x*17//width, y*11//height
                x1 = ((x+1)*17+width-1)//width if mode == 4 or (mode != 3 and 17>width) else x0+1
                y1 = ((y+1)*11+height-1)//height if mode == 4 or (mode != 3 and 11>height) else y0+1
                c = 0xffffff if mode == 1 else 0
                totals, total = [0,0,0], 0
                for yy in range(y0,y1):
                    for xx in range(x0,x1):
                        sample = authored(xx, yy)
                        if mode == 1:
                            c &= sample
                        elif mode == 2:
                            c |= sample
                        elif mode == 3:
                            c = sample
                        else:
                            weight = (min((x+1)*17,(xx+1)*width)-max(x*17,xx*width))*(min((y+1)*11,(yy+1)*height)-max(y*11,yy*height))
                            for k in range(3):
                                totals[k] += ((sample>>(k*8))&255)*weight
                            total += weight
                if mode == 4:
                    c = sum(((totals[k]+total//2)//total)<<(k*8) for k in range(3))
                put(x,y,c)
    elif name.startswith('region-'):
        mode = int(name.split('-')[1])
        for y in range(height):
            for x in range(width):
                # Doubled pixel centres; independent rational ellipse test.
                a = 1 <= x < 22 and 1 <= y < 21 and ((2*x+1-23)**2*65536//(21**2)+(2*y+1-22)**2*65536//(20**2) <= 65536)
                b = 10 <= x < 30 and 3 <= y < 17
                inside = (a and b, a or b, a != b, a and not b, a)[mode-1]
                if inside:
                    put(x,y,0xffffff)
    elif name.startswith('palette-'):
        colors=[0x010203,0x010203,0xff0000,0x040506]
        if name=='palette-animate':
            colors[0]=0xc86432
        for y in range(height):
            for x in range(width):
                put(x,y,colors[(y*width+x)%4])
    else:
        return None
    return bytes(result)

class Gdi32Tests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.out = ROOT/'build/host/win32/gdi32'
        cls.out.mkdir(parents=True, exist_ok=True)
        (ROOT/'build/codex').mkdir(parents=True,exist_ok=True)
        cls.env = dict(os.environ, ASAN_OPTIONS='detect_leaks=0', TMPDIR=str(cls.out))
        cls.fontlib = freetype.build(cls.out/'freetype', flags=['-O2', '-fPIC'], env=cls.env)
        sources = [ROOT/'sdk/win32/gdi32'/n for n in gdi32.SOURCES if n not in ('compiler.c','compiler.S')]
        sources += [ROOT/'sdk/win32/gdi32/native_font.c', ROOT/'sdk/win32/services/bytes.c', ROOT/'sdk/libfont/font.c', HERE/'support.c', ROOT/'tests/host/win32/no_environment.c', HERE/'drm_rank_test.c', HERE/'engine_test.c']
        cls.sources = sources
        cls.program = cls.out/'gdi-tests'
        # fx-safedisc round 7: -DW32_LOCK_INLINE, the production GDI lock's inline fast path (gdi32/internal.h GDI_GUARD).
        cls.flags = ['-std=c17','-D_GNU_SOURCE','-DW32_HOST_MODEL','-DW32_LOCK_INLINE','-O2','-g','-Wall','-Wextra','-Werror',
                     '-I'+str(ROOT/'sdk/win32/include'),'-idirafter',str(ROOT/'sdk/sysroot-overlay/include'),'-I'+str(ROOT/'src/kernel/include'),*freetype.includes()]
        subprocess.run(['clang', *cls.flags, '-fsanitize=address,undefined', '-fno-sanitize-recover=all', *map(str,sources), str(cls.fontlib), '-pthread', '-o', str(cls.program)], check=True, env=cls.env)

    def execute(self, mode, *args):
        p = subprocess.run([str(self.program),mode,*map(str,args)], capture_output=True,text=True,env=self.env,timeout=180)
        self.assertEqual(p.returncode,0,p.stdout+p.stderr)
        self.assertIn('PASS',p.stdout)
        return p.stdout

    def test_exact_backing_write_accounting(self):
        binary=self.out/'accounting-tests'
        sources=[s for s in self.sources if s != HERE/'engine_test.c']+[HERE/'accounting_test.c']
        subprocess.run(['clang',*self.flags,'-fsanitize=address,undefined','-fno-sanitize-recover=all',
                        *map(str,sources),str(self.fontlib),'-pthread','-o',str(binary)],check=True,env=self.env)
        result=subprocess.run([binary],capture_output=True,text=True,env=self.env,timeout=180)
        self.assertEqual(result.returncode,0,result.stdout+result.stderr)
        print(result.stdout,end='',flush=True)

    def test_rtl_layout(self): self.execute("rtl-layout")

    def test_rle_skips(self): self.execute("rle-skips")
    def test_rle_bands(self): self.execute("rle-bands")

    def test_installer_clipped_damage_and_bounded_solid_fill_work(self):
        binary = self.out/'instpaint-tests'
        sources = [s for s in self.sources if s != HERE/'engine_test.c'] + [HERE/'instpaint_test.c']
        subprocess.run(['clang', *self.flags, '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                        '-Wl,--wrap=gdi_encode_color', '-Wl,--wrap=gdi_visible',
                        *map(str, sources), str(self.fontlib), '-pthread', '-o', str(binary)],
                       check=True, env=self.env)
        for mode in ('damage', 'work', 'benchmark'):
            with self.subTest(mode=mode):
                p = subprocess.run([str(binary), mode], capture_output=True, text=True,
                                   env=self.env, timeout=60)
                self.assertEqual(p.returncode, 0, p.stdout+p.stderr)
                self.assertIn('PASS instpaint', p.stdout)
                print(p.stdout, end='')

    def test_srccopy_row_path_equals_per_pixel_engine_and_costs(self):
        # fx-hlplay: Half-Life's software frames are GDI SRCCOPY blits.
        sources = [s for s in self.sources if s != HERE/'engine_test.c'] + [HERE/'copyrows_test.c']
        binary = self.out/'copyrows-tests'
        subprocess.run(['clang', *self.flags, '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                        '-Wl,--wrap=gdi_visible', *map(str, sources), str(self.fontlib), '-pthread',
                        '-o', str(binary)], check=True, env=self.env)
        p = subprocess.run([str(binary)], capture_output=True, text=True, env=self.env, timeout=300)
        self.assertEqual(p.returncode, 0, p.stdout+p.stderr)
        self.assertIn('PASS copyrows equivalence', p.stdout)
        print(p.stdout, end='')
        scalar = self.out/'copyrows-costs'
        subprocess.run(['clang', *self.flags, '-mno-sse', '-mno-sse2', '-mno-mmx', '-fno-vectorize',
                        '-fno-slp-vectorize', '-Wl,--wrap=gdi_visible', *map(str, sources),
                        str(self.fontlib), '-pthread', '-o', str(scalar)], check=True, env=self.env)
        p = subprocess.run([str(scalar), 'costs'], capture_output=True, text=True, env=self.env, timeout=300)
        self.assertEqual(p.returncode, 0, p.stdout+p.stderr)
        self.assertIn('PASS copyrows costs', p.stdout)
        self.assertIn('PASS fx-hltrain copyrows 24-bit sources on 16-bit destinations:', p.stdout)  # fx-hltrain
        self.assertIn('COST BitBlt-640x480-24-to-565', p.stdout)
        # fx-hltrain round 2: text through clip rectangles (same binaries: the gdi_visible wrap proves "no per-pixel
        # region test"; the scalar build prices it), and the census of requests that reach a per-pixel path.
        p = subprocess.run([str(binary), 'text', str(FONT)], capture_output=True, text=True, env=self.env, timeout=300)
        self.assertEqual(p.returncode, 0, p.stdout+p.stderr)
        self.assertIn('PASS fx-hltrain round 2 text rows:', p.stdout)
        p = subprocess.run([str(scalar), 'text-cost', str(FONT)], capture_output=True, text=True, env=self.env, timeout=300)
        self.assertEqual(p.returncode, 0, p.stdout+p.stderr)
        self.assertIn('PASS fx-hltrain round 2 text cost:', p.stdout)
        print(p.stdout, end='')
        p = subprocess.run([str(binary), 'slow'], capture_output=True, text=True, env=self.env, timeout=300)
        self.assertEqual(p.returncode, 0, p.stdout+p.stderr)
        self.assertIn('PASS fx-hltrain round 2 slow census:', p.stdout)
        print(p.stdout, end='')
        print(p.stdout, end='')

    def test_colour_to_mono_key_in_source_encoding(self):
        # fx-hlmenu: transparency masks of 16-bit window-compatible bitmaps.
        sources = [s for s in self.sources if s != HERE/'engine_test.c'] + [HERE/'monomask_test.c']
        binary = self.out/'monomask-tests'
        subprocess.run(['clang', *self.flags, '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                        *map(str, sources), str(self.fontlib), '-pthread', '-o', str(binary)], check=True, env=self.env)
        p = subprocess.run([str(binary)], capture_output=True, text=True, env=self.env, timeout=300)
        self.assertEqual(p.returncode, 0, p.stdout+p.stderr)
        self.assertIn('PASS monomask', p.stdout)
        print(p.stdout, end='')

    def test_dibdrv_sources_are_wine_10_plus_recorded_patch(self):
        # area3d round 2: the vendored DIB engine is the pinned Wine 10.0
        # dlls/win32u/dibdrv plus 0001-dibdrv-ciukios.patch, byte for byte.
        import tarfile
        import tempfile
        record = json.loads((ROOT/'third_party/wine/dibdrv-sources.json').read_text())
        vendored = ROOT/'third_party/wine/dibdrv'
        self.assertEqual(digest((ROOT/record['patch']).read_bytes()), record['patch_sha256'])
        for name, row in {**record['files'], **record['extracts']}.items():
            self.assertEqual(digest((vendored/name).read_bytes()), row['sha256'], name)
        for name, value in record['authored'].items():
            self.assertEqual(digest((vendored/name).read_bytes()), value, name)
        archive = ROOT/record['archive']
        if not archive.is_file():
            self.skipTest('pinned Wine archive absent: ' + str(archive))
        self.assertEqual(digest(archive.read_bytes()), record['archive_sha256'])
        with tempfile.TemporaryDirectory(dir=self.out) as scratch:
            wanted = ['wine-10.0/' + row['upstream'] for row in {**record['files'], **record['extracts']}.values()]
            with tarfile.open(archive) as tar:
                tar.extractall(scratch, members=[m for m in tar.getmembers() if m.name in wanted], filter='data')
            top = Path(scratch)/'wine-10.0'
            for name, row in record['files'].items():
                self.assertEqual(digest((top/row['upstream']).read_bytes()), row['upstream_sha256'], name)
            subprocess.run(['patch', '-p1', '--fuzz=0', '--quiet', '-i', str(ROOT/record['patch'])], cwd=top, check=True)
            for name, row in record['files'].items():
                self.assertEqual((top/row['upstream']).read_bytes(), (vendored/name).read_bytes(), name)
            for name, row in record['extracts'].items():
                first, last = row['lines']
                lines = (top/row['upstream']).read_bytes().splitlines(keepends=True)[first - 1:last]
                self.assertEqual(b''.join(lines), (vendored/name).read_bytes(), name)

    def test_wine_dib_engine_equals_per_pixel_engine(self):
        # area3d round 2: the Wine 10.0 DIB engine (third_party/wine/dibdrv)
        # against the per-pixel engine, all ROP3 codes, every layout.
        sources = [s for s in self.sources if s != HERE/'engine_test.c'] + [HERE/'wineblt_test.c']
        binary = self.out/'wineblt-tests'
        subprocess.run(['clang', *self.flags, '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                        *map(str, sources), str(self.fontlib), '-pthread', '-o', str(binary)], check=True, env=self.env)
        p = subprocess.run([str(binary)], capture_output=True, text=True, env=self.env, timeout=500)
        self.assertEqual(p.returncode, 0, p.stdout+p.stderr)
        for line in ('PASS wineblt rops', 'PASS fx-hlshell stretched ROP blits', 'PASS wineblt transfers',
                     'PASS wineblt mono', 'PASS wineblt overlap', 'PASS wineblt alpha'):
            self.assertIn(line, p.stdout)
        print(p.stdout, end='')

    def test_transparent_animation_frame_costs(self):
        # area3d round 2: one comctl32 ACS_TRANSPARENT frame (Half-Life's
        # launcher title) on a 16-bit window, per-pixel engine against the
        # Wine engine in the scalar build: the same picture, 3x faster at least.
        sources = [s for s in self.sources if s != HERE/'engine_test.c'] + [HERE/'animate_bench.c']
        binary = self.out/'animate-bench'
        subprocess.run(['clang', *self.flags, '-mno-sse', '-mno-sse2', '-mno-mmx', '-fno-vectorize',
                        '-fno-slp-vectorize', *map(str, sources), str(self.fontlib), '-pthread',
                        '-o', str(binary)], check=True, env=self.env)
        p = subprocess.run([str(binary), '48', 'compare'], capture_output=True, text=True, env=self.env, timeout=300)
        self.assertEqual(p.returncode, 0, p.stdout+p.stderr)
        self.assertIn('PASS animate bench compare', p.stdout)
        print(p.stdout, end='')

    def test_gdi_memory_from_the_process_heap(self):
        # fx-hlplay round 2: no services page allocation per GDI object.
        sources = [s for s in self.sources if s != HERE/'engine_test.c'] + [HERE/'heap_test.c']
        binary = self.out/'heap-tests'
        subprocess.run(['clang', *self.flags, '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                        *map(str, sources), str(self.fontlib), '-pthread', '-o', str(binary)], check=True, env=self.env)
        p = subprocess.run([str(binary)], capture_output=True, text=True, env=self.env, timeout=300)
        self.assertEqual(p.returncode, 0, p.stdout+p.stderr)
        self.assertIn('PASS gdi heap', p.stdout)
        print(p.stdout, end='')

    def test_w32r4_windows98_exports_ported_from_wine(self):
        """fx-gap61 w32r4: CombineTransform, float widths, Unicode font calls,
        ICM, DIB pattern brush, GetMetaFile, EMF enumeration (w32r4_test.c)."""
        sources = [s for s in self.sources if s != HERE/'engine_test.c'] + [HERE/'w32r4_test.c']
        binary = self.out/'w32r4-test'
        subprocess.run(['clang', *self.flags, '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                        *map(str, sources), str(self.fontlib), '-lm', '-pthread', '-o', str(binary)], check=True, env=self.env)
        scratch = self.out/'w32r4-scratch'
        scratch.mkdir(exist_ok=True)
        p = subprocess.run([str(binary), str(ROOT/'assets/fonts/liberation'), str(scratch)], capture_output=True,
                           text=True, env=self.env, timeout=300)
        self.assertEqual(p.returncode, 0, p.stdout+p.stderr)
        terms = 0
        for line in p.stdout.splitlines():
            if not line.startswith('XF '):
                continue
            a, b, c, d, extra, e, result = line.split()[1:]
            ops = [int(x, 16) for x in (a, b, c, d, e)]
            if any((x & 0x7f800000) == 0x7f800000 for x in ops):
                continue
            exact = single_value(ops[0]) * single_value(ops[1]) + single_value(ops[2]) * single_value(ops[3])
            products_negative = [((ops[0] ^ ops[1]) >> 31) == 1, ((ops[2] ^ ops[3]) >> 31) == 1]
            zero_sign = all(products_negative)
            if extra == '1':
                exact += single_value(ops[4])
                zero_sign = zero_sign and ops[4] >> 31 == 1
            self.assertEqual(round_single(exact, zero_sign), int(result, 16), line)
            terms += 1
        self.assertGreater(terms, 30000)
        for line in ('CombineTransform: products and sums against x87 evaluation',
                     'colour management, batch limit and global DIB pattern brush',
                     'meta region: SetMetaRgn, GetMetaRgn, GetRandomRgn 1/2/3, clipping, SaveDC/RestoreDC',
                     'metafiles: GetMetaFile, EMF description and palette, EnumEnhMetaFile, PlayEnhMetaFileRecord',
                     'fonts: float widths, kerning, outline metrics, placement, PolyTextOut, EnumFontsW, resources, rasterizer',
                     'GDI32'):
            self.assertIn('PASS w32r4 '+line, p.stdout)
        self.assertIn('PASS c35 EMF stock-object references', p.stdout)   # fx-pointprint c35
        self.assertIn('PASS c36 SetDCBrushColor/SetDCPenColor in enhanced and Windows metafiles', p.stdout)   # fx-pointprint c36
        print('\n'.join(l for l in p.stdout.splitlines() if not l.startswith('XF ')))

    def test_legacy_dib(self): self.execute("legacy-dib")

    def test_sierra_utility_paths_and_metafiles(self): self.execute('utility-paths')
    def test_metafile_physical_sizes_for_all_fixed_mapping_modes(self): self.execute('metafile-units')
    def test_object_lifetime_delete_dc_saved_states_process_exit_and_oom(self): self.execute('lifetime')
    def test_independent_region_boolean_grid_serialization_winding_and_ellipse(self): self.execute('regions')
    def test_dc_mapping_state_visible_regions_clipping_and_pixel_apis(self): self.execute('state')
    def test_dib_section_direct_writes_scan_bands_sections_masks_and_padding(self): self.execute('bitmaps')
    def test_logical_palette_static_colors_reserved_animation_and_notifications(self): self.execute('palettes')
    def test_shapes_strokes_and_flood_fill(self): self.execute('drawing')
    def test_resident_primary_driver(self): self.execute('resident')
    def test_all_256_rops_independent_bit_oracle_overlap_and_allocation_failure(self): self.execute('rops')
    def test_concurrent_object_and_dc_lifetime(self): self.execute('concurrency')
    def test_reflections_clip_phase_mask_transparency_mono_conversion_and_pattern_origin(self): self.execute('transfers')
    def test_transactional_region_dc_oom_and_fixed_point_xform(self): self.execute('faults')
    def test_quake3_display_caps_driver_formats_and_gamma_ramps(self):
        # fx-hltrain: the USER mode query is made before GDI's lock (lock order USER -> GDI).
        self.assertIn('PASS fx-hltrain GDI:', self.execute('quake3'))
    def test_pixel_formats_ranked_through_the_drm_query(self):
        # fx-intelops round 6 (lead decision R5-2).
        self.assertIn('PASS fx-intelops R5-2 GDI:', self.execute('drm-rank'))
    def test_demoshield_display_dc_without_desktop_surface(self):
        for mode in ('demoshield', 'demoshield-16', 'demoshield-565', 'demoshield-8'):
            with self.subTest(mode=mode): self.execute(mode)
    def test_user32_borrowed_surface_defaults_child_origin_and_device_clipping(self): self.execute('child')
    def test_font_provider_metadata_extents_and_saved_stock_lifetime(self): self.execute('font-boundary')
    def test_freetype_cp1252_extent_alignment_dx_and_drawtext_layout(self): self.execute('text', FONT)
    def test_glyph_baseline_against_outline_box_and_pinned_rows(self):
        # f5-10C2: glyph tops follow the Win32 convention (above the baseline).
        out = self.execute('baseline', FONT)
        self.assertIn('GLYPH H top=31 bottom=39', out)

    def test_pinned_frames_and_independent_pixel_oracles(self):
        folder = self.out/'frames'
        folder.mkdir(exist_ok=True)
        stdout = self.execute('frames', folder, FONT)
        manifest = {}
        for line in stdout.splitlines():
            if not line.startswith('FRAME '):
                continue
            _, name, *values = line.split()
            m = dict(zip(('width','height','bpp','pitch','size'),map(int,values)))
            raw = (folder/(name+'.bin')).read_bytes()
            self.assertEqual(len(raw),m['size'])
            m['sha256'] = digest(raw)
            expected = frame_oracle(name,m)
            if expected is not None:
                self.assertEqual(raw,expected,name)
            manifest[name] = m
        record = {'schema':1,'provenance':'CiukiOS production engine host frames; independent Boolean/format/stretch/region oracles; not Windows captures',
                  'font_sha256':digest(FONT.read_bytes()),'frames':manifest}
        (folder/'manifest.json').write_text(json.dumps(record,indent=2,sort_keys=True)+'\n')
        # Updating pins is explicit and still checks independent pixel oracles.
        if os.environ.get('CIUKI_GDI_PIN_FRAMES') == '1':
            import shutil
            PIN.write_text(json.dumps(record,indent=2,sort_keys=True)+'\n')
            for name in manifest:
                shutil.copyfile(folder/(name+'.bin'), PIN.parent/(name+'.bin'))
        self.assertEqual(record,json.loads(PIN.read_text()))
        for name,m in manifest.items():
            self.assertEqual(digest((PIN.parent/(name+'.bin')).read_bytes()),m['sha256'])
        self.assertEqual(len(manifest),569)

    def test_pe_census_stdcall_surface_boundary_and_i686_no_fpu_simd(self):
        subprocess.run(['clang',*gdi32.FLAGS,'-I'+str(ROOT/'sdk/win32/include'),'-fsyntax-only',str(HERE/'abi.c')],check=True)
        image_record = gdi32.build(self.out/'builtin')
        raw = (self.out/'builtin/gdi32.dll').read_bytes()
        self.assertEqual(digest(raw),image_record['sha256'])
        info = census.inspect(raw)
        exports = {n for row in info['exports'] for n in row['names']}
        coverage = json.loads((self.out/'builtin/gdi32-coverage.json').read_text())['exports']
        # 93 names from the research census and the fixture census; f5-15B
        # adds the original acceptance installers' gdi32 imports.
        from scripts.win32 import stubs
        expected = set()
        for source in ('docs/design/research/win32-layer-2026-10-14.md', 'docs/design/win32-census/fixtures.txt'):
            expected |= stubs.imports((ROOT/source).read_text()).get('gdi32.dll', set())
        self.assertEqual(len(expected), 93)
        expected |= stubs.acceptance_imports('gdi32.dll')
        from scripts.win32 import win98_exports  # fx-w32exports
        expected |= win98_exports.names('gdi32.dll')
        self.assertEqual({row['name'] for row in coverage}, expected)
        self.assertTrue({row['name'] for row in coverage} <= exports)
        self.assertTrue({row['status'] for row in coverage} <= {'implemented','W21 nonreturning stub'})
        self.assertTrue({'w32_gdi_surface_dc','w32_gdi_create_font','TextOutA','StretchDIBits','CreateDIBSection'} <= exports)
        self.assertEqual(json.loads((self.out/'builtin/gdi32-audit.json').read_text())['fpu_simd_instructions'],[])
        definition = (self.out/'builtin/gdi32.def').read_text()
        self.assertIn('StretchDIBits=_StretchDIBits@52',definition)
        self.assertIn('CreateDIBSection=_CreateDIBSection@24',definition)
        self.assertIn('w32_gdi_surface_dc=_w32_gdi_surface_dc@20',definition)
        self.assertIn('w32_gdi_surface_transaction=_w32_gdi_surface_transaction@8',definition)
        self.assertIn('w32_gdi_surface_write_hook=_w32_gdi_surface_write_hook@8',definition)

    def test_scalar_o2_frame_costs(self):
        program = self.out/'gdi-benchmark'
        # The benchmark executes drawing only, while the linked native font
        # backend retains its separately pinned scalar FreeType recipe.
        subprocess.run(['clang', *self.flags,'-mno-sse','-mno-sse2','-mno-mmx','-fno-vectorize','-fno-slp-vectorize',
                        *map(str,self.sources),str(self.fontlib),'-pthread','-o',str(program)],check=True,env=self.env)
        p=subprocess.run([str(program),'benchmark'],capture_output=True,text=True,check=True,env=self.env)
        (ROOT/'build/codex/f5-10b-costs.txt').write_text(p.stdout)
        self.assertIn('COST StretchDIBits-8-to-32',p.stdout)
        self.assertIn('COST BitBlt-SRCCOPY-32',p.stdout)
        print(p.stdout,end='')

if __name__ == '__main__':
    unittest.main()
