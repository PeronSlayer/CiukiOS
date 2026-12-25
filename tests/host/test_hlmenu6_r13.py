"""Round 13 review regressions against the immutable Round 12 base; H0 only."""
from pathlib import Path
import subprocess
import unittest
from tests.host.test_hlmenu5 import old_sources, user_env, no_core
from tests.host.win32.user32.test_user32 import build_fixture

ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / 'build/host/hlmenu6-r13'
BASE = '068cda013'


def previous(name):
    return subprocess.check_output(['git', 'show', BASE + ':' + name], text=True)


def paint_functions(paint):
    """The paint functions of the range from w32_paint_blocked to
    w32_diagnostic_record, cut before the texture parser that follows them:
    it has separate state and no paint callers. fx-gtatexenv (9ee924de2) put
    its texenv_applied helper before texture_record; cutting at
    texture_record kept that helper without its caller (-Wunused-function
    under -Werror). Earlier revisions have only texture_record."""
    marks = [paint.index(m) for m in ('static bool texenv_applied(', 'static void texture_record(') if m in paint]
    return paint[:min(marks)] if marks else paint


def page_source(source):
    """Use exact production functions plus the diagnostic dispatch prelude."""
    def section(start, end):
        return source[source.index(start):source.index(end, source.index(start))]
    prefix = section('void w32_diagnostic_record(', '    if(a->kind==3)')
    helpers = section('static bool diag_token(', '/* fx-gamesquit round 4:')
    # fx-gtad3d round 2 (0d59c368a) put wine_text_match in this range; its
    # caller lies past the prelude, so the unit references it here, in the
    # revisions that have it (-Wunneeded-internal-declaration under -Werror).
    keep = '(void)wine_text_match;' if 'static bool wine_text_match(' in helpers else ''
    paint = section('void __attribute__((weak)) w32_paint_blocked(', 'void w32_diagnostic_record(')
    return (section('struct w32_profile_modules {', 'struct w32_diagnostic_state {') +
            helpers +
            section('static void profile_refresh(', 'static void demand_lost(') +
            paint_functions(paint) +
            prefix + '    (void)p;(void)diag_token;' + keep + '\n}\n')


class Hlmenu6Round13Tests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        OUT.mkdir(parents=True, exist_ok=True)
        # The USER fixture keeps its server state under build/host/win32/user32 (mkdtemp in
        # user32_test.c run(), relative to the working directory). Create it here, as
        # test_user32.run_fixture and test_hlmenu6 do, so this module does not depend on
        # discovery order; without it both revisions abort at mkdtemp and the base's
        # rejection proves nothing.
        (ROOT / 'build/host/win32/user32').mkdir(parents=True, exist_ok=True)

    def test_user(self):
        fixed = build_fixture(OUT / 'fixed')
        files = tuple('sdk/win32/user32/' + f for f in ('display.c', 'paint.c', 'paint_metrics.c', 'windows.c'))
        old = old_sources(files, BASE)
        # Keep today's private layout identical in every translation unit,
        # replacing only the old inline exposure rule for this comparison.
        header = ROOT / 'sdk/win32/user32/internal.h'
        current = header.read_text()
        old_header = previous('sdk/win32/user32/internal.h')
        start = 'static inline struct u32_region u32_child_old_visible('
        current = current[:current.index(start)] + old_header[old_header.index(start):]
        compare_header = OUT / 'base-internal.h'
        # Resolve its private includes as if it still lived in user32/.
        for line in current.splitlines():
            if line.startswith('#include "'):
                leaf = line.split('"')[1]
                actual = header.parent / leaf
                if actual.exists():
                    current = current.replace('"' + leaf + '"', '"' + str(actual.resolve()) + '"')
        compare_header.write_text(current)
        # Only the units calling the helper need the old inline body. Other
        # units keep the same layout; the regression uses public USER calls.
        for original, target in old.items():
            target.write_text(target.read_text().replace('"' + str(header) + '"', '"' + str(compare_header) + '"'))
        base = build_fixture(OUT / 'base', substitute=old)
        for case in ('siblings', 'owner', 'rectangles-ram', 'rectangles-native', 'split-ram', 'split-native', 'composition'):
            for label, binary in (('base', base), ('fixed', fixed)):
                with self.subTest(case=case, revision=label):
                    result = subprocess.run([binary], env=dict(user_env(), CIUKI_HLMENU6_ONLY='r13-' + case),
                                            capture_output=True, text=True, timeout=120, preexec_fn=no_core)
                    text = result.stdout + result.stderr
                    (OUT / (label + '-' + case + '.log')).write_text(text)
                    print('\n'.join(line for line in text.splitlines() if line.startswith(('TRACE ', 'PASS fx-'))), flush=True)
                    if label == 'base':
                        self.assertNotEqual(result.returncode, 0, text)
                        self.assertIn('USER CHECK', text)
                        print('PASS 068cda013 rejected ' + case, flush=True)
                    else:
                        self.assertEqual(result.returncode, 0, text)

    def test_kernel(self):
        name = 'src/kernel/proc/win32/diagnostics.c'
        for label, source in (('base', previous(name)), ('fixed', (ROOT / name).read_text())):
            directory = OUT / ('kernel-' + label)
            directory.mkdir(exist_ok=True)
            (directory / 'paint_page_production.inc').write_text(page_source(source))
            # Keep the immutable comparison's private helper signature with
            # its diagnostics implementation, including later measurement fixes.
            header = 'src/kernel/proc/win32/paint_profile.h'
            private_header = directory / 'paint_profile.h'
            private_header.write_text(previous(header) if label == 'base' else (ROOT / header).read_text())
            fixture = directory / 'page.c'
            fixture.write_text((ROOT / 'tests/host/paint_page_r12_test.c').read_text().replace(
                '"../../src/kernel/proc/win32/paint_profile.h"', '"' + str(private_header) + '"'))
            binary = directory / 'page'
            subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                            '-DROUND13_TEST', '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                            '-I' + str(directory), '-I' + str(ROOT / 'src/kernel/include'),
                            str(fixture),
                            str(ROOT / 'src/kernel/proc/win32/records.c'),
                            str(ROOT / 'src/kernel/proc/win32/memory.c'),
                            '-ffunction-sections', '-fdata-sections', '-Wl,--gc-sections', '-o', str(binary)], check=True)
            for case in ('waits', 'modules'):
                result = subprocess.run([binary, case], capture_output=True, text=True, timeout=60, preexec_fn=no_core)
                text = result.stdout + result.stderr
                (OUT / (label + '-kernel-' + case + '.log')).write_text(text)
                if label == 'base':
                    self.assertNotEqual(result.returncode, 0, text)
                    self.assertIn('Assertion', text)
                    print('PASS 068cda013 rejected kernel ' + case, flush=True)
                else:
                    self.assertEqual(result.returncode, 0, text)
                    print(text, end='', flush=True)

    def test_loader_boundaries(self):
        from scripts.win32 import fixtures
        from tests.host.win32.adapter import build
        images = ROOT / 'build/host/win32/hlmenu6-r13-images'
        fixtures.build(images)
        old = old_sources(('sdk/win32/ldr/loader.c',), BASE)
        # The image service gained a relocation output after this baseline.
        # Supply storage for it without changing historical loader policy.
        loader = old[ROOT/'sdk/win32/ldr/loader.c']
        loader.write_text(loader.read_text().replace('&status)\n                : l->services->map',
                                                     '&status, &(int){0})\n                : l->services->map'))
        for label in ('base', 'fixed'):
            binary = build.build_model(OUT / ('loader-' + label),
                                       ROOT / 'tests/host/win32/adapter/runtime_tests.c',
                                       substitute=old if label == 'base' else None)
            result = subprocess.run([binary, 'profile-modules', images], capture_output=True, text=True, timeout=60)
            text = result.stdout + result.stderr
            (OUT / (label + '-loader.log')).write_text(text)
            if label == 'base':
                self.assertNotEqual(result.returncode, 0, text)
                self.assertIn('FAIL line', text)
                print('PASS 068cda013 rejected loader list-change diagnostics', flush=True)
            else:
                self.assertEqual(result.returncode, 0, text)
                print(text, end='', flush=True)
