"""fx-hlreturn: display state changes of an accelerated program (T23 trial
hl184.log), on production USER, GDI and DirectDraw.

Each case runs on every offer the display families make to the presenter and
must fail on the directive's base tree (except `bounded` and `erase`, what the
new paint hold must not change). The base run models the base's OpenGL runtime too: its Mesa path
did not report a full-screen frame to USER (CIUKI_HLRETURN_UNREPORTED; the
report itself is checked in every Mesa family's WGL suite,
tests/host/mesa_presented.h). The cases of round 2 are compared with the merge
of round 1, whose runtime reports its frames, and those of round 3 with round
2 (da57b256a), those of round 4 with round 3 (165398c73). Where a case names a check, the base must fail at that check
(review r2, finding 4: a case proves its own item). Every build links the
production DirectInput engine (round 3, the dinput case), and so does the
round 3 and round 4 comparison builds.
CIUKI_HLRETURN_SKIP_BASE=1 runs only the fixed tree."""
import os
import subprocess
import unittest

from tests.host.test_hlmenu5 import no_core, old_sources, user_env
from tests.host.win32.test_gdi32 import ROOT

OUT = ROOT / 'build/codex/hlreturn'
BASE = 'f9804afd0'
ROUND2_BASE = 'b294fdf90'  # round 1 merged; its OpenGL runtime reports its frames
ROUND3_BASE = 'da57b256a'  # round 2
ROUND4_BASE = '165398c73'  # round 3 merged
DINPUT = [ROOT/'sdk/win32/input/directinput.c', ROOT/'sdk/win32/input/formats.c',
          ROOT/'tests/host/play_observer_bridge.c', ROOT/'tests/host/win32/user32/hlreturn_dinput.c']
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
# Round 2 (review follow-ups): the same, against the merge of round 1; the
# third item, where present, is the check the base must fail at.
ROUND2 = {
    'restack': (OFFERS, (16, 32)),
    'escape': (OFFERS, (16, 32)),
    'activate': (OFFERS, (16,)),
    'normal': (OFFERS, (16,), 'hr_count(shown,WM_ACTIVATEAPP,1,0)==1'),
    'refused': (OFFERS, (16,), 'asked[1]'),
}
# Round 3 (review r2): against round 2.
ROUND3 = {
    'dinput': (OFFERS, (16,), 'early_hr==0'),
    'activate': (OFFERS, (16,), 'GetForegroundWindow()==w'),
    'foreground': (OFFERS, (16,), '!app'),
    'refused': (OFFERS, (16,), 'app_off[0]==1'),
    'risen': (OFFERS, (16, 32), 'first && again'),
    # Round 4, finding 6: allowed at SetCooperativeLevel, refused at
    # SetDisplayMode; round 2 left the program active and topmost.
    'modefail': (OFFERS, (16,), 'app_off==1 && inactive==1'),
}
# Round 4 (review r3): against the merge of round 3.
ROUND4 = {
    'appacquire': (OFFERS, (16,), 'hr_app_state && hr_app_foreground'),
    'initacquire': (OFFERS, (16,), 'acquired==0'),
    'fgwait': (OFFERS, (16,), 'turns==0'),
    'once': (OFFERS, (16,), 'hr_count(w,WM_ACTIVATE,1,0)==1'),
    'reachable': (OFFERS, (16,), 'IsWindowVisible(w) && flashes==1'),
    'modefail': (OFFERS, (16,), 'IsWindowVisible(w) && hr_flashes==1'),
    'notice': (OFFERS, (16,), 'app_off==1'),
    'requery': (OFFERS, (16,), 'GetActiveWindow()==box'),
}


def round4_sources():
    """Round 3's paint.c called the key pass entries round 4 replaced by a
    scoped pass; today's internal.h no longer declares them."""
    result = old_sources(UNITS, ROUND4_BASE)
    paint = result[ROOT/'sdk/win32/user32/paint.c']
    text = paint.read_text()
    if 'u32_display_keys_open(' in text:
        head = text.index('\n', text.index('#include "'))+1
        paint.write_text(text[:head]+'const struct u32_window *u32_display_keys_open(UINT *above);\n'
                         'void u32_display_keys_close(void);\n'+text[head:])
    return result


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
        cls.fixed = build_fixture(OUT/'fixed', extra_sources=DINPUT)
        cls.base = cls.round2 = cls.round3 = cls.round4 = None
        if not os.environ.get('CIUKI_HLRETURN_SKIP_BASE'):
            cls.base = build_fixture(OUT/'base', substitute=old_sources(UNITS, BASE))
            cls.round2 = build_fixture(OUT/'round2-base', substitute=old_sources(UNITS, ROUND2_BASE))
            cls.round3 = build_fixture(OUT/'round3-base', extra_sources=DINPUT,
                                       substitute=old_sources(UNITS, ROUND3_BASE))
            cls.round4 = build_fixture(OUT/'round4-base', extra_sources=DINPUT, substitute=round4_sources())

    def matrix(self, case, cases=CASES, base='base', unreported=True):
        red, depths = cases[case][:2]
        where = cases[case][2] if len(cases[case]) > 2 else None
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
                            if where:
                                self.assertIn('USER CHECK', text)
                                self.assertIn(where, text.split('USER CHECK')[-1].splitlines()[0])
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
for _case in ROUND3:
    setattr(ReturnTests, 'test_round3_'+_case,
            lambda self, c=_case: self.matrix(c, ROUND3, 'round3', unreported=False))
for _case in ROUND4:
    setattr(ReturnTests, 'test_round4_'+_case,
            lambda self, c=_case: self.matrix(c, ROUND4, 'round4', unreported=False))


if __name__ == '__main__':
    unittest.main()
