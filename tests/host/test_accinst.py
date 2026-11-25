"""fx-accinst: installer evidence follows the initiating account's namespace."""
import hashlib
from pathlib import Path
import sys
import os
import subprocess
import unittest

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'scripts/test'))
import acceptance
import installer_cases
import resources


class InstallerEvidenceTests(unittest.TestCase):
    def test_wizard_report_waits_for_sender(self):
        out = ROOT / 'build/host/accinst'
        out.mkdir(parents=True, exist_ok=True)
        program = out / 'thread'
        subprocess.run(['clang', '-std=c17', '-Wall', '-Wextra', '-Werror', '-DW32_HOST_MODEL',
                        '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                        '-I'+str(ROOT/'sdk/win32/include'), '-I'+str(ROOT/'src/kernel/include'),
                        str(ROOT/'tests/host/win32/installers/accinst_thread_test.c'), '-o', str(program)], check=True)
        subprocess.run([program], check=True, env=os.environ.copy())

    def test_interactive_inno_licenses_are_accepted(self):
        cases = {c['id']: c for c in installer_cases.build()['cases']}
        for version in range(2, 6):
            case = cases['acc-installer-inno%d' % version]
            page = next(s for s in case['steps'] if s.get('name') == 'installer-license')
            self.assertIn('wizard', page)
            choice = next(s for s in case['steps'] if s.get('name') == 'installer-license-accept')
            self.assertEqual(choice['actions'][-1]['keys'], 'alt+y' if version == 2 else 'alt+a')

    def test_signed_installer_snapshot(self):
        out = ROOT / 'build/host/accinst'
        out.mkdir(parents=True, exist_ok=True)
        source = (ROOT / 'src/kernel/proc/fdtable.c').read_text()
        (out / 'accinst_snapshot.inc').write_text(source[source.index('struct file_image {'):source.index('struct image_range {')])
        program = out / 'snapshot'
        subprocess.run(['clang', '-std=c17', '-Wall', '-Wextra', '-Werror', '-Wno-unused-function',
                        '-fsanitize=address,undefined', '-fno-sanitize-recover=all', '-DFS_HOST', '-D_POSIX_C_SOURCE=200809L', '-pthread',
                        '-I'+str(ROOT/'src/kernel/include'), '-I'+str(ROOT/'src/kernel/fs'), '-I'+str(out),
                        str(ROOT/'tests/host/proc/accinst_snapshot_test.c'), '-o', str(program)], check=True)
        subprocess.run([program], check=True, env=os.environ.copy())

    def test_temp_outputs_use_committed_owner_and_keep_exact_bytes(self):
        data = b'OK relative-cwd-search\r\nDONE 0\r\n'
        spec = {'profile_uid': 1000, 'menu_links': False,
                'files': [{'path': r'C:\WINDOWS\TEMP\COMPAT.LOG', 'size': len(data),
                           'sha256': hashlib.sha256(data).hexdigest()}]}
        delta = {'layout': 1, 'profiles': {'1000': '/CiukiOS/Users/BeforeRename'},
                 'added': [], 'temp': [{'kind': 'file', 'path': r'C:\CiukiOS\Users\BeforeRename\AppData\Local\Temp\COMPAT.LOG',
                                        'size': len(data), 'sha256': hashlib.sha256(data).hexdigest()}]}
        self.assertEqual(acceptance.disk_check(spec, delta)['status'], 'pass')
        delta['temp'][0]['sha256'] = '0' * 64
        self.assertEqual(acceptance.disk_check(spec, delta)['status'], 'fail')
        delta['temp'][0]['sha256'] = hashlib.sha256(data).hexdigest()
        delta['profiles']['1000'] = '/CiukiOS/Users/Other'
        self.assertEqual(acceptance.disk_check(spec, delta)['status'], 'fail')
        delta['profiles'] = {}
        self.assertEqual(acceptance.disk_check(spec, delta)['status'], 'fail')

    def test_legacy_temp_is_explicit_evidence_too(self):
        path = r'C:\WINDOWS\TEMP\COMPAT.LOG'
        delta = {'temp': [{'kind': 'file', 'path': path, 'size': 8}]}
        self.assertEqual(acceptance.disk_check({'files': [{'path': path, 'size': 8}], 'menu_links': False}, delta)['status'], 'pass')

    def test_msi_is_started_by_its_registered_handler(self):
        record = installer_cases.build()
        case = next(c for c in record['cases'] if c['id'] == 'acc-installer-msi-python24')
        start = next(s for s in case['steps'] if s.get('name') == 'installer-start')
        self.assertIn('msiexec', start['wait'].lower())

    def test_redistributables_do_not_require_a_window_or_an_application_folder(self):
        cases = {c['id']: c for c in installer_cases.build()['cases']}
        for name in ('msi20', 'vb6-runtime'):
            c = cases['acc-installer-' + name]
            self.assertFalse(any(s.get('name') == 'installer-ui' for s in c['steps']))
            self.assertNotIn('installed', c['disk'])
            self.assertTrue(c['disk']['registry_present'])
        self.assertEqual(len(cases['acc-installer-vb6-runtime']['disk']['files']), 5)
        self.assertEqual(cases['acc-installer-msi20']['disk']['check'], 'available')

    def test_diagnostic_budget_and_profile_uid_validation(self):
        from tests.host.test_acceptance import case
        c = case(steps=[{'name': 'go', 'wait': '^done$'}])
        for value in (True, 0, resources.LOG_CAP-1, 16*1024**2+1):
            with self.subTest(budget=value), self.assertRaises(resources.Refusal):
                acceptance.validate_case({**c, 'serial_log_bytes': value})
        for value in (True, -1, 2**32):
            with self.subTest(uid=value), self.assertRaises(resources.Refusal):
                acceptance.validate_case({**c, 'disk': {'files': [{'path': r'C:\x'}], 'profile_uid': value}})


if __name__ == '__main__':
    unittest.main()
