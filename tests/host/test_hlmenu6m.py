"""Measurement regressions: exact production code against c73e7e0e9; H0 only."""
from pathlib import Path
import subprocess
import unittest
from tests.host.test_hlmenu5 import old_sources, user_env, no_core
from tests.host.test_hlmenu6_r13 import page_source
from tests.host.win32.user32.test_user32 import build_fixture

ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / 'build/host/hlmenu6m'
BASE = 'c73e7e0e9'


def previous(name):
    return subprocess.check_output(['git', 'show', BASE + ':' + name], text=True)


class Hlmenu6MeasurementTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        OUT.mkdir(parents=True, exist_ok=True)
        # user32_test.c creates its server directory here. Do not rely on
        # another suite having run first to create the parent.
        (ROOT / 'build/host/win32/user32').mkdir(parents=True, exist_ok=True)

    def check_run(self, binary, case, label, user=False):
        env = user_env()
        if user:
            env['CIUKI_HLMENU6_ONLY'] = 'm-' + case
        result = subprocess.run([binary] + ([] if user else [case]), env=env,
                                capture_output=True, text=True, timeout=120, preexec_fn=no_core)
        output = result.stdout + result.stderr
        (OUT / (label + '-' + case + '.log')).write_text(output)
        print('\n'.join(line for line in output.splitlines() if line.startswith(('TRACE ', 'PASS fx-'))), flush=True)
        if label == 'base':
            self.assertNotEqual(result.returncode, 0, output)
            self.assertIn('!hm6m_inject && w->damage.n && !hm13_published[0] && w->paint_measuring'
                          if user else 'p->wait_ms==overlap', output)
            print('PASS c73e7e0e9 rejected ' + case, flush=True)
        else:
            self.assertEqual(result.returncode, 0, output)
            self.assertIn('PASS fx-hlmenu6m', output)

    def test_completed_wait_overlap(self):
        name = 'src/kernel/proc/win32/diagnostics.c'
        header = ROOT / 'src/kernel/proc/win32/paint_profile.h'
        for label in ('base', 'fixed'):
            directory = OUT / ('kernel-' + label)
            directory.mkdir(exist_ok=True)
            source = previous(name) if label == 'base' else (ROOT / name).read_text()
            (directory / 'paint_page_production.inc').write_text(page_source(source))
            private_header = directory / 'paint_profile.h'
            private_header.write_text(previous(str(header.relative_to(ROOT))) if label == 'base' else header.read_text())
            fixture = directory / 'page.c'
            fixture.write_text((ROOT / 'tests/host/paint_page_r12_test.c').read_text().replace(
                '"../../src/kernel/proc/win32/paint_profile.h"', '"' + str(private_header) + '"'))
            binary = directory / 'page'
            subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                            '-DROUND13_TEST', '-DHLMENU6M_TEST', '-fsanitize=address,undefined',
                            '-fno-sanitize-recover=all', '-I' + str(directory),
                            '-I' + str(ROOT / 'src/kernel/include'), str(fixture),
                            str(ROOT / 'src/kernel/proc/win32/records.c'),
                            str(ROOT / 'src/kernel/proc/win32/memory.c'),
                            '-ffunction-sections', '-fdata-sections', '-Wl,--gc-sections', '-o', str(binary)], check=True)
            for case in ('word', 'recv', 'send', 'other'):
                with self.subTest(case=case, revision=label):
                    self.check_run(binary, case, label)

    def test_late_held_dc_harvest(self):
        old = old_sources(('sdk/win32/user32/display.c',), BASE)
        for label in ('base', 'fixed'):
            binary = build_fixture(OUT / ('user-' + label), substitute=old if label == 'base' else None)
            for case in ('ram', 'native', 'primary'):
                with self.subTest(case=case, revision=label):
                    self.check_run(binary, case, label, user=True)
