"""f5-12B host evidence: MCI traces, AVI playback frames, DrawDib, MCIWnd,
ACM enumeration/PCM conversion and PE inventories. Production C only; the
harnesses model kernel32 files, time, USER windows and the audio device."""
# SPDX-License-Identifier: LGPL-2.1-or-later
import ctypes as C
import hashlib
import os
from pathlib import Path
import re
import subprocess
import unittest
from . import fixtures as F
from . import cd_fixtures as CD

ROOT = Path(__file__).resolve().parents[4]
HERE = Path(__file__).resolve().parent
OUT = ROOT / 'build/host/win32/media'
AUDIO = ROOT / 'sdk/win32/audio'
CODECS = ROOT / 'sdk/win32/codecs'
SAN = ['-fsanitize=address,undefined', '-fno-sanitize-recover=all', '-fno-sanitize=function']
FLAGS = ['-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-DW32_HOST_MODEL',
         '-I' + str(ROOT / 'sdk/win32/include'), '-I' + str(ROOT / 'src/kernel/include'),
         '-I' + str(CODECS)]
MCI_SOURCES = [AUDIO / n for n in ('mix.c', 'wave.c', 'midi.c', 'mci.c', 'mcistr.c', 'mcitime.c',
                                   'mciwave.c', 'mciseq.c', 'mcicd.c')] + \
    [ROOT / 'sdk/win32/services/bytes.c', CODECS / 'adpcm.c', CODECS / 'acm.c', CODECS / 'pcm.c', HERE / 'host_files.c',
     HERE / 'mci_host.c', HERE / 'cd_model.c']
UPDATE = os.environ.get('CIUKI_UPDATE_GOLDEN') == '1'


def env():
    # ASan, UBSan and LeakSanitizer stay enabled; the harnesses also check
    # their own allocation balance.
    return dict(os.environ, ASAN_OPTIONS='detect_leaks=1', TMPDIR=str(OUT))


def compile_program(name, sources, extra=()):
    exe = OUT / name
    subprocess.run(['clang', *FLAGS, *SAN, *extra, *map(str, sources), '-o', str(exe)],
                   check=True, env=env())
    return exe


def golden(test, name, text):
    path = HERE / 'traces' / name
    if UPDATE:
        path.parent.mkdir(exist_ok=True)
        path.write_text(text)
    test.assertTrue(path.exists(), f'missing pinned trace {path}')
    test.assertEqual(text, path.read_text(), f'trace {name} differs from the pinned one')


class Media(unittest.TestCase):
    def test_format0_header_compatibility(self):
        OUT.mkdir(parents=True, exist_ok=True)
        exe = compile_program('classaudit-midi', [HERE / 'classaudit_midi.c',
                              ROOT / 'sdk/win32/services/bytes.c'],
                              ['-ffunction-sections', '-fdata-sections', '-Wl,--gc-sections,-z,start-stop-gc'])
        result = subprocess.run([str(exe)], capture_output=True, text=True, env=env())
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn('PASS MIDI format-0', result.stdout)
        self.assertIn('PASS fx-safedisc round 8 MIDI diagnostic through w32_diag', result.stdout)

    def test_midi_type2_and_smf_audit(self):
        OUT.mkdir(parents=True, exist_ok=True)
        exe = compile_program('mciseq-formats', [HERE / 'mciseq_formats_test.c',
                              ROOT / 'sdk/win32/services/bytes.c', AUDIO / 'mcitime.c'])
        result = subprocess.run([str(exe)], capture_output=True, text=True, env=env())
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn('PASS MIDI type 2', result.stdout)

    @classmethod
    def setUpClass(cls):
        OUT.mkdir(parents=True, exist_ok=True)
        cls.fixtures = F.write_all(OUT / 'fixtures')
        from tests.host.win32.codecs import active_fixtures as active
        (cls.fixtures / 'active.mpg').write_bytes(active.mpeg())
        (cls.fixtures / 'active.mov').write_bytes(active.quicktime())
        (cls.fixtures / 'active-long-audio.mov').write_bytes(active.quicktime(audio_samples=16000))
        (cls.fixtures / 'avi-long-audio.avi').write_bytes(F.avi_clip(frames=2,audio_frame_samples=22050)[0])
        for layer in (1,2,3):
            (cls.fixtures / ('active.mp'+str(layer))).write_bytes(active.elementary(layer)*(60 if layer==1 else 20))
        (cls.fixtures / 'active-audio.mov').write_bytes(active.quicktime(video=False,audio_samples=4000))
        CD.write_all(cls.fixtures)
        from scripts.test import cdaudio_fixtures
        cdaudio_fixtures.generate(cls.fixtures / 'acceptance-disc')
        CD.normalize(cls.fixtures / 'acceptance-disc/disc.cue', cls.fixtures / 'acceptance')

    def test_cd_audio_transport_and_mci(self):
        exe = compile_program('cd-audio', [HERE / 'cd_test.c', *MCI_SOURCES], ['-DMCI_TEST_CD'])
        stdout, trace = self.run_harness(exe, 'cd-audio')
        self.assertIn('PASS CD audio', stdout)
        self.assertIn('ORACLE CD-DA frames=21168 match=1', trace)
        self.assertIn('path=analog reason=digital-read-failed', trace)
        self.assertIn('path=analog reason=no-cdda-capability', trace)
        for event in ('successful', 'superseded', 'aborted', 'failure'):
            self.assertIn(event + ' id=', trace)
        self.assertIn('LIVE allocations=0', trace)
        golden(self, 'cdaudio.txt', trace)

    def test_halflife_cd_check_mci_half(self):
        # fx-hlacc3 round 3: the launcher's cdaudio sequence on a data-only
        # disc (QEMU ide-cd) and on a mixed-mode disc.
        exe = compile_program('hl-cd', [HERE / 'hlcd_test.c', *MCI_SOURCES], ['-DMCI_TEST_CD'])
        stdout, trace = self.run_harness(exe, 'hl-cd')
        self.assertIn('PASS Half-Life launcher CD check, MCI half', stdout)
        self.assertIn('HLCD data-only tracks=1 audio_entries=0', trace)
        self.assertIn('HLCD mixed tracks=28 audio_entries=26', trace)

    def test_cd_acceptance_probe_and_pcm(self):
        exe = compile_program('cd-acceptance', [HERE / 'cd_accept_test.c', *MCI_SOURCES,
                              ROOT / 'src/probes/win32_media/cdaccept.c'],
                              ['-DMCI_TEST_CD', '-DCD_ACCEPT_HOST'])
        stdout, trace = self.run_harness(exe, 'cd-acceptance')
        self.assertIn('PASS mixed CD acceptance', stdout)
        self.assertEqual(stdout.count('match=1'), 5)
        self.assertIn('API PASS audible=operator-required', trace)
        self.assertIn('[cdaccept] FAIL', trace)

    def test_cue_bin_tracks_and_pregaps(self):
        for name, starts, count in [('mixed', [0, 8, 44], 74), ('audio', [0, 40], 75),
                                    ('pregap', [0, 40], 85), ('data', [0], 12)]:
            tracks, raw = CD.parse(self.fixtures / (name + '.cue'))
            self.assertEqual([t[4] for t in tracks], starts)
            self.assertEqual(len(raw), count * 2352)
        self.assertEqual(CD.parse(self.fixtures / 'pregap.cue')[1][30*2352:40*2352], bytes(10*2352))
        for text in ['FILE "audio.bin" BINARY\nTRACK 01 AUDIO\nINDEX 01 00:60:00',
                     'FILE "audio.bin" BINARY\nTRACK 02 AUDIO\nINDEX 01 00:00:00',
                     'FILE "audio.bin" BINARY\nTRACK 01 AUDIO\n',
                     'FILE "../audio.bin" BINARY',
                     'FILE "audio.bin" BINARY\nTRACK 01 AUDIO\nINDEX 01 00:01:00']:
            path = self.fixtures / 'bad-cd.cue'
            path.write_text(text)
            with self.assertRaises(ValueError):
                CD.parse(path)

    def test_cd_cpu_cost_model(self):
        exe = OUT / 'cd-bench'
        subprocess.run(['clang', '-std=c17', '-O2', '-Wall', '-Wextra', '-Werror',
                        '-DW32_HOST_MODEL', '-I'+str(ROOT/'sdk/win32/include'),
                        '-I'+str(ROOT/'src/kernel/include'), str(HERE/'cd_bench.c'),
                        str(AUDIO/'mix.c'), str(ROOT/'sdk/win32/services/bytes.c'),
                        '-o', str(exe)], check=True)
        cost = subprocess.check_output([str(exe)], text=True)
        (OUT/'cd-cost.txt').write_text(cost)
        self.assertIn('estimate_percent=0.18', cost)
        self.assertRegex(cost, r'total_host_cpu_percent=\d+\.\d+')

    def test_cd_guest_and_player_imports(self):
        from scripts.win32 import cd_media, census
        images = cd_media.build(OUT/'cd-pe')
        for image in images:
            info = census.inspect(image.read_bytes())
            imports = {row['dll'].lower(): set(row['symbols']) for row in info['imports']}
            if image.name=='codecs.exe':
                for dll,symbol in (('msacm32.dll','acmDriverAddA'),('msvfw32.dll','ICGetInfo'),('advapi32.dll','RegEnumValueA')):
                    self.assertIn(symbol,imports[dll])
            else:
                self.assertIn('mciSendCommandA' if image.name=='mplayer.exe' else 'mciSendStringA', imports['winmm.dll'])
            if image.name == 'cdaccept.exe':
                for name in ('waveOutOpen', 'waveOutWrite', 'waveOutSetVolume', 'mciSendCommandA'):
                    self.assertIn(name, imports['winmm.dll'])
                self.assertIn('OutputDebugStringA', imports['kernel32.dll'])
                self.assertIn('PeekMessageA', imports['user32.dll'])
            self.assertIn('ExitProcess', imports['kernel32.dll'])
            # img27: the Reg* registry route caught RegisterClassA (user32).
            if image.name != 'media-cdaudio.exe':
                self.assertIn('RegisterClassA', imports['user32.dll'])
            self.assertFalse({s for s in imports.get('advapi32.dll', ()) if not s.startswith('Reg') or s.startswith('Register')})
            if image.name == 'cdplayer.exe':
                for name in ('CreateThread', 'WaitForSingleObject', 'CloseHandle'):
                    self.assertIn(name, imports['kernel32.dll'])
                    self.assertNotIn(name, imports['user32.dll'])
            self.assertFalse(info.get('delay_imports'))
        import json
        suite = json.loads((ROOT/'tests/suites/f5-core.json').read_text())
        media = next(c for c in suite['cases'] if c['id']=='w32-media-qemu-t23')
        self.assertNotIn('fixtures', media)
        self.assertEqual([p['where']['case'] for p in media['expected']['predicates']], ['media'])
        case = next(c for c in suite['cases'] if c['id']=='w32-cdaudio-qemu-t23')
        self.assertEqual(case['fixtures'], [{'generator':'xorriso','level':3,'joliet':True,'seed':1}])
        self.assertTrue(any(p['where'].get('case')=='cdaudio' for p in case['expected']['predicates']))

    def run_harness(self, exe, trace_name):
        trace = OUT / (trace_name + '.trace')
        p = subprocess.run([str(exe), str(self.fixtures), str(trace)], capture_output=True,
                           text=True, timeout=300, env=env())
        self.assertEqual(p.returncode, 0, p.stdout + p.stderr)
        return p.stdout, trace.read_text()

    def test_mci_waveaudio_sequencer_traces(self):
        exe = compile_program('mci', [HERE / 'mci_test.c', *MCI_SOURCES])
        stdout, trace = self.run_harness(exe, 'mci')
        self.assertIn('PASS MCI', stdout)
        self.assertIn('PASS fx-cxstackrec MCI: terminated waiter', stdout)
        self.assertIn('PASS fx-cxstackrec MCI: cleanup does not wait for a guard its stopped victim abandoned', stdout)
        golden(self, 'mci.txt', trace)
        for name in ('ima.pcm frames=0..6060', 'ima.pcm frames=1000..2000', 'msadpcm.pcm frames=0..3000',
                     'alaw.pcm frames=0..3001', 'alaw.pcm frames=700..1900', 'ulaw.pcm frames=0..3001'):
            self.assertIn('ORACLE ' + name + ' match=1', trace)
        # Independent tempo-map oracle for "play s from 0": every MIDI message
        # fires at its tick's microsecond time, at the mixer rate.
        section = trace.split('-- play all')[1].split('NOTIFY')[0]
        frames = [int(m) for m in re.findall(r'MIDI frame=(\d+) (?:msg|sysex)', section)]
        ticks, us, end = F.song_oracle()
        rate = int(re.search(r'TRANSPORT open rate=(\d+)', trace)[1])
        self.assertEqual(len(frames), len(ticks))
        for got, want in zip(frames, us):
            self.assertLessEqual(abs((got - frames[0]) - want * rate // 1000000), 1)
        self.assertEqual(end, 1500000)
        self.assertIn('LIVE allocations=0', trace)

    def test_mci_file_identity_ownership(self):
        exe = compile_program('ownership', [HERE / 'ownership_test.c', *MCI_SOURCES])
        stdout, trace = self.run_harness(exe, 'ownership')
        self.assertIn('PASS MCI file identity conflicts=16 independent=16', stdout)
        self.assertIn('OWNERSHIP alias-conflicts=16 distinct-opens=16 allocations=0', trace)

    def avi_program(self, mplayer=False):
        import sys
        sys.path.insert(0, str(ROOT))
        from sdk.freetype import build as freetype
        from scripts.win32 import gdi32
        gdi = ROOT / 'build/host/win32/gdi32'
        gdi.mkdir(parents=True, exist_ok=True)
        fontlib = freetype.build(gdi / 'freetype', flags=['-O2', '-fPIC'], env=env())
        # Two groups: the GDI engine with its host test support (GNU libc
        # macros), and the media code over the CiukiOS ABI headers.
        media = [HERE / 'avi_test.c', *MCI_SOURCES, AUDIO / 'mciavi.c',
                 *[CODECS / n for n in ('avi.c', 'active_movie.c', 'video.c', 'vcm.c', 'drawdib.c', 'mciwnd.c', 'acmenum.c')]]
        if mplayer:
            media.append(ROOT / 'apps/mplayer/session.c')
        engine = [HERE / 'avi_gdi.c', ROOT / 'tests/host/win32/no_environment.c',
                  *[ROOT / 'sdk/win32/gdi32' / n for n in gdi32.SOURCES if n not in ('compiler.c', 'compiler.S')],
                  ROOT / 'sdk/win32/gdi32/native_font.c', ROOT / 'sdk/libfont/font.c']
        objects = []
        for group, extra in ((media, ['-DMCI_TEST_AVI', *(['-DMPLAYER_SESSION_TEST'] if mplayer else [])]),
                             (engine, ['-D_GNU_SOURCE', '-idirafter', str(ROOT / 'sdk/sysroot-overlay/include'),
                                       *freetype.includes()])):
            for source in group:
                obj = OUT / ('avi-' + source.parent.name + '-' + source.stem + '.o')
                subprocess.run(['clang', *FLAGS, *SAN, *extra, '-c', str(source), '-o', str(obj)],
                               check=True, env=env())
                objects.append(str(obj))
        exe = OUT / 'avi'
        subprocess.run(['clang', *SAN, *objects, str(fontlib), '-pthread', '-o', str(exe)], check=True, env=env())
        return exe

    def test_avi_playback_drawdib_mciwnd_frames(self):
        stdout, trace = self.run_harness(self.avi_program(), 'avi')
        self.assertIn('PASS AVI', stdout)
        # fx-d3d89 round 4: IVideoWindow::put_MessageDrain through the production window procedure.
        self.assertIn('PASS fx-d3d89 round 4 movie window message drain', stdout)
        golden(self, 'avi.txt', trace)

        for name in ('clip-pcm.pcm', 'clip-ima.pcm'):
            self.assertRegex(trace, r'ORACLE ' + re.escape(name) + r' samples=\d+ match=1')
        # Independent pixel oracle: authored MS Video 1 fills, grayscale
        # palette, bottom-up DIB drawn top-down into 32-bit XRGB surfaces.
        def expected(frame, width, height, scale=1):
            _, pixels = F.video_frame(frame)
            out = bytearray()
            for y in range(height):
                for x in range(width):
                    sy, sx = y // scale, x // scale
                    c = pixels[(16 - 1 - sy) * 32 + sx]
                    out += bytes((c, c, c, 0))
            return bytes(out)
        cases = {'pcm-last': (5, 32, 16, 1), 'pcm-seek2': (2, 32, 16, 1), 'pcm-step4': (4, 32, 16, 1),
                 'app-2x-frame1': (1, 64, 32, 2), 'app-2x-frame3': (3, 64, 32, 2),
                 'ima-last': (5, 32, 16, 1), 'drawdib-frame4': (4, 32, 16, 1),
                 'drawdib-update': (4, 32, 16, 1), 'mciwnd-last': (5, 32, 16, 1)}
        for name, (frame, width, height, scale) in cases.items():
            with self.subTest(frame=name):
                raw = (self.fixtures / (name + '.frame')).read_bytes()
                w, h = int.from_bytes(raw[:4], 'little'), int.from_bytes(raw[4:8], 'little')
                self.assertEqual((w, h), (width, height))
                self.assertEqual(raw[8:], expected(frame, width, height, scale))
        self.assertIn('LIVE heap=0 audio=0', trace)

    def test_hl_intro_cinepak_mci_sequence(self):
        """area3d: Half-Life's launcher plays media\\valve.avi with "open %s
        type AVIVideo alias %s parent %d style child wait", "window %s handle
        %d state restore wait" and "play %s wait" (hl.exe strings). The old
        bounded Cinepak decoder refused the 1998 intros' frames (MCI error
        296, MCIERR_INVALID_FILE, on the trial machine); Wine 10.0 iccvid
        decodes them. Fails on the old video.c with 296 at "play"."""
        result = subprocess.run([str(self.avi_program()), str(self.fixtures), 'hl-intro.trace',
                                 '--hl=intro.avi'], capture_output=True, text=True, env=env(), timeout=120)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        for step in range(3):
            self.assertIn(f'HL-INTRO step={step} error=0', result.stdout)
        raw = (self.fixtures / 'hl-intro.frame').read_bytes()
        w, h = int.from_bytes(raw[:4], 'little'), int.from_bytes(raw[4:8], 'little')
        gray = (self.fixtures / 'intro.gray').read_bytes()
        shown = bytearray()
        for y in range(16):
            for x in range(32):
                p = raw[8 + (y * w + x) * 4: 8 + (y * w + x) * 4 + 3]
                self.assertTrue(p[0] == p[1] == p[2], (x, y, p))
                shown.append(p[0])
        self.assertEqual(bytes(shown), gray)

    def test_activemovie_mci_decoder_renderer_transport(self):
        result = subprocess.run([str(self.avi_program(mplayer=True)), str(self.fixtures),
                                 'active.trace', '--active'], capture_output=True,
                                text=True, env=env(), timeout=120)
        self.assertIn('PASS ActiveMovie MCI MPEG/QuickTime',
                      (self.fixtures / 'active.trace').read_text())
        self.assertIn('PASS ActiveMovie audio-only MPEG I/II/III and QuickTime',
                      (self.fixtures / 'active.trace').read_text())
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn('PASS longer audio through final-frame hold',result.stdout)
        self.assertIn('PASS ActiveMovie MCI MPEG/QuickTime', result.stdout)
        self.assertIn('PASS ActiveMovie audio-only MPEG I/II/III and QuickTime',result.stdout)

    def codec_library(self):
        sources = [CODECS / n for n in ('adpcm.c', 'pcm.c', 'acm.c', 'acmenum.c', 'video.c', 'vcm.c', 'avi.c', 'active_movie.c')]
        sources.append(ROOT / 'tests/host/win32/codecs/host.c')
        lib = OUT / 'codecs-media.so'
        subprocess.run(['clang', *FLAGS, '-shared', '-fPIC', *map(str, sources), '-o', str(lib)], check=True, env=env())
        return C.CDLL(str(lib))

    def test_acm_discovery_and_pcm_converter(self):
        lib = self.codec_library()
        U, P, H = C.c_uint32, C.c_void_p, C.c_size_t
        # ACMDRIVERDETAILSA: 40-byte header (i386); this host build keeps
        # HICON pointer-sized, so the text follows at offset 40 + pad.
        details = C.create_string_buffer(1800 + 16)
        C.memmove(details, (920 + 4).to_bytes(4, 'little'), 4)
        lib.acmDriverDetailsA.argtypes = [H, P, U]
        for driver, support, tags in ((1, 2, 1), (2, 1, 2), (17, 1, 2), (49, 1, 2)):
            C.memmove(details, (2000).to_bytes(4, 'little'), 4)
            self.assertEqual(lib.acmDriverDetailsA(driver, details, 0), 0)
            raw = details.raw
            self.assertEqual(raw[4:8], b'audc')
            self.assertEqual(int.from_bytes(raw[24:28], 'little'), support)
            self.assertEqual(int.from_bytes(raw[28:32], 'little'), tags)
        self.assertEqual(lib.acmDriverDetailsA(3, details, 0), 5)
        self.assertEqual(lib.acmDriverDetailsA(1, details, 1), 10)

        class Tag(C.Structure):
            _fields_ = [('size', U), ('index', U), ('tag', U), ('format_size', U), ('support', U),
                        ('standard', U), ('name', C.c_char * 96)]

        class Fmt(C.Structure):
            _fields_ = [('size', U), ('index', U), ('tag', U), ('support', U), ('format', P),
                        ('format_size', U), ('name', C.c_char * 256)]
        lib.acmFormatTagDetailsA.argtypes = [H, C.POINTER(Tag), U]
        t = Tag(size=72, index=1)
        self.assertEqual(lib.acmFormatTagDetailsA(2, C.byref(t), 0), 0)
        self.assertEqual((t.tag, t.format_size, t.standard, t.name), (2, 50, 8, b'Microsoft ADPCM'))
        t = Tag(size=72, index=2)
        self.assertEqual(lib.acmFormatTagDetailsA(2, C.byref(t), 0), 512)
        t = Tag(size=72, tag=0)
        self.assertEqual(lib.acmFormatTagDetailsA(0, C.byref(t), 2), 0)
        self.assertEqual((t.tag, t.format_size), (2, 50))
        t = Tag(size=72, tag=17)
        self.assertEqual(lib.acmFormatTagDetailsA(0, C.byref(t), 1), 0)
        self.assertEqual(t.name, b'IMA ADPCM')
        seen = []
        TagCB = C.CFUNCTYPE(C.c_int, H, C.POINTER(Tag), H, U)
        cb = TagCB(lambda d, p, u, f: seen.append((d, p.contents.tag, f)) or 1)
        lib.acmFormatTagEnumA.argtypes = [H, C.POINTER(Tag), TagCB, H, U]
        self.assertEqual(lib.acmFormatTagEnumA(0, C.byref(Tag(size=72)), cb, 0, 0), 0)
        # fx-bc-ax9: the stock CCITT G.711 driver lists A-law (6) and u-law (7).
        self.assertEqual(seen, [(49, 49, 1), (17, 17, 1), (2, 2, 1), (6, 6, 1), (6, 7, 1), (1, 1, 2)])
        # Every enumerated IMA/MS ADPCM standard format is decodable by the
        # stream API (query open) and describes itself consistently.
        lib.acmFormatEnumA.argtypes = [H, C.POINTER(Fmt), C.CFUNCTYPE(C.c_int, H, C.POINTER(Fmt), H, U), H, U]
        lib.acmStreamOpen.argtypes = [C.POINTER(H), H, P, P, P, H, H, U]
        lib.acmFormatSuggest.argtypes = [H, P, P, U, U]
        FmtCB = C.CFUNCTYPE(C.c_int, H, C.POINTER(Fmt), H, U)
        for tag, count in ((49, 4), (17, 8), (2, 8), (6, 8), (7, 8), (1, 16)):
            found = []
            wave = C.create_string_buffer(64)
            C.memmove(wave, tag.to_bytes(2, 'little'), 2)
            def collect(d, p, u, f, found=found):
                found.append((bytes(C.string_at(p.contents.format, 50)), p.contents.name))
                return 1
            fcb = FmtCB(collect)
            f = Fmt(size=152, format=C.cast(wave, P), format_size=64)
            self.assertEqual(lib.acmFormatEnumA(0, C.byref(f), fcb, 0, 0x10000), 0)
            self.assertEqual(len(found), count)
            for fmt, name in found:
                src = C.create_string_buffer(fmt, 64)
                dst = C.create_string_buffer(64)
                self.assertEqual(lib.acmFormatSuggest(0, src, dst, 18, 0), 0, name)
                self.assertEqual(lib.acmStreamOpen(None, 0, src, dst, None, 0, 0, 1), 0, name)
                self.assertRegex(name.decode(), r'^\d+\.\d{3} kHz, (0|4|8|16) Bit, (Mono|Stereo)$')
        # CONVERT from IMA 22.05 kHz mono reaches only PCM16 at that layout.
        ima = bytes(F.wav_adpcm(17, 1, 22050, 256, 1)[0][20:40])
        src = C.create_string_buffer(ima, 64)
        found = []
        fcb = FmtCB(lambda d, p, u, f2: found.append(bytes(C.string_at(p.contents.format, 16))) or 1)
        f = Fmt(size=152, format=C.cast(src, P), format_size=64)
        self.assertEqual(lib.acmFormatEnumA(0, C.byref(f), fcb, 0, 0x100000), 0)
        self.assertEqual([x[:4] + x[12:16] for x in found], [bytes((1, 0, 1, 0)) + bytes((2, 0, 16, 0))])

        # PCM converter: 8-bit stereo 11025 -> 16-bit mono 22050, oracle:
        # out[n] = mean(src[floor(n * 11025 / 22050)]), 8-bit as (v-128)*256.
        import struct
        def wave(ch, rate, bits):
            align = ch * bits // 8
            return struct.pack('<HHIIHHH', 1, ch, rate, rate * align, align, bits, 0)
        src_fmt, dst_fmt = wave(2, 11025, 8), wave(1, 22050, 16)
        data = bytes((i * 7 + 3) & 255 for i in range(2 * 301))
        frames = len(data) // 2
        def oracle(n_out):
            out = []
            for n in range(n_out):
                k = n * 11025 // 22050
                l, r = (data[2 * k] - 128) * 256, (data[2 * k + 1] - 128) * 256
                out.append(int((l + r) / 2))
            return struct.pack('<%dh' % n_out, *out)
        h = H()
        self.assertEqual(lib.acmStreamOpen(C.byref(h), 0, src_fmt, dst_fmt, None, 0, 0, 0), 0)
        size = U()
        lib.acmStreamSize.argtypes = [H, U, C.POINTER(U), U]
        self.assertEqual(lib.acmStreamSize(h, len(data), C.byref(size), 0), 0)
        self.assertEqual(size.value, frames * 2 * 2)

        class Header(C.Structure):
            _pack_ = 1
            _fields_ = [('size', U), ('status', U), ('user', H), ('src', P), ('src_len', U), ('src_used', U),
                        ('src_user', H), ('dst', P), ('dst_len', U), ('dst_used', U), ('dst_user', H),
                        ('reserved', U * 10)]
        for proc in ('acmStreamPrepareHeader', 'acmStreamConvert', 'acmStreamUnprepareHeader'):
            getattr(lib, proc).argtypes = [H, C.POINTER(Header), U]
        produced = b''
        for part in (data[:2 * 100], data[2 * 100:]):  # split: phase continuity
            sbuf = C.create_string_buffer(part, len(part))
            dbuf = C.create_string_buffer(4096)
            hd = Header(size=C.sizeof(Header), src=C.addressof(sbuf), src_len=len(part), dst=C.addressof(dbuf),
                        dst_len=4096)
            self.assertEqual(lib.acmStreamPrepareHeader(h, C.byref(hd), 0), 0)
            self.assertEqual(lib.acmStreamConvert(h, C.byref(hd), 0), 0)
            self.assertEqual(hd.src_used, len(part))
            produced += dbuf.raw[:hd.dst_used]
            self.assertEqual(lib.acmStreamUnprepareHeader(h, C.byref(hd), 0), 0)
        self.assertEqual(produced, oracle(frames * 2))
        self.assertEqual(lib.acmStreamClose(h, 0), 0)
        # acmFormatSuggest honours requested PCM fields for a PCM source.
        dst = C.create_string_buffer(struct.pack('<HHIIHHH', 1, 2, 44100, 0, 0, 16, 0), 18)
        self.assertEqual(lib.acmFormatSuggest(0, src_fmt, dst, 18, 0x20000 | 0x40000 | 0x80000), 0)
        self.assertEqual(struct.unpack('<HHIIHH', dst.raw[:16]), (1, 2, 44100, 176400, 4, 16))

    def test_avi_sample_time_conversion(self):
        lib = self.codec_library()
        P = C.c_void_p
        data = (self.fixtures / 'clip-pcm.avi').read_bytes()
        buf = C.create_string_buffer(data, len(data))
        lib.test_file.argtypes = [P, C.c_uint32]
        lib.test_file(buf, len(data))
        f, v = P(), P()
        lib.AVIFileOpenA.argtypes = [C.POINTER(P), C.c_char_p, C.c_uint32, P]
        lib.AVIFileGetStream.argtypes = [P, C.POINTER(P), C.c_uint32, C.c_int32]
        for name in ('AVIStreamSampleToTime', 'AVIStreamTimeToSample'):
            getattr(lib, name).argtypes = [P, C.c_int32]
            getattr(lib, name).restype = C.c_int32
        lib.AVIFileRelease.argtypes = lib.AVIStreamRelease.argtypes = [P]
        self.assertEqual(lib.AVIFileOpenA(C.byref(f), b'clip.avi', 0, None), 0)
        self.assertEqual(lib.AVIFileGetStream(f, C.byref(v), int.from_bytes(b'vids', 'little'), 0), 0)
        # 15 frames per second (dwScale 1, dwRate 15), six frames.
        for sample, ms in ((0, 0), (3, 200), (6, 400), (99, 400), (-5, 0)):
            self.assertEqual(lib.AVIStreamSampleToTime(v, sample), ms)
        for ms, sample in ((0, 0), (250, 3), (266, 3), (267, 4), (5000, 6)):
            self.assertEqual(lib.AVIStreamTimeToSample(v, ms), sample)
        self.assertEqual(lib.AVIStreamTimeToSample(v, -1), -1)
        self.assertEqual(lib.AVIStreamSampleToTime(None, 1), -1)
        lib.AVIStreamRelease(v)
        lib.AVIFileRelease(f)

    def test_avi_fixed_audio_samples_and_index_bounds(self):
        import struct
        lib = self.codec_library()
        P, I, U = C.c_void_p, C.c_int32, C.c_uint32
        for name in ('AVIFileRelease', 'AVIStreamRelease'):
            getattr(lib, name).argtypes = [P]
        lib.test_file.argtypes = [P, U]
        lib.AVIFileOpenA.argtypes = [C.POINTER(P), C.c_char_p, U, P]
        lib.AVIFileGetStream.argtypes = [P, C.POINTER(P), U, I]
        lib.AVIStreamLength.argtypes = [P]
        lib.AVIStreamInfoA.argtypes = [P, P, I]
        lib.AVIStreamRead.argtypes = [P, I, I, P, I, C.POINTER(I), C.POINTER(I)]

        def opened(data):
            raw = C.create_string_buffer(data, len(data))
            lib.test_file(raw, len(data))
            f = P()
            result = lib.AVIFileOpenA(C.byref(f), b'authored.avi', 0, None)
            return raw, f, result

        original, _, pcm = F.avi_clip(audio='pcm')
        # Relative and absolute idx1 offsets must describe the same samples.
        variants = [original, F.avi_index(original[:original.index(b'idx1')], True)]
        # Restore RIFF size after removing idx1 for the unindexed case.
        bare = bytearray(original[:original.index(b'idx1')])
        struct.pack_into('<I', bare, 4, len(bare) - 8)
        variants.append(bytes(bare))
        # Interleave grouped into LIST rec, indexed both as a list and as
        # individual chunks. Offsets still originate at the movi FOURCC.
        origin = original.index(b'movi')
        end = origin + struct.unpack_from('<I', original, origin - 4)[0]
        record = F.chunk(b'LIST', b'rec ' + original[origin+4:end])
        entries = bytearray(original[end+8:])
        for at in range(0, len(entries), 16):
            struct.pack_into('<I', entries, at+8, struct.unpack_from('<I', entries, at+8)[0] + 12)
        entries = struct.pack('<4sIII', b'rec ', 1, 4, len(record)-8) + entries
        variants.append(F.chunk(b'RIFF', original[8:origin-8] + F.chunk(b'LIST', b'movi' + record) +
                                F.chunk(b'idx1', entries)))
        for data in variants:
            raw, f, result = opened(data)
            self.assertEqual(result, 0)
            stream = P()
            self.assertEqual(lib.AVIFileGetStream(f, C.byref(stream), int.from_bytes(b'auds', 'little'), 0), 0)
            try:
                self.assertEqual(lib.AVIStreamLength(stream), len(pcm) // 2)
                info = C.create_string_buffer(140)
                self.assertEqual(lib.AVIStreamInfoA(stream, info, 140), 0)
                self.assertEqual(struct.unpack_from('<I', info, 32)[0], len(pcm) // 2)
                # Seek inside a chunk and cross into the next interleave.
                for start, count, cap, want_samples in ((1460, 20, 40, 20),
                                                        (1, 3000, 14, 7),
                                                        (len(pcm)//2-2, 99, 198, 2),
                                                        (5, -1, 4096, 1465),
                                                        (0, 0, 0, 0)):
                    out = C.create_string_buffer(max(cap, 1))
                    nb, ns = I(), I()
                    self.assertEqual(lib.AVIStreamRead(stream, start, count, out, cap, C.byref(nb), C.byref(ns)), 0)
                    self.assertEqual((nb.value, ns.value), (want_samples * 2, want_samples))
                    self.assertEqual(out.raw[:nb.value], pcm[start*2:(start+want_samples)*2])
                nb, ns = I(), I()
                self.assertNotEqual(lib.AVIStreamRead(stream, 0, 1, C.create_string_buffer(1), 1,
                                                      C.byref(nb), C.byref(ns)), 0)
                self.assertEqual((nb.value, ns.value), (0, 0))
            finally:
                lib.AVIStreamRelease(stream)
            self.assertEqual(lib.AVIFileGetStream(f, C.byref(stream), int.from_bytes(b'vids', 'little'), 0), 0)
            try:
                first = F.video_frame(0)[0]
                out = C.create_string_buffer(len(first))
                nb, ns = I(), I()
                self.assertEqual(lib.AVIStreamRead(stream, 0, 6, out, len(out), C.byref(nb), C.byref(ns)), 0)
                self.assertEqual((nb.value, ns.value, out.raw), (len(first), 1, first))
            finally:
                lib.AVIStreamRelease(stream)
                lib.AVIFileRelease(f)

        index = original.index(b'idx1')
        mutations = []
        for offset, value in ((index+4, 15), (index+8, 0x63643039),  # fractional entry, invalid stream
                              (index+16, 0xffffffff), (index+20, 0xffffffff)):
            bad = bytearray(original)
            struct.pack_into('<I', bad, offset, value)
            mutations.append(bad)
        # An index pointing into a payload, and duplicate/out-of-order entries.
        bad = bytearray(original)
        struct.pack_into('<I', bad, index+16, 5)
        mutations.append(bad)
        bad = bytearray(original)
        bad[index+24:index+40] = bad[index+8:index+24]
        mutations.append(bad)
        for data in mutations:
            raw, f, result = opened(bytes(data))
            if f:
                lib.AVIFileRelease(f)
            self.assertNotEqual(result, 0)

    def test_avi_fuzz(self):
        exe = self.avi_program()
        p = subprocess.run([str(exe), str(self.fixtures), 'unused', '3000'], capture_output=True, text=True,
                           timeout=900, env=env())
        self.assertEqual(p.returncode, 0, p.stdout + p.stderr)
        self.assertIn('PASS AVI fuzz', p.stdout)

    def test_pe_store_exports_imports_coverage_and_i686(self):
        import json
        import sys
        sys.path.insert(0, str(ROOT))
        from scripts.win32 import builtins, census, codecs, stubs
        out = OUT / 'store'
        manifest = builtins.build(out)
        stubs.verify_store(manifest)
        store = json.loads(manifest.read_text())
        exports = {d['name']: {n for e in census.inspect((out / d['path']).read_bytes())['exports'] for n in e['names']}
                   for d in store['dlls']}
        self.assertEqual(exports['mciavi32.dll'], {'CiukiMciDriver'})
        self.assertTrue({'CiukiMciThreadCleanup', 'mciSendStringA', 'mciSendStringW', 'mciSendCommandA', 'mciSendCommandW', 'mciGetDeviceIDA',
                         'mciGetDeviceIDW', 'mciGetErrorStringA', 'mciGetErrorStringW', 'mciGetCreatorTask',
                         'mciSetYieldProc', 'mciGetYieldProc', 'mciExecute', 'midiStreamOpen'} <= exports['winmm.dll'])
        for dll in ('winmm.dll', 'mciavi32.dll', 'msvfw32.dll', 'msacm32.dll', 'avifil32.dll'):
            for imported in census.inspect((out / dll).read_bytes())['imports']:
                for symbol in imported.get('symbols', []):
                    self.assertIn(symbol, exports[imported['dll'].lower()], dll)
        # Codec images keep importing kernel32 (and msvfw32); GDI, USER and
        # MCI entry points are bound by name at first use: those names must
        # be exported by the store and present in the image.
        image = (out / 'msvfw32.dll').read_bytes()
        for dll, names in codecs.BOUND.items():
            for name in names:
                self.assertIn(name, exports[dll])
                self.assertIn(name.encode() + b'\0', image)
        inventory = {d['name']: d['coverage'] for d in json.loads((out / 'codecs-inventory.json').read_text())['dlls']}
        implemented = {'msvfw32.dll': ('ICInfo', 'MCIWndCreateA', 'MCIWndCreateW', 'MCIWndCreate',
                                       'MCIWndRegisterClass', 'DrawDibOpen', 'DrawDibBegin', 'DrawDibDraw',
                                       'DrawDibEnd', 'DrawDibClose', 'ICDecompress', 'ICSendMessage', 'ICOpen'),
                       'msacm32.dll': ('acmDriverDetailsA', 'acmDriverDetailsW', 'acmFormatTagEnumA',
                                       'acmFormatEnumA', 'acmFormatDetailsA', 'acmFormatTagDetailsA',
                                       'acmStreamOpen', 'acmStreamConvert', 'acmDriverEnum'),
                       'avifil32.dll': ('AVIStreamSampleToTime', 'AVIStreamTimeToSample', 'AVIStreamGetFrame',
                                        'AVIFileOpenA', 'AVIStreamRead')}
        for dll, names in implemented.items():
            for name in names:
                self.assertEqual(inventory[dll][name], 'implemented', dll + ' ' + name)
        census_winmm = json.loads((out / 'winmm.dll-coverage.json').read_text())
        # fx-w32exports: plus the Windows 98 MMIO names that stay typed W21 stubs.
        from scripts.win32 import win98_exports
        self.assertEqual({k for k, v in census_winmm.items() if v != 'implemented'},
                         {'#2'} | {n for n, c in win98_exports.WINMM.items() if c != win98_exports.IMPL})
        required = stubs.imports((ROOT / 'docs/design/research/win32-layer-2026-10-14.md').read_text())
        for name in required['msvfw32.dll']:
            self.assertEqual(inventory['msvfw32.dll'][name], 'implemented')
        for dll in ('mciavi32.dll', 'winmm.dll', 'msvfw32.dll', 'msacm32.dll', 'avifil32.dll'):
            text = subprocess.run(['llvm-objdump', '-d', str(out / dll)], capture_output=True, text=True,
                                  check=True).stdout
            self.assertNotRegex(text, r'\b(?:xmm\d|mm[0-7])\b', dll)

    # fx-gap61 w32r4: Windows 98 WINMM functions ported from Wine 10.0 (docs/validation/fx-gap61-w32r4-ports.md).
    def test_w32r4_midi_mci_driver_services(self):
        exe = compile_program('w32r4-winmm', [HERE / 'w32r4_winmm_test.c', *MCI_SOURCES, AUDIO / 'mcicmd.c'])
        stdout, trace = self.run_harness(exe, 'w32r4-winmm')
        self.assertIn('PASS fx-gap61 w32r4 WINMM driver, MCI and MIDI ports', stdout)
        for part in ('mciLoadCommandResource/mciFreeCommandResource', 'midiOutMessage/midiInMessage',
                     'midiStreamPosition', 'mciGetDriverData/mciSetDriverData/mciDriverNotify/mciDriverYield'):
            self.assertIn('TRACE w32r4 ' + part, stdout)
        self.assertIn('NOTIFY t=', trace)  # mciDriverNotify reached the MM_MCINOTIFY path

    def test_w32r4_mmio_io_procedures(self):
        exe = compile_program('w32r4-mmio', [HERE / 'w32r4_mmio_test.c', ROOT / 'sdk/win32/services/bytes.c'])
        p = subprocess.run([str(exe)], capture_output=True, text=True, timeout=120, env=env())
        self.assertEqual(p.returncode, 0, p.stdout + p.stderr)
        self.assertIn('PASS fx-gap61 w32r4 MMIO I/O procedures, buffers, messages and renames', p.stdout)

    def test_w32r4_driver_callback_and_flags(self):
        exe = compile_program('w32r4-driver', [HERE / 'w32r4_driver_test.c'])
        p = subprocess.run([str(exe)], capture_output=True, text=True, timeout=120, env=env())
        self.assertEqual(p.returncode, 0, p.stdout + p.stderr)
        self.assertIn('PASS fx-gap61 w32r4 DriverCallback and GetDriverFlags', p.stdout)

    def test_midi_and_mci_string_fuzz(self):
        exe = compile_program('mci-fuzz', [HERE / 'mci_fuzz.c', *MCI_SOURCES])
        p = subprocess.run([str(exe), str(self.fixtures), '20000'], capture_output=True, text=True,
                           timeout=600, env=env())
        self.assertEqual(p.returncode, 0, p.stdout + p.stderr)
        self.assertIn('PASS MCI fuzz', p.stdout)


if __name__ == '__main__':
    unittest.main()
