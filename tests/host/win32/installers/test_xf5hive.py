"""fx-xf5: RegSaveKey/RegLoadKey/RegUnLoadKey from a real i386 program, on the H1 adapter.

tests/win32/fixtures/xf5hive/xf5hive.c runs as an i386 PE process with the production DLLs (the ADVAPI32
facade with registry_hive.c, ntdll, kernel32) and the run's host registry service: it saves a branch of
HKEY_CURRENT_USER as a Windows 9x CREG file, loads it under HKEY_USERS, changes it, unloads it (written
back through the open files it handed the service), loads it again and finds the change. Exit 0 and
C:\\WINDOWS\\TEMP\\XF5HIVE.TXT "PASS xf5hive 35 checks", here and in the guest (fx-xf5 round 3: the adapter's
file service keeps the FAT attributes as the kernel does, so no check is skipped).
The same XF5HIVE.EXE is the lead's guest check (docs/validation/fx-xf5.md).

  nice -n 19 python3 -B -m unittest tests.host.win32.installers.test_xf5hive -v
"""
# SPDX-License-Identifier: LGPL-2.1-or-later
from pathlib import Path
import shutil
import sys
import tempfile
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[4]
sys.path.insert(0, str(ROOT))
from scripts.win32 import installer_fixture  # noqa: E402
from tests.host.win32.formats import regfixtures as F  # noqa: E402

OUT = ROOT / 'build/host/win32/installers/xf5hive'
SOURCE = ROOT / 'tests/win32/fixtures/xf5hive/xf5hive.c'
ADVAPI32 = ('RegCreateKeyExA', 'RegOpenKeyExA', 'RegSetValueExA', 'RegQueryValueExA', 'RegCloseKey', 'RegDeleteKeyA',
            'RegSaveKeyA', 'RegLoadKeyA', 'RegUnLoadKeyA', 'RegRestoreKeyA')


def build(directory):
    return installer_fixture.authored_pe(directory, 'xf5hive.exe', SOURCE, {name: 'advapi32' for name in ADVAPI32})


class HiveFixtureTests(unittest.TestCase):
    def test_hive_calls_from_a_program(self):
        from . import test_is5boot
        OUT.mkdir(parents=True, exist_ok=True)
        media = Path(tempfile.mkdtemp(dir=OUT))
        self.addCleanup(shutil.rmtree, media, True)
        scratch = Path(tempfile.mkdtemp(dir=OUT))
        self.addCleanup(shutil.rmtree, scratch, True)
        (scratch / 'build').mkdir()
        shutil.copyfile(build(scratch / 'build'), media / 'XF5HIVE.EXE')
        with patch.object(test_is5boot, 'CD', media):
            service = test_is5boot.cd_services(self, scratch / 'root', 'watchdog=90000')
            # fx-xf5 round 3 (lead decision 3): no /H1 exemption; the adapter keeps the FAT attributes.
            child = service.start('D:\\XF5HIVE.EXE', '"D:\\XF5HIVE.EXE"', 'D:\\')
            code, output = child.finish(120)
        own = test_is5boot.diagnostics(service)
        report = service.root / 'C/WINDOWS/TEMP/XF5HIVE.TXT'
        text = report.read_text() if report.is_file() else '(no report)'
        print(text, end='')
        self.assertTrue(text.startswith('PASS xf5hive 35 checks'), text + '\n' + own[-4000:])
        self.assertEqual(code, 0, own[-4000:])
        self.assertFalse((service.root / 'C/WINDOWS/TEMP/XF5HIVE.DAT').exists())
        self.assertFalse((service.root / 'C/WINDOWS/TEMP/XF5HIVE.DAT.LOG').exists())

    def test_fixture_imports_resolve_to_the_facade(self):
        from scripts.win32 import census, facades
        out = OUT / 'imports'
        shutil.rmtree(out, ignore_errors=True); out.mkdir(parents=True)
        image = build(out)
        facades.build(out / 'builtin')
        for imported in census.inspect(image.read_bytes())['imports']:
            if imported['dll'].lower() != 'advapi32.dll':
                continue
            exports = {n for row in census.inspect((out / 'builtin/advapi32.dll').read_bytes())['exports']
                       for n in row['names']}
            self.assertLessEqual(set(imported['symbols']), exports)
        coverage = __import__('json').loads((out / 'builtin/coverage.json').read_text())['advapi32.dll']
        for name in ('RegSaveKeyA', 'RegLoadKeyA', 'RegUnLoadKeyA', 'RegReplaceKeyA'):
            self.assertEqual(coverage[name], 'implemented')
        self.assertEqual(coverage['RegRestoreKeyA'], 'W21 stub')
        self.assertTrue(callable(F.creg_read))


if __name__ == '__main__':
    unittest.main()
