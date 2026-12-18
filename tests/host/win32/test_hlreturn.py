"""fx-hlreturn: display state changes of an accelerated program (T23 trial
hl184.log), on production USER, GDI and DirectDraw.

Each case runs on every offer the display families make to the presenter and
must fail on the directive's base tree (except `bounded` and `erase`, what the
new paint hold must not change). The base run models the base's OpenGL runtime too: its Mesa path
did not report a full-screen frame to USER (CIUKI_HLRETURN_UNREPORTED; the
report itself is checked in every Mesa family's WGL suite,
tests/host/mesa_presented.h). The cases of round 2 are compared with the merge
of round 1, whose runtime reports its frames, and those of round 3 with round
2 (da57b256a), those of round 4 with round 3 (165398c73), those of round 5 with
round 4 (fa6113412), those of round 6 with round 5 (e2bfe2ffd), those of round 7 with round 6 (783da6cc0). Where a case names a check, the base must fail at that check
(review r2, finding 4: a case proves its own item). Every build links the
production DirectInput engine (round 3, the dinput case), and so do the
round 3 to 7 comparison builds. Each comparison build is made when a test
first needs it (round 5), so a run filtered to one round builds one base.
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
ROUND5_BASE = 'fa6113412'  # round 4
ROUND6_BASE = 'e2bfe2ffd'  # round 5
ROUND7_BASE = '783da6cc0'  # round 6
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
# Round 5 (review r4): against round 4. `stale` and `gone` are the review's
# missing cases, which round 4 already passes.
ROUND5 = {
    'lateallow': (OFFERS, (16,), 'hr_di_tries==2'),
    'relevel': (OFFERS, (16,), 'hr_di_tries==2'),
    'latenotice': (OFFERS, (16,), 'hr_di_tries==2'),
    'repeat': (OFFERS, (16,), '!repeat'),
    'shownfail': (OFFERS, (16,), 'app_off==1 && inactive==1 && !fg'),
    'primaryfail': (OFFERS, (16,), 'app_off==1 && inactive==1 && !fg'),
    'noticeonce': (OFFERS, (16,), 'n1==n0+1'),
    'dinoactive': (OFFERS, (16,), 'state!=0'),
    'diend': (OFFERS, (16,), 'mouse_state!=0 && released==1'),
    'ptrrelease': (OFFERS, (16,), 'released==1 && !held'),
    'reenter': (OFFERS, (16,), '!visible && !flashes'),
    'stale': ((), (16,)),
    'gone': ((), (16,)),
}
# Round 6 (review r5): against round 5. The base build takes messages.c from
# round 5 too, so its notice 5 is the round's own (review r5, section 4).
ROUND6 = {
    'showlate': (OFFERS, (16,), 'hr_di_tries==2 && hr_di_last==0'),
    'showclick': (OFFERS, (16,), 'hr_di_tries==2 && hr_di_last==0'),
    'noticerace': (OFFERS, (16,), 'hr_di_tries==2 && hr_di_last==0'),
    'lateallowreenter': (OFFERS, (16,), 'visible && active'),
    'relevelreenter': (OFFERS, (16,), 'IsWindowVisible(w) && w32_user_display_foreground()==U32_PTR(w)'),
    'lparam': (OFFERS, (16,), 'lp_off==0 && nc_off==0'),
    'ptrother': (OFFERS, (16,), 'released==1 && !held'),
    # The review's missing cases.
    'claimkeys': ((), (16,)),
    'renderer': ((), (16,)),
    # Item 3 (T23 trial boot 187): the show for the mode asks the desktop's
    # hold (DESK_V3_PLACE_MODE); the desktop side is test_round6_desktop.
    'modeshow': (OFFERS, (16, 32), 'modes==1 && !shows'),
}
# Round 7 (review r6): against round 6. USER, DirectDraw and the message wait
# of round 6 (messages.c and user32 desktop.c too: the idle end and the bit on
# a maximised window). The hold is modelled as the round-7 desktop keeps it
# (hlreturn_test.inc hr_r7_reply): a shown PLACE without DESK_V3_PLACE_MODE
# ends it. Round 6's USER sends DirectDraw's topmost band without the bit, so
# under that protocol its hold ends before the mode is asked for: the cases of
# the hold fail on it at 'hr_hold_at_lease' (the window held until its mode was
# asked for), before their own end rule. Those rules (SetDisplayMode's return,
# no end while a request is pending, none at a nested ChangeDisplaySettings)
# are proven against mutants of this tree instead (build/codex/hlreturn7-report.md).
# The desktop's own half is test_round7_desktop.
ROUND7 = {
    # Finding 2: a re-acquire inside the dormant release's wait is kept.
    'ptrreacquire': (OFFERS, (16,), 'u32_input_exclusive==w'),
    # Finding 3: the hold lasts until the mode's answer or SetDisplayMode's
    # return (a cached answer, a busy refusal USER does not retry), or until
    # the thread waits idle; maximised windows are held too.
    'holdcached': (OFFERS, (16,), 'hr_hold_at_lease && !hr_hold_open'),
    'holdbusy': (OFFERS, (16,), 'hr_hold_at_lease && !hr_hold_open'),
    'holdidle': (OFFERS, (16,), 'idle_end'),
    'holdmax': (OFFERS, (16,), 'max_modes && max_modes==hr_hold_bits'),
    # Held until the grant: a nested ChangeDisplaySettings (decision 1), a
    # loading game's PeekMessage polls, a SetDisplayMode nested while the
    # first request waits.
    'holdcds': (OFFERS, (16,), 'hr_hold_at_lease'),
    'holdpoll': (OFFERS, (16,), 'hr_hold_at_lease'),
    'holdnested': (OFFERS, (16,), 'hr_hold_at_lease'),
    # Finding 4: the synthetic pair names the window being activated.
    'synthlparam': (OFFERS, (16,), 'lp_off==U32_PTR(w) && nc_off==U32_PTR(w)'),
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


def round6_sources():
    """Round 5's USER: input.c and messages.c, which sent and read notice 5
    (U32_DISPLAY_NOTICE_BACKGROUND, removed from user_surface.h in round 6)."""
    result = old_sources(UNITS+('sdk/win32/user32/messages.c',), ROUND6_BASE)
    for name in ('sdk/win32/user32/input.c', 'sdk/win32/user32/messages.c'):
        path = result[ROOT/name]
        text = path.read_text()
        if 'U32_DISPLAY_NOTICE_BACKGROUND' in text and '#define U32_DISPLAY_NOTICE_BACKGROUND' not in text:
            head = text.rindex('\n', 0, text.rindex('#include "'))+1
            head = text.index('\n', head)+1
            path.write_text(text[:head]+'#ifndef U32_DISPLAY_NOTICE_BACKGROUND\n#define U32_DISPLAY_NOTICE_BACKGROUND 3\n'
                            '#endif\n'+text[head:])
    return result


def round7_sources():
    """Round 6's USER (display.c, input.c, messages.c, desktop.c) and
    DirectDraw (native.c, device.c)."""
    return old_sources(UNITS+('sdk/win32/user32/messages.c', 'sdk/win32/user32/desktop.c'), ROUND7_BASE)


def run(binary, case, offer, bpp, unreported=False):
    env = dict(user_env(), CIUKI_HLRETURN_ONLY=case, CIUKI_HLRETURN_OFFER=offer, CIUKI_HLRETURN_BPP=str(bpp))
    if unreported:
        env['CIUKI_HLRETURN_UNREPORTED'] = '1'
    p = subprocess.run([str(binary)], env=env, capture_output=True, text=True, errors='replace',
                       timeout=120, preexec_fn=no_core)
    lines = [l for l in (p.stdout+p.stderr).splitlines()
             if l.startswith(('TRACE fx-hlreturn', 'PASS fx-hlreturn', 'USER CHECK', 'hlreturn:')) or 'CHECK' in l or 'ERROR' in l]
    return p.returncode, '\n'.join(lines[-6:])


# The comparison builds: output directory, extra sources, substituted units.
BASES = {
    'base': lambda: ('base', (), old_sources(UNITS, BASE)),
    'round2': lambda: ('round2-base', (), old_sources(UNITS, ROUND2_BASE)),
    'round3': lambda: ('round3-base', DINPUT, old_sources(UNITS, ROUND3_BASE)),
    'round4': lambda: ('round4-base', DINPUT, round4_sources()),
    'round5': lambda: ('round5-base', DINPUT, old_sources(UNITS, ROUND5_BASE)),
    'round6': lambda: ('round6-base', DINPUT, round6_sources()),
    'round7': lambda: ('round7-base', DINPUT, round7_sources()),
}


class ReturnTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        from tests.host.win32.user32.test_user32 import build_fixture
        (ROOT/'build/host/win32/user32').mkdir(parents=True, exist_ok=True)
        cls.build_fixture = staticmethod(build_fixture)
        cls.fixed = build_fixture(OUT/'fixed', extra_sources=DINPUT)
        cls.bases = {}

    def base_fixture(self, name):
        if os.environ.get('CIUKI_HLRETURN_SKIP_BASE'):
            return None
        if name not in self.bases:
            out, extra, substitute = BASES[name]()
            self.bases[name] = self.build_fixture(OUT/out, extra_sources=list(extra), substitute=substitute)
        return self.bases[name]

    def matrix(self, case, cases=CASES, base='base', unreported=True):
        red, depths = cases[case][:2]
        where = cases[case][2] if len(cases[case]) > 2 else None
        base = self.base_fixture(base)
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


    def test_round6_desktop(self):
        """Item 3 (T23 trial boot 187), the desktop's half: a window shown for
        its display mode (DESK_V3_PLACE_MODE) stays out of the scene and of hit
        testing until the mode is answered, its activation is refused, it is
        hidden, or DESK_MODE_SHOW_NS passes (desktop/v3_test.c
        hlreturn_mode_show, production protocol.c/client.c/compositor.c). Round
        5's client.c has no hold: it takes the bit as a window state (4) and
        its next CONFIGURE is invalid (fake.c's parser stops it)."""
        from tests.host.desktop.test_v3 import build_fixture
        env = dict(os.environ, ASAN_OPTIONS='detect_leaks=0')
        fixed = build_fixture(OUT/'round6-desktop', env)
        result = subprocess.run([str(fixed), '--fglock-only'], env=env, capture_output=True, text=True,
                                errors='replace', timeout=120, preexec_fn=no_core)
        self.assertEqual(result.returncode, 0, (result.stdout+result.stderr)[-3000:])
        self.assertIn('PASS fx-hlreturn round 6 desktop:', result.stdout)
        print(result.stdout.splitlines()[-1], flush=True)
        if os.environ.get('CIUKI_HLRETURN_SKIP_BASE'):
            return
        old = old_sources(('apps/desktop/client.c',), ROUND6_BASE)   # with the hold's stub (test_hlmenu5)
        base = build_fixture(OUT/'round6-desktop-base', env, substitute=old)
        rejected = subprocess.run([str(base), '--fglock-only'], env=env, capture_output=True, text=True,
                                  errors='replace', timeout=120, preexec_fn=no_core)
        self.assertNotEqual(rejected.returncode, 0, rejected.stdout[-2000:])
        self.assertIn('Assertion', rejected.stderr)
        self.assertIn('PASS fx-hlreturn round 4 desktop:', rejected.stdout)
        self.assertNotIn('PASS fx-hlreturn round 6 desktop:', rejected.stdout)
        print('base rejected', [l for l in rejected.stderr.splitlines() if 'Assertion' in l][:1], flush=True)

    def test_round7_desktop(self):
        """Review r6, findings 1 and 3, the desktop's half (desktop/v3_test.c
        hlreturn_mode_show and hlreturn_mode_hold, production
        protocol.c/client.c/compositor.c): a held window enters the scene before
        its grant's restack (no black hold, no composition, the pointer kept,
        beside a visible window of the program too); a shown PLACE without the
        bit ends the hold; state 3 holds; a busy refusal keeps it; the CDS
        BORROW answers it. Round 6's client.c fails at the grant."""
        from tests.host.desktop.test_v3 import build_fixture
        env = dict(os.environ, ASAN_OPTIONS='detect_leaks=0')
        fixed = build_fixture(OUT/'round7-desktop', env)
        result = subprocess.run([str(fixed), '--fglock-only'], env=env, capture_output=True, text=True,
                                errors='replace', timeout=120, preexec_fn=no_core)
        self.assertEqual(result.returncode, 0, (result.stdout+result.stderr)[-3000:])
        self.assertIn('PASS fx-hlreturn round 6 desktop:', result.stdout)
        self.assertIn('PASS fx-hlreturn round 7 desktop:', result.stdout)
        print([l for l in result.stdout.splitlines() if 'round 7 desktop' in l], flush=True)
        if os.environ.get('CIUKI_HLRETURN_SKIP_BASE'):
            return
        old = old_sources(('apps/desktop/client.c',), ROUND7_BASE)
        base = build_fixture(OUT/'round7-desktop-base', env, substitute=old)
        rejected = subprocess.run([str(base), '--fglock-only'], env=env, capture_output=True, text=True,
                                  errors='replace', timeout=120, preexec_fn=no_core)
        self.assertNotEqual(rejected.returncode, 0, rejected.stdout[-2000:])
        self.assertIn('Assertion', rejected.stderr)
        self.assertIn('PASS fx-hlreturn round 4 desktop:', rejected.stdout)
        self.assertNotIn('PASS fx-hlreturn round 6 desktop:', rejected.stdout)
        assertion = [l for l in rejected.stderr.splitlines() if 'Assertion' in l][:1]
        self.assertIn('!d.v3_mode_hold_until && !d.v3_lease_composed', assertion[0] if assertion else '')
        print('base rejected', [l for l in rejected.stdout.splitlines() if 'round 7 desktop grant' in l], assertion,
              flush=True)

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
for _case in ROUND5:
    setattr(ReturnTests, 'test_round5_'+_case,
            lambda self, c=_case: self.matrix(c, ROUND5, 'round5', unreported=False))
for _case in ROUND6:
    setattr(ReturnTests, 'test_round6_'+_case,
            lambda self, c=_case: self.matrix(c, ROUND6, 'round6', unreported=False))
for _case in ROUND7:
    setattr(ReturnTests, 'test_round7_'+_case,
            lambda self, c=_case: self.matrix(c, ROUND7, 'round7', unreported=False))


if __name__ == '__main__':
    unittest.main()
