"""fx-hlreturn: display state changes of an accelerated program (T23 trial
hl184.log), on production USER, GDI and DirectDraw.

Each case runs on every offer the display families make to the presenter and
must fail on the directive's base tree (except `bounded` and `erase`, what the
new paint hold must not change). The base run models the base's OpenGL runtime too: its Mesa path
did not report a full-screen frame to USER (CIUKI_HLRETURN_UNREPORTED; the
report itself is checked in every Mesa family's WGL suite,
tests/host/mesa_presented.h). The cases of round 2 are compared with the merge
of round 1, whose runtime reports its frames. CIUKI_HLRETURN_SKIP_BASE=1 runs
only the fixed tree."""
import os
import subprocess
import unittest

from tests.host.test_hlmenu5 import no_core, old_sources, user_env
from tests.host.win32.test_gdi32 import ROOT

OUT = ROOT / 'build/codex/hlreturn'
BASE = 'f9804afd0'
ROUND2_BASE = 'b294fdf90'  # round 1 merged; its OpenGL runtime reports its frames
UNITS = ('sdk/win32/user32/display.c', 'sdk/win32/user32/paint.c',
         'sdk/win32/user32/input.c', 'sdk/win32/ddraw/native.c', 'sdk/win32/ddraw/device.c',
         'sdk/win32/ddraw/surface.c')
OFFERS = ('heap', 'primary', 'late', 'ram')
# case: (offers the base tree fails on, depths)
CASES = {
    'load': (OFFERS, (16, 32)),
    'box': (('late',), (16, 32)),
    'play': (OFFERS, (16,)),
    'back': (OFFERS, (16, 32)),
    'show': (('heap', 'primary'), (16, 32)),
    'return': (OFFERS, (16, 32)),
    'launch': (OFFERS, (16, 32)),
    'hidden': (OFFERS, (16,)),
    'pieces': (OFFERS, (16, 32)),
    'bounded': ((), (16,)),
    'erase': ((), (16,)),
    'stopped': (OFFERS, (16,)),
}
# Round 2 (review follow-ups): the same, against the merge of round 1.
ROUND2 = {
    'restack': (OFFERS, (16, 32)),
    'escape': (OFFERS, (16, 32)),
    'activate': (OFFERS, (16,)),
    'normal': (OFFERS, (16,)),
    'refused': (OFFERS, (16,)),
}


def run(binary, case, offer, bpp, unreported=False):
    env = dict(user_env(), CIUKI_HLRETURN_ONLY=case, CIUKI_HLRETURN_OFFER=offer, CIUKI_HLRETURN_BPP=str(bpp))
    if unreported:
        env['CIUKI_HLRETURN_UNREPORTED'] = '1'
    p = subprocess.run([str(binary)], env=env, capture_output=True, text=True, errors='replace',
                       timeout=120, preexec_fn=no_core)
    lines = [l for l in (p.stdout+p.stderr).splitlines()
             if l.startswith(('TRACE fx-hlreturn', 'PASS fx-hlreturn', 'USER CHECK', 'hlreturn:')) or 'CHECK' in l or 'ERROR' in l]
    return p.returncode, '\n'.join(lines[-6:])


class ReturnTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        from tests.host.win32.user32.test_user32 import build_fixture
        (ROOT/'build/host/win32/user32').mkdir(parents=True, exist_ok=True)
        cls.fixed = build_fixture(OUT/'fixed')
        cls.base = None
        if not os.environ.get('CIUKI_HLRETURN_SKIP_BASE'):
            cls.base = build_fixture(OUT/'base', substitute=old_sources(UNITS, BASE))
        cls.round2 = None
        if not os.environ.get('CIUKI_HLRETURN_SKIP_BASE'):
            cls.round2 = build_fixture(OUT/'round2-base', substitute=old_sources(UNITS, ROUND2_BASE))

    def matrix(self, case, cases=CASES, base='base', unreported=True):
        red, depths = cases[case]
        base = getattr(self, base)
        for offer in OFFERS:
            for bpp in depths:
                with self.subTest(case=case, offer=offer, bpp=bpp):
                    code, text = run(self.fixed, case, offer, bpp)
                    print('fixed', text, flush=True)
                    self.assertEqual(code, 0)
                    self.assertIn(f'PASS fx-hlreturn {case} offer={offer}', text)
                    if base:
                        code, text = run(base, case, offer, bpp, unreported=unreported)
                        if offer in red:
                            print('base rejected', text, flush=True)
                            self.assertNotEqual(code, 0)
                        else:
                            self.assertEqual(code, 0, text)


    def test_unreported_frame(self):
        """Control: without the renderer's report the fixed USER, too, repairs
        its own picture over the game when the menu comes back."""
        for offer in OFFERS:
            code, text = run(self.fixed, 'back', offer, 16, unreported=True)
            self.assertNotEqual(code, 0)
            self.assertRegex(text, r'wrong_pixels=[1-9]')
        print('PASS fx-hlreturn control: an unreported renderer frame is overwritten on every offer', flush=True)


for _case in CASES:
    setattr(ReturnTests, 'test_'+_case, lambda self, c=_case: self.matrix(c))
for _case in ROUND2:
    setattr(ReturnTests, 'test_round2_'+_case,
            lambda self, c=_case: self.matrix(c, ROUND2, 'round2', unreported=False))


if __name__ == '__main__':
    unittest.main()
