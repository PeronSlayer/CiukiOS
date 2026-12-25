"""fx-gtad3d round 3, item 1: an intro movie played through MCI into a child
window of a full-screen OpenGL window that holds the display lease (T23 boot
187, pid 50: movies\\Logo.mpg through DirectShow, black for 25 s).

Production USER, gdi32 and DirectDraw (the fx-hlreturn harness, one screen
model per display offer: heap, primary, late, ram), with the production
mciavi32 "avivideo" driver, avifil32 (MPEG-1 through ActiveMovie), the ICM
decoders and DrawDib (tests/host/win32/user32/movie_mci.c,
gtad3d_movie_test.inc). Each case must fail on the round 2 base (0d59c368a,
the directive's base): there the movie never reached the screen.
CIUKI_GTAD3D_SKIP_BASE=1 runs only the fixed tree."""
# SPDX-License-Identifier: LGPL-2.1-or-later
import os
import struct
import subprocess
import unittest

from tests.host.test_hlmenu5 import no_core, old_sources, user_env
from tests.host.win32.test_gdi32 import ROOT
from tests.host.win32.test_hlreturn import DINPUT, OFFERS
from tests.host.win32.media import fixtures as media
from tests.host.win32.codecs import active_fixtures as active

OUT = ROOT / 'build/host/win32/gtad3d-movie'
BASE = '0d59c368a'
UNITS = ('sdk/win32/user32/display.c',)
CODECS = ROOT / 'sdk/win32/codecs'  # windef.h of the Wine decoders (as test_media.py)
MOVIE = [ROOT / 'tests/host/win32/user32/movie_mci.c', ROOT / 'sdk/win32/audio/mciavi.c',
         *[ROOT / 'sdk/win32/codecs' / n for n in ('avi.c', 'active_movie.c', 'vcm.c', 'video.c', 'drawdib.c')]]
CASES = ('movie', 'movie-child', 'movie-after', 'movie-box')
DEPTHS = (16, 32)


def video_only_avi(frames=6, width=32, height=16):
    """media.avi_clip without its sound stream: 'vids' MS Video 1, 8-bit grey
    palette, 15 frames per second, old-style index."""
    palette = b''.join(bytes((i, i, i, 0)) for i in range(256))
    vfmt = struct.pack('<IiiHHIIiiII', 40, width, height, 1, 8, int.from_bytes(b'CRAM', 'little'),
                       0, 0, 0, 256, 0) + palette
    vstrh = struct.pack('<4s4sIHHIIIIIIIIhhhh', b'vids', b'msvc', 0, 0, 0, 0, 1, 15, 0, frames,
                        0, 0, 0, 0, 0, width, height)
    avih = struct.pack('<IIIIIIIIII4I', 66667, 0, 0, 0x10, frames, 0, 1, 0, width, height, 0, 0, 0, 0)
    hdrl = b'hdrl' + media.chunk(b'avih', avih) + \
        media.chunk(b'LIST', b'strl' + media.chunk(b'strh', vstrh) + media.chunk(b'strf', vfmt))
    movi = b'movi' + b''.join(media.chunk(b'00dc', media.video_frame(f, width, height)[0])
                              for f in range(frames))
    riff = media.chunk(b'RIFF', b'AVI ' + media.chunk(b'LIST', hdrl) + media.chunk(b'LIST', movi))
    return media.avi_index(riff)


def run(binary, case, offer, bpp):
    env = dict(user_env(), CIUKI_HLRETURN_ONLY=case, CIUKI_HLRETURN_OFFER=offer,
               CIUKI_HLRETURN_BPP=str(bpp), CIUKI_MOVIE_DIR=str(OUT / 'movies'))
    p = subprocess.run([str(binary)], env=env, capture_output=True, text=True, errors='replace',
                       timeout=180, preexec_fn=no_core)
    lines = [l for l in (p.stdout + p.stderr).splitlines()
             if l.startswith(('TRACE fx-gtad3d', 'PASS fx-hlreturn', 'USER CHECK', 'gtad3d-movie:'))
             or 'CHECK' in l or 'ERROR' in l]
    return p.returncode, '\n'.join(lines[-8:])


class MovieTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        from tests.host.win32.user32.test_user32 import build_fixture
        (ROOT / 'build/host/win32/user32').mkdir(parents=True, exist_ok=True)
        movies = OUT / 'movies'
        movies.mkdir(parents=True, exist_ok=True)
        (movies / 'logo.mpg').write_bytes(active.mpeg())
        (movies / 'clip.avi').write_bytes(video_only_avi())
        cls.fixed = build_fixture(OUT / 'fixed', extra_sources=[*DINPUT, *MOVIE], extra_includes=[CODECS])
        cls.base = None
        if not os.environ.get('CIUKI_GTAD3D_SKIP_BASE'):
            cls.base = build_fixture(OUT / 'base', extra_sources=[*DINPUT, *MOVIE], extra_includes=[CODECS],
                                     substitute=old_sources(UNITS, BASE))

    def matrix(self, case):
        for offer in OFFERS:
            for bpp in DEPTHS:
                with self.subTest(case=case, offer=offer, bpp=bpp):
                    code, text = run(self.fixed, case, offer, bpp)
                    print('fixed', text, flush=True)
                    self.assertEqual(code, 0, text)
                    self.assertIn(f'PASS fx-hlreturn {case} offer={offer}', text)
                    if case != 'movie-box':
                        self.assertRegex(text, r'TRACE fx-gtad3d movie around .* changed=0 black=0')
                    if self.base:
                        code, text = run(self.base, case, offer, bpp)
                        print('base rejected', text, flush=True)
                        self.assertNotEqual(code, 0, text)
                        self.assertIn('never reached the screen', text)


for _case in CASES:
    setattr(MovieTests, 'test_' + _case.replace('-', '_'), lambda self, c=_case: self.matrix(c))


if __name__ == '__main__':
    unittest.main()
