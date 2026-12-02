"""Focused W32/ZIP runtime-witness host gates; no H1, image or guest execution."""
import hashlib
import io
import json
import os
import subprocess
import tempfile
import unittest
import zipfile
from pathlib import Path
from tests.host.test_area_selftest import build, TOOL
from scripts.win32 import rtfm_fixture as R

ROOT = Path(__file__).resolve().parents[2]
RECORDS = {
    'loader': ['[rtfm] loader import=1', '[rtfm] loader missing=1', '[rtfm] loader release=1',
               '[win32] exit pid=42 code=00000000 reason=normal '],
    'console': ['[rtfm] console handles=1', '[rtfm] console output=1', '[rtfm] console input=1',
                '[win32] exit pid=42 code=00000000 reason=normal '],
    'upper': ['[rtfm] upper listview=1', '[rtfm] upper richedit=1', '[rtfm] upper path=1',
              '[win32] exit pid=42 code=00000000 reason=normal '],
    'links': ['[rtfm] links com=1', '[rtfm] links set=1', '[rtfm] links save=1', '[rtfm] links load=1',
              '[rtfm] links roundtrip=1', '[win32] exit pid=42 code=00000000 reason=normal '],
    'win16': ['[win32] exit pid=42 code=00000007 reason=normal '],
    'fault': ['[rtfm] fault armed=1', '[win32] crash pid=42 tid=1 code=c000001d module=rtfm-fault.exe+0 ',
              '[desktop] areatest fault-file pid=42 error=0', '[win32] exit pid=42 code=c000001d reason=crash '],
    'zip_command': ['[files] extract-zip result=0', '[files] extract-zip result=-17', '[rtfm] stage ran=1'],
    'zip_folder': ['[rtfm] stage ran=1'],
}


class CxW32Zip(unittest.TestCase):
    def test_headless_desktop_command(self):
        binary=build('stfiles_zip_command',[ROOT/'tests/host/areatest/zip_command_test.c'])
        subprocess.run([str(binary)],check=True)

    def test_manifest_slice_verdicts(self):
        manifest = TOOL.parse_manifest(TOOL.MANIFEST.read_text())
        oracle = build('cxw32zip_model', [ROOT / 'tests/host/areatest/cxw32zip_model.c', ROOT / 'apps/areatest/model.c'])
        for name, records in RECORDS.items():
            cid = 'cx4.' + name
            check = manifest.checks[cid]
            def verdict(lines, run='0badc0de'):
                text = '\n'.join([f'[areatest] begin {cid} run={run}', f'[areatest] pid {cid} 42',
                                  *lines, f'[areatest] end {cid} run={run}', ''])
                result = subprocess.run([str(oracle), str(TOOL.MANIFEST), cid], input=text, text=True,
                                        capture_output=True, timeout=30)
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                return result.stdout.split()[0]
            self.assertEqual(verdict(records), 'PASS', cid)
            for omitted in range(len(records)):
                self.assertEqual(verdict(records[:omitted] + records[omitted+1:]), 'FAIL', (cid, omitted))
            for rejection in check.reject:
                bad = rejection.replace('%PID%', '42').replace('*', ' extra ')
                self.assertEqual(verdict([*records, bad]), 'FAIL', (cid, bad))
            self.assertEqual(verdict(records, run='0badc0df'), 'FAIL', cid)
            if any('pid=42' in s for s in records):
                self.assertEqual(verdict([s.replace('pid=42', 'pid=43') for s in records]), 'FAIL', cid)
        for row in ('W32-1','W32-3','W32-6','W32-7','W32-8','W32-9','W32-10','XF-6'):
            self.assertFalse(manifest.rows[row].gap)
            self.assertTrue(any(row in c.rows and c.expect for c in manifest.checks.values()), row)
        self.assertGreaterEqual(sum('W32-3' in c.rows for c in manifest.checks.values()), 4)

    def test_fixture_failure_verdicts(self):
        for mode in range(16, 21):
            binary = build(f'cxw32zip_fixture_{mode}', [ROOT / 'tests/host/areatest/cxw32zip_fixture_test.c'],
                           [f'-DRTFM_MODE={mode}', '-Wno-unused-function', '-Wno-unused-variable'])
            result = subprocess.run([str(binary)], capture_output=True, text=True, timeout=30)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertIn('failure_points=', result.stdout)

    def test_zip_copy_transaction(self):
        binary = build('cxw32zip_copy', [ROOT / 'tests/host/areatest/zip_fixture_test.c'], ['-D_POSIX_C_SOURCE=200809L'])
        with tempfile.TemporaryDirectory(dir=ROOT / 'build/host') as directory:
            result = subprocess.run([str(binary), directory], capture_output=True, text=True, timeout=30)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_crash_sink_authority(self):
        binary = build('cxw32zip_fault_sink', [ROOT / 'tests/host/areatest/area_fault_test.c'],
                       ['-D_POSIX_C_SOURCE=200809L', '-I'+str(ROOT/'src/kernel/include'),
                        '-idirafter', str(ROOT/'sdk/sysroot-overlay/include')])
        result = subprocess.run([str(binary)], capture_output=True, text=True, timeout=30)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_shipped_zip_payload_and_fault_instruction(self):
        out = ROOT / 'build/host/win32/rtfm'
        image, _ = R.build_one('stage', out)
        archive = R.stage_zip(out).read_bytes()
        self.assertEqual(R.stage_zip(out).read_bytes(), archive)
        with zipfile.ZipFile(io.BytesIO(archive)) as z:
            self.assertEqual(z.namelist(), ['stage.exe', 'README.txt'])
            self.assertIsNone(z.testzip())
            self.assertEqual(z.read('stage.exe'), image.read_bytes())
            self.assertEqual(z.read('README.txt'), b'Stage42')
            for entry in z.infolist():
                self.assertEqual(entry.compress_type, zipfile.ZIP_DEFLATED)
                self.assertEqual(entry.create_system, 0)
        fault, _ = R.build_one('fault', out)
        code = subprocess.run(['llvm-objdump','-d',str(fault)],check=True,capture_output=True,text=True).stdout
        self.assertIn('ud2', code)

    def test_target_compilation(self):
        """Use the installed SDK read-only; never invoke its rebuilding wrapper."""
        from tests.host.win16 import app_fixtures as W
        sdk = Path(os.environ.get('CIUKI_SDK', W.main_tree() / 'build/tools/ciuki-sdk'))
        if not (sdk / 'manifest.json').is_file():
            self.skipTest('installed SDK absent')
        manifest = json.loads((sdk / 'manifest.json').read_text())
        clang = manifest['tools']['clang']['path']
        resource = subprocess.check_output([clang,'-print-resource-dir'],text=True).strip() + '/include'
        out = ROOT / 'build/host/cxw32zip-target'
        out.mkdir(parents=True, exist_ok=True)
        for source in ('apps/areatest/areatest_main.c','apps/desktop/areatest_desk.c',
                       'apps/desktop/win32_native.c','apps/files/files.c','apps/files/app.c',
                       'apps/libdeskui/commdlg.c'):
            result = subprocess.run([clang,*manifest['flags'],'-Werror','--sysroot='+str(sdk/'sysroot'),
                                     '-nostdinc','-isystem',str(sdk/'sysroot/include'),'-isystem',resource,
                                     '-I'+str(ROOT/'sdk/sysroot-overlay/include'),'-I'+str(ROOT/'src/kernel/include'),
                                     '-I'+str(ROOT/'sdk/win32/include'),'-c',str(ROOT/source),
                                     '-o',str(out/(Path(source).stem+'.o'))],capture_output=True,text=True,timeout=90)
            self.assertEqual(result.returncode, 0, source+'\n'+result.stdout+result.stderr)
    @unittest.skipIf(os.environ.get('CIUKI_SKIP_I386') == '1', 'i386 Open Watcom is blocked by the sandbox seccomp policy')
    def test_existing_win16_fixture_pin(self):
        from tests.host.win16 import app_fixtures as W
        tools = W.watcom()
        self.assertIsNotNone(tools, 'pinned Open Watcom is required to stage the existing Win16 witness')
        hello = W.build_app(tools, 'hello16').read_bytes()
        self.assertEqual(hashlib.sha256(hello).hexdigest(), W.manifest()['fixtures']['hello16']['ne_sha256'])


if __name__ == '__main__':
    unittest.main()
