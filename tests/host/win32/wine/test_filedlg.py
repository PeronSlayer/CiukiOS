"""fx-filedlg (CD-8): the reused Wine 10.0 COMDLG32 Open and Save As boxes
driven by a Win32 program on the H1 game-exec host (production PE DLLs,
w32srv window model, stand-in desktop, file services over a host root).

  nice -n 19 python3 -B -m unittest tests.host.win32.wine.test_filedlg

tests/win32/fixtures/comdlg32/filedlg.c calls GetOpenFileName and
GetSaveFileName (W and A) as 1998-era programs do: Explorer-style boxes with
and without a hook, multiple selection, the replace prompt, a type filter
with a default extension and old-style boxes; it answers every box with
posted messages and checks the returned OPENFILENAME. The upstream Wine
comdlg32 `filedlg` unit runs on the same host when its conformance program
exists (scripts/win32/wine_upper.py conformance-build, or the folder named
by CIUKI_COMDLG32_TESTS); it must pass beyond Wine's own todos.
This is host evidence on the production DLLs, not a guest run.
"""
# SPDX-License-Identifier: LGPL-2.1-or-later
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import tempfile
import unittest

from scripts.win32 import installer_fixture, wine_upper as wu
from tests.host.win32.installers import host_services, test_flow_fixtures

ROOT = Path(__file__).resolve().parents[4]
OUT = ROOT / 'build/host/win32/filedlg'
SOURCE = ROOT / 'tests/win32/fixtures/comdlg32/filedlg.c'
RESOURCES = SOURCE.with_suffix('.rc')
IMPORTS = {name: 'user32' for name in (
    'SetTimer', 'KillTimer', 'PostMessageW', 'SendMessageW', 'SendMessageA', 'GetDlgItem', 'SetDlgItemTextW',
    'GetDlgItemTextA', 'GetParent', 'GetWindow', 'EnumWindows', 'GetWindowThreadProcessId', 'GetClassNameA',
    'IsWindowVisible')}
IMPORTS.update({name: 'advapi32' for name in ('RegOpenKeyExA', 'RegQueryValueExA', 'RegCloseKey')})
IMPORTS.update({name: 'comdlg32' for name in (
    'GetOpenFileNameW', 'GetSaveFileNameW', 'GetOpenFileNameA', 'GetSaveFileNameA', 'CommDlgExtendedError')})
CASES = ('resource-write', 'open-explorer', 'open-explorer-ansi', 'open-explorer-hook', 'open-explorer-template',
         'open-multiselect', 'save-overwrite', 'save-defext', 'open-oldstyle-hook', 'save-oldstyle-ansi',
         'open-old-multi-w', 'open-old-multi-a', 'open-old-multi-long', 'open-old-multi-list',
         'open-old-multi-small-w', 'open-old-multi-small-a', 'mru-teach', 'mru-recall')
LINE = re.compile(r'^FILEDLG case=(\S+) result=(PASS|FAIL)(.*)$', re.M)
SUMMARY = re.compile(r'^\S+:filedlg: (\d+) tests executed \((\d+) marked as todo, (\d+) as flaky, '
                     r'(\d+) failures?\), (\d+) skipped\.', re.M)


def program(out):
    """filedlg.exe: installer_fixture.authored_pe's compile and checked import
    libraries, linked with the program's resources (filedlg.rc)."""
    out = Path(out)
    res = out / 'filedlg.res'
    subprocess.run(['llvm-rc', '/fo', str(res), str(RESOURCES)], check=True)
    image = installer_fixture.authored_pe(out, 'filedlg-plain.exe', SOURCE, IMPORTS)
    libraries = sorted(str(p) for p in out.glob('filedlg-plain.exe-*.lib'))
    linked = out / 'filedlg.exe'
    subprocess.run(['lld-link', '/machine:x86', '/entry:entry@0', '/nodefaultlib', '/safeseh:no',
                    '/timestamp:0', '/incremental:no', '/base:0x00400000', '/subsystem:windows,4.0',
                    '/osversion:4.0', '/out:' + str(linked), str(out / 'filedlg-plain.exe.obj'), *libraries,
                    str(res)], check=True)
    image.unlink()
    return linked


def services(test, root):
    """H1 game-exec services over ROOT with the font service (text in the
    boxes) and C:\\TEST\\DOCS holding two documents; closed at cleanup."""
    try:
        installer_fixture.build(test_flow_fixtures.OUT / 'fixtures')
    except FileNotFoundError as error:
        test.skipTest(str(error))
    adapter = test_flow_fixtures.h1_program(test_flow_fixtures.OUT / 'fixtures', test)
    library, _, _ = host_services.build_bridge(OUT / 'services', fonts=True)
    service = host_services.Services(root, library, adapter, fonts=True)
    test.addCleanup(service.close)
    documents = Path(root) / 'C/TEST/DOCS'
    documents.mkdir(parents=True)
    (documents / 'letter.txt').write_bytes(b'Dear Ciuki,\r\n')
    (documents / 'notes.txt').write_bytes(b'Classic computing, one woof at a time.\r\n')
    (documents / 'long letter.txt').write_bytes(b'Long file name.\r\n')
    recent = Path(root) / 'C/TEST/MRU'
    recent.mkdir()
    (recent / 'recent.txt').write_bytes(b'Remember this folder.\r\n')
    return service


def run(service, image, command, timeout):
    """One program in game-exec mode from C:\\TEST: (exit code, output);
    the exit code is None when the program had to be killed."""
    work = Path.cwd()
    os.chdir(OUT)  # the adapter writes optional frame files under its working directory
    try:
        child = service.start_adapter(['game-exec', image, command], image, cwd='C:\\TEST')
        try:
            return child.finish(timeout)
        except subprocess.TimeoutExpired:
            child.log.seek(0)
            return None, child.log.read().decode('utf-8', errors='replace')
    finally:
        os.chdir(work)


def scratch(test):
    """A folder under OUT removed after the services that use it have closed."""
    folder = Path(tempfile.mkdtemp(dir=OUT))
    test.addCleanup(shutil.rmtree, folder, ignore_errors=True)
    return folder


class FileDialogProgramTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        OUT.mkdir(parents=True, exist_ok=True)

    def test_open_and_save_as_boxes_answered_by_posted_messages(self):
        folder = scratch(self)
        root = folder / 'root'
        service = services(self, root)
        image = program(folder)
        shutil.copyfile(image, root / 'C/TEST/filedlg.exe')
        code, output = run(service, 'C:\\TEST\\filedlg.exe', '"C:\\TEST\\filedlg.exe"',
                           int(os.environ.get('CIUKI_FILEDLG_TIMEOUT', '300')))
        (OUT / 'filedlg.log').write_text(output)
        results = {name: (verdict, fields) for name, verdict, fields in LINE.findall(output)}
        for line in LINE.finditer(output):
            print(line.group(0))
        self.assertEqual(set(results), set(CASES), output[-4000:])
        for name, (verdict, fields) in results.items():
            with self.subTest(case=name):
                self.assertEqual(verdict, 'PASS', fields)
        self.assertIn('FILEDLG done errors=0', output)
        self.assertIn('FILEDLG protection=noaccess result=PASS', output)
        self.assertEqual(code, 0, output[-4000:])
        self.assertNotIn('unhandled exception', output)
        # A file dialog only names files: the documents are unchanged and
        # Save As created nothing.
        documents = root / 'C/TEST/DOCS'
        self.assertEqual(sorted(p.name for p in documents.iterdir()), ['letter.txt', 'long letter.txt', 'notes.txt'])
        self.assertEqual((documents / 'letter.txt').read_bytes(), b'Dear Ciuki,\r\n')
        self.assertEqual((documents / 'long letter.txt').read_bytes(), b'Long file name.\r\n')
        self.assertEqual((root / 'C/TEST/MRU/recent.txt').read_bytes(), b'Remember this folder.\r\n')

    def test_upstream_wine_filedlg_unit(self):
        """Wine 10.0 dlls/comdlg32/tests/filedlg.c on the production DLLs.
        Gate: no failures beyond upstream Wine's own todo_wine checks;
        the unit must reach its summary without an exception."""
        folder = Path(os.environ.get('CIUKI_COMDLG32_TESTS', wu.CACHE / 'tests-pe'))
        programs = folder / 'programs.json'
        if not programs.is_file() or 'comdlg32' not in json.loads(programs.read_text()):
            self.skipTest('comdlg32 conformance program absent (scripts/win32/wine_upper.py conformance-build)')
        info = json.loads(programs.read_text())['comdlg32']
        exe = folder / info['program']
        self.assertEqual(wu.sha(exe), info['sha256'])
        root = scratch(self) / 'root'
        service = services(self, root)
        # The adapter's fixed environment (h1_services.c) plus the platform
        # Wine's own runs use: todo_wine marks what Wine 10.0 is known to
        # fail, so the counts compare these DLLs with upstream Wine.
        service.environment = ('TEMP=C:\\WINDOWS\\TEMP\0TMP=C:\\WINDOWS\\TEMP\0WINDIR=C:\\WINDOWS\0'
                               'PATH=C:\\WINDOWS;C:\\WINDOWS\\SYSTEM\0WINETEST_PLATFORM=wine\0\0').encode()
        shutil.copyfile(exe, root / 'C/TEST' / exe.name)
        image = 'C:\\TEST\\' + exe.name
        code, output = run(service, image, '"' + image + '" filedlg', 600)
        (OUT / 'conformance-filedlg.log').write_text(output)
        summary = SUMMARY.search(output)
        self.assertIsNotNone(summary, output[-4000:])
        self.assertNotIn('unhandled exception', output)
        executed, todo, flaky, failures, skipped = map(int, summary.groups())
        failed = sorted(set(re.findall(r'^(filedlg\.c:\d+): Test failed', output, re.M)))
        record = {'program_sha256': info['sha256'], 'exit': code, 'executed': executed, 'failures': failures,
                  'skipped': skipped, 'todo': todo, 'flaky': flaky, 'failed_lines': failed}
        wu.dump(OUT / 'conformance.json', record)
        print('comdlg32:filedlg %d executed, %d failures, %d skipped; exit %s' % (executed, failures, skipped, code))
        self.assertEqual(failures, 0, output[-8000:])
        self.assertEqual(code, 0, output[-8000:])


if __name__ == '__main__':
    unittest.main()
