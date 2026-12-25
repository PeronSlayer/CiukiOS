"""Round 12 production page/raster/diagnostic replays; H0 only."""
import os
from pathlib import Path
import subprocess
import unittest
from tests.host.test_hlmenu5 import old_sources, old_gdi_sources, user_env, no_core
from tests.host.win32.user32.test_user32 import build_fixture

ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / 'build/host/hlmenu6-r12'
BASE = '39518bc87'


class Hlmenu6Round12Tests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        OUT.mkdir(parents=True, exist_ok=True)
        cls.fixed = cls.base = None
        # The USER fixture keeps its server state under build/host/win32/user32 (mkdtemp in
        # user32_test.c run(), relative to the working directory). Create it here, as
        # test_user32.run_fixture and test_hlmenu6 do, so this module does not depend on
        # discovery order; without it both revisions abort at mkdtemp and the base's
        # rejection proves nothing.
        (ROOT / 'build/host/win32/user32').mkdir(parents=True, exist_ok=True)

    @classmethod
    def fixtures(cls, baseline=True):
        if cls.fixed is None:
            cls.fixed = build_fixture(OUT / 'fixed')
        if not baseline or cls.base is not None:
            return
        old = old_sources(tuple('sdk/win32/user32/' + f for f in
                          ('display.c', 'paint.c', 'windows.c', 'messages.c', 'runtime.c')), BASE)
        # Link-only compatibility for the new telemetry unit; old USER never
        # calls its begin/end functions. No production behavior is replaced.
        display = old[ROOT / 'sdk/win32/user32/display.c']
        display.write_text(display.read_text() + '\nuint64_t u32_display_read_bytes(void){return 0;}\n')
        old.update(old_gdi_sources(BASE))
        cls.base = build_fixture(OUT / 'base', substitute=old)

    def test_page_and_raster(self):
        self.fixtures()
        for case in ('exposure', 'raster', 'summary', 'overwrite', 'generated'):
            for label, binary in (('base', self.base), ('fixed', self.fixed)):
                with self.subTest(case=case, revision=label):
                    result = subprocess.run([binary], env=dict(user_env(), CIUKI_HLMENU6_ONLY='r12-' + case),
                                            capture_output=True, text=True, timeout=120, preexec_fn=no_core)
                    text = result.stdout + result.stderr
                    (OUT / (label + '-' + case + '.log')).write_text(text)
                    print('\n'.join(line for line in text.splitlines() if line.startswith(('TRACE ', 'PASS fx-'))), flush=True)
                    if label == 'base':
                        self.assertNotEqual(result.returncode, 0, text)
                        self.assertIn('USER CHECK', text)
                        print('PASS 39518bc87 rejected ' + case, flush=True)
                    else:
                        self.assertEqual(result.returncode, 0, text)
                        self.assertIn('PASS fx-hlmenu6 r12', text)

    def test_previous_schedules(self):
        """Prior hand regressions plus generated tree/DC/raster schedules."""
        self.fixtures(baseline=False)
        groups = {
            '': ('input', 'paint', 'paint-long', 'paint-native', 'paint-native-refused', 'modes', 'bench'),
            'r2-': ('reset-refused', 'paint-sibling', 'paint-sibling-same', 'paint-sibling-open', 'paint-sibling-native'),
            'r3-': ('child-progress', 'hidden-deadline', 'reset-replaced', 'generated'),
            'r4-': ('primary', 'trees', 'trees-native', 'trees-refused', 'activation',
                    'generated-ram', 'generated-native', 'generated-refused',
                    'children-generated-native', 'children-generated-refused'),
            'r5-': ('desktop-primary', 'desktop-native', 'desktop-ram', 'desktop-primary-stopped',
                    'compose-primary', 'compose-native', 'primary-copy', 'primary-readback', 'hidden-primary',
                    'scroll-primary', 'resize-primary', 'destroy-primary', 'retire-idle-ram', 'alloc-ram', 'legacy-ram',
                    *('generated-' + t + '-' + str(p) for t in ('primary', 'ram', 'native') for p in range(3))),
            'r6-': ('held-ram', 'held-native', 'held-primary', 'allocation', 'regrant', 'harvest-native', 'harvest-primary',
                    'generated-handoff-native', 'generated-handoff-primary', 'generated-ram', 'generated-native', 'generated-primary'),
            'r7-': tuple(s + '-' + t for t in ('ram', 'native', 'primary') for s in
                         ('race', 'retained', 'race-handoff', 'retained-handoff', 'compose-race',
                          'generated-race', 'generated-retained', 'generated-compose-race')) + ('rollback-ram',),
            'r8-': tuple(s + '-' + t for t in ('ram', 'native', 'primary') for s in
                         ('scrollbar', 'ncpaint', 'scrollbar-handoff', 'ncpaint-handoff', 'generated')),
            'r9-': tuple(s + '-' + t for t in ('ram', 'native', 'primary') for s in
                         ('null', 'line', 'text', 'colors', 'null-handoff', 'line-handoff', 'text-handoff',
                          'colors-handoff', 'generated')) + tuple(s + '-native' for s in
                         ('partial-fill', 'partial-copy', 'partial-fill-handoff', 'partial-copy-handoff')),
            'r11-': tuple(s + h + '-' + t for t in ('ram', 'native', 'primary') for s in
                          ('parent-paint', 'child-frame', 'top-frame', 'parent-open') for h in ('', '-handoff')),
        }
        total = 0
        for prefix, cases in groups.items():
            # The full historical comparisons include 68,040 Round 5
            # permutations alone. Focus this gate on prior hand regressions
            # and generated tree/DC/raster cases affected by Round 12.
            if prefix not in ('r3-', 'r8-', 'r9-'):
                cases = tuple(c for c in cases if 'generated' not in c)
            for case in cases:
                case = prefix + case
                with self.subTest(case=case):
                    result = subprocess.run([self.fixed], env=dict(user_env(), CIUKI_HLMENU6_ONLY=case),
                                            capture_output=True, text=True, timeout=360, preexec_fn=no_core)
                    text = result.stdout + result.stderr
                    (OUT / ('previous-' + case + '.log')).write_text(text)
                    self.assertEqual(result.returncode, 0, text)
                    total += 1
            print('PASS fx-hlmenu6 existing ' + (prefix or 'round1') + ' cases=' + str(len(cases)), flush=True)
        print('PASS fx-hlmenu6 previous schedules total=' + str(total), flush=True)

    def test_kernel_page(self):
        source = (ROOT / 'src/kernel/proc/win32/diagnostics.c').read_text()
        begin = source.index('void __attribute__((weak)) w32_paint_blocked(')
        end = source.index('void w32_diagnostic_record(', begin)
        # The intervening texture parser has separate state and no paint callers.
        from tests.host.test_hlmenu6_r13 import paint_functions
        paint = paint_functions(source[begin:end])
        map_begin = source.index('struct w32_profile_modules {')
        map_end = source.index('struct w32_diagnostic_state {', map_begin)
        resolve_begin = source.index('static void profile_refresh(')
        resolve_end = source.index('static void demand_lost(', resolve_begin)
        (OUT / 'paint_page_production.inc').write_text(source[map_begin:map_end] + source[resolve_begin:resolve_end] + paint)
        binary = OUT / 'page-summary'
        subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                        '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                        '-I' + str(OUT), '-I' + str(ROOT / 'src/kernel/include'),
                        str(ROOT / 'tests/host/paint_page_r12_test.c'),
                        str(ROOT / 'src/kernel/proc/win32/records.c'),
                        str(ROOT / 'src/kernel/proc/win32/memory.c'),
                        '-ffunction-sections', '-fdata-sections', '-Wl,--gc-sections', '-o', str(binary)], check=True)
        result = subprocess.run([binary], capture_output=True, text=True, timeout=60)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        print(result.stdout, end='', flush=True)

    def test_profile(self):
        for label in ('base', 'fixed'):
            source = ROOT / 'src/kernel/core/lease_perf.inc'
            if label == 'base':
                source = OUT / 'base-profile.inc'
                content = subprocess.check_output(['git', 'show', BASE + ':src/kernel/core/lease_perf.inc'], text=True)
                content = content.replace('#include "lease_perf.h"', '#include "' + str(ROOT / 'src/kernel/core/lease_perf.h') + '"')
                source.write_text(content)
            binary = OUT / ('profile-' + label)
            subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                            '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                            '-DLEASE_PERF_SOURCE="' + str(source) + '"',
                            '-I' + str(ROOT / 'src/kernel/include'), str(ROOT / 'tests/host/lease_perf_r12_test.c'),
                            str(ROOT / 'src/kernel/lib/fmt.c'), '-o', str(binary)], check=True)
            result = subprocess.run([binary], capture_output=True, text=True, timeout=60, preexec_fn=no_core)
            (OUT / ('profile-' + label + '.log')).write_text(result.stdout + result.stderr)
            if label == 'fixed':
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                print(result.stdout, end='', flush=True)
            else:
                self.assertNotEqual(result.returncode, 0, result.stdout + result.stderr)
                self.assertIn('profiles==2', result.stderr)
                print('PASS 39518bc87 rejected per-thread module/RVA profile', flush=True)
