"""fx-accinst: installer evidence follows the initiating account's namespace."""
import hashlib
import json
from pathlib import Path
import re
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

    def test_start_step_waits_for_the_recorded_spelling(self):
        """fx-instwin32: `[win32] start` escapes the bytes of a title path that
        are not identifier characters (docs/design/execution-abi.md, protected
        formats), so a name with a space is recorded with `_`. The lines are
        the records of runs c1860c1e (vendor-ta) and the Wise run on image
        97a4e40b2c9a5805; the first one was never matched in 300 s."""
        cases = {c['id']: c for c in installer_cases.build()['cases']}
        start = {name: next(s for s in case['steps'] if s.get('name') == 'installer-start')['wait']
                 for name, case in cases.items() if any(s.get('name') == 'installer-start' for s in case['steps'])}
        ta = r'[win32] start pid=12 exe=D:\Total_Annihilation.exe pe=3468ec9a:01493000 shims= tick_ms=62599'
        wise = r'[win32] start pid=12 exe=D:\Python-2.2.exe pe=3905ad98:00007000 shims= tick_ms=45077'
        gentee = r'[win32] start pid=14 exe=D:\Setup_Generator.ver.2000.2.6.Multi__eng_.exe pe=00000000:00010000 shims= tick_ms=1'
        for name, line in (('vendor-ta', ta), ('wise32', wise), ('gentee', gentee)):
            match = re.compile(start['acc-installer-' + name]).search(line)
            self.assertIsNotNone(match, name)
            self.assertEqual(match['inst'], line.split('pid=')[1].split()[0])
        # Still that program's record only: the escape is a literal `_`, the
        # name ends the path and another installer's record does not match.
        self.assertIsNone(re.compile(start['acc-installer-vendor-ta']).search(wise))
        self.assertIsNone(re.compile(start['acc-installer-wise32']).search(ta))
        for other in (r'[win32] start pid=12 exe=D:\TotalXAnnihilation.exe pe=0:0 shims= tick_ms=1',
                      r'[win32] start pid=12 exe=D:\Total Annihilation.exe.bak pe=0:0 shims= tick_ms=1',
                      r'[win32] start pid=12 exe=D:\Total_Annihilation_exe pe=0:0 shims= tick_ms=1'):
            self.assertIsNone(re.compile(start['acc-installer-vendor-ta']).search(other), other)
        # The generated suite carries exactly these patterns.
        self.assertEqual(installer_cases.main(['--check']), 0)

    def test_record_path_is_the_kernel_formatter(self):
        """The generator's spelling is computed by the kernel's own diag_path
        (src/kernel/proc/win32/diagnostics.c) for every entry of the census."""
        out = ROOT / 'build/host/accinst'
        out.mkdir(parents=True, exist_ok=True)
        source = (ROOT / 'src/kernel/proc/win32/diagnostics.c').read_text()
        body = source[source.index('static void diag_path('):source.index('static bool diag_token(')]
        (out / 'instwin32_diag_path.c').write_text(
            '#include <stdint.h>\n#include <stdio.h>\n' + body +
            'int main(int argc,char **argv){char out[260];for(int i=1;i<argc;i++){diag_path(out,argv[i]);puts(out);}return 0;}\n')
        program = out / 'instwin32_diag_path'
        subprocess.run(['clang', '-std=c17', '-Wall', '-Wextra', '-Werror', '-fsanitize=address,undefined',
                        '-fno-sanitize-recover=all', str(out / 'instwin32_diag_path.c'), '-o', str(program)], check=True)
        stages = json.loads(installer_cases.STAGES.read_text())
        names = ['D:\\' + family['entry'] for family in stages['families'].values()]
        self.assertIn('D:\\Total Annihilation.exe', names)
        names += ['C:\\Program Files\\A&B (x86)\\caff\u00e8 #1.exe', '/System/Win32/a b.exe', 'x' * 300, '~$%@!+,;=[]{}\'`^']
        result = subprocess.run([program, *names], check=True, capture_output=True, text=True, env=os.environ.copy())
        kernel = result.stdout.split('\n')[:-1]
        self.assertEqual(len(kernel), len(names))
        for name, recorded in zip(names, kernel):
            # diag_path bounds a path at 259 bytes; no census entry is near it.
            self.assertEqual(installer_cases.record_path(name)[:259], recorded, name)
        self.assertEqual(installer_cases.record_path('D:\\Total Annihilation.exe'), 'D:\\Total_Annihilation.exe')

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
