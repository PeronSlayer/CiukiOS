"""fx-accreg host reproductions; no emulator, canonical build or H1 adapter."""
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT))
sys.path.insert(0, str(ROOT / 'scripts/test'))
import dos_extender_matrix


class AcceptanceRegressions(unittest.TestCase):
    def test_uninstall_keyboard(self):
        from tests.host.desktop.test_control_completion import ControlCompletionTests
        cases = json.loads((ROOT / 'tests/suites/acc-t23.json').read_text())['cases']
        selected = [c for c in cases if c['id'] in (
            'acc-uninstall-dos', 'acc-uninstall-dos-custom', 'acc-uninstall-win32', 'acc-uninstall-bundled')]
        self.assertEqual(len(selected), 4)
        sequences = []
        for case in selected:
            for step in case['steps']:
                if step.get('name', '').endswith('rm-select'):
                    keys = [key for a in step['actions'] if 'keys' in a
                            for key in (a['keys'] if isinstance(a['keys'], list) else [a['keys']])]
                    self.assertTrue(all(k == 'tab' for k in keys))
                    sequences.append(len(keys))
        self.assertTrue(sequences)
        self.assertEqual(set(sequences), {sequences[0]})
        ControlCompletionTests().harness('accreg', 'tests/host/desktop/accreg_control_test.c',
                                         extra_flags=['-DACC_TABS=%d' % sequences[0]])

    def test_new_registry_job_wait(self):
        parent = ROOT / 'build/host'
        parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='accreg-wait-', dir=parent) as folder:
            binary = Path(folder) / 'wait'
            subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                            '-ffunction-sections', '-fdata-sections', '-Wl,--gc-sections',
                            '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                            '-I' + str(ROOT / 'src/kernel/include'), '-I' + str(ROOT / 'sdk/win32/include'),
                            ROOT / 'apps/registry/server.c', ROOT / 'tests/host/security/accreg_wait_test.c',
                            '-o', binary], check=True)
            result = subprocess.run([binary], capture_output=True, text=True, env=os.environ)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            print(result.stdout, end='')

    def test_extender_mode_records(self):
        case = dos_extender_matrix.cases()[0]
        installed = next(c for c in json.loads((ROOT / 'tests/suites/acc-t23.json').read_text())['cases']
                         if c['id'] == case['id'])
        self.assertEqual(installed, case)
        for name in ('gw-vesa', 'pmw-vesa'):
            step = next(s for s in case['steps'] if s.get('name') == name)
            pattern = step['wait'].replace('<<proof_vm>>', '1').replace('<<proof_gen>>', '9532')
            for text in ('[dosvm] fullscreen=1 vm=1 generation=9532 mode=257',
                         '[dosvm] fullscreen_mode vm=1 generation=9532 mode=257 result=0'):
                self.assertRegex(text, pattern)
            for text in ('[dosvm] fullscreen=1 vm=1 generation=9532 mode=3',
                         '[dosvm] fullscreen_mode vm=1 generation=9532 mode=257 result=-5',
                         '[dosvm] fullscreen_mode vm=1 generation=9532 mode=257',
                         '[dosvm] fullscreen=1 vm=1 generation=9532 mode=257 result=0'):
                self.assertIsNone(re.search(pattern, text))
            if name == 'pmw-vesa':
                self.assertIsNone(re.search(pattern, '[dosvm] fullscreen_mode vm=2 generation=9532 mode=257 result=0'))
                self.assertIsNone(re.search(pattern, '[dosvm] fullscreen_mode vm=1 generation=9533 mode=257 result=0'))


if __name__ == '__main__':
    unittest.main()
