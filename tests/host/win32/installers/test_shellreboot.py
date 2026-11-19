"""fx-inst-shellreboot: an authored installer-style probe through the H1 services.

shellaudit.exe (tests/win32/fixtures/installers/shellaudit.c) makes the calls
of a 1996-2004 installer: GetTempPath, GetDriveType, GetDiskFreeSpace(Ex),
GetVolumeInformation, MoveFileEx(MOVEFILE_DELAY_UNTIL_REBOOT), a WININIT.INI
[rename] section, the Uninstall key, a SharedDLLs count, RunOnce and RunOnceEx.
The production kernel32/advapi32 answer in H1; the production restart (w32srv
journal, WININIT.INI pass, RunOnce/RunOnceEx hand-off) then processes it. The
expected values are Windows 98 SE's (sources in docs/validation/fx-inst-shellreboot.md).
No commercial bytes; never QEMU.

  nice -n 19 python3 -B -m unittest tests.host.win32.installers.test_shellreboot

With a local `make upper` missing, CIUKI_IS5_UPPER names another tree's
qualified build (read-only), as for census.py.
"""
# SPDX-License-Identifier: MIT
import os
from pathlib import Path
import shutil
import tempfile
import unittest

from scripts.win32 import installer_fixture as fixture
from scripts.win32 import shellaudit_fixture
from . import host_services
from . import test_flow_fixtures as flow

ROOT = Path(__file__).resolve().parents[4]
OUT = flow.OUT
SOURCE = ROOT / 'tests/win32/fixtures/installers/shellaudit.c'


def utf16(text):
    return text.encode('utf-16-le') + b'\0\0'


class ShellRebootTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        from tests.host.win32.wine import test_wine_upper as upper
        cls.upper, cls.saved = upper, upper.BUILD
        upper.BUILD = Path(os.environ.get('CIUKI_IS5_UPPER', upper.BUILD))
        OUT.mkdir(parents=True, exist_ok=True)
        cls.fixtures = OUT / 'fixtures'
        try:
            fixture.build(cls.fixtures)
        except FileNotFoundError as error:
            raise unittest.SkipTest(str(error)) from error
        (OUT / 'shellreboot').mkdir(parents=True, exist_ok=True)
        cls.probe = shellaudit_fixture.build(OUT / 'shellreboot')

    @classmethod
    def tearDownClass(cls):
        cls.upper.BUILD = cls.saved

    def run_probe(self, action, args='', desktop=False):
        program = flow.h1_program(self.fixtures, self)
        library, _, _ = host_services.build_bridge(OUT / 'services')
        with tempfile.TemporaryDirectory(dir=OUT) as root:
            service = host_services.Services(root, library, program)
            try:
                shutil.copyfile(self.probe, service.root / 'C/System/Win32/Fixtures/shellaudit.exe')
                shutil.copyfile(self.fixtures / 'child.exe', service.root / 'C/System/Win32/Fixtures/child.exe')
                image = 'C:\\System\\Win32\\Fixtures\\shellaudit.exe'
                child = service.start(image, '"' + image + '"' + (' ' + args if args else ''), desktop=desktop)
                code, output = child.finish(120)
                if service.failures:
                    raise RuntimeError(str(service.failures))
                self.assertEqual(code, 0, output[-4000:])
                log = (service.root / 'C/WINDOWS/TEMP/SHELLAUD.LOG').read_text().splitlines()
                action(service, dict(line.split('=', 1) for line in log))
            finally:
                service.close()

    def test_answers_are_windows_98_se_values(self):
        def check(service, facts):
            # GetVersion of Windows 98 SE: platform 9x bits, 4.10 (Wine kernelbase/version.c).
            self.assertEqual(int(facts['version']), 0xC0000A04)
            # GetTempPath: the default environment's TMP/TEMP directory (it exists), trailing backslash
            # (Platform SDK GetTempPath Remarks; Resource Kit chapter 5: tmp=temp=c:\windows\temp).
            self.assertEqual((facts['temp'], int(facts['temp_length']), facts['temp_exists']), ('C:\\WINDOWS\\TEMP\\', 16, '1'))
            self.assertEqual((facts['drive_c'], facts['drive_q']), ('3', '1'))   # DRIVE_FIXED, DRIVE_NO_ROOT_DIR
            # GetDiskFreeSpace (KB 231497): at most 65536 clusters and 2 GB; a trailing backslash is required.
            spc, bps, total, free = (int(facts[k]) for k in ('spc', 'bps', 'total_clusters', 'free_clusters'))
            self.assertEqual(bps, 512)
            self.assertLessEqual(total, 65536)
            self.assertLessEqual(spc * bps * total, 2 ** 31)
            self.assertEqual((spc * bps * total, spc * bps * free), (256 << 20, 128 << 20))   # the fixture volume is below 2 GB
            self.assertEqual((facts['free_space_no_slash'], facts['free_space_no_slash_error']), ('0', '3'))
            # GetDiskFreeSpaceEx is exact.
            self.assertEqual((int(facts['ex_total']), int(facts['ex_available']), int(facts['ex_free'])), (256 << 20, 128 << 20, 128 << 20))
            self.assertEqual((facts['volume_label'], facts['volume_fs'], facts['volume_component']), ('CIUKI-FIXTURE', 'FAT32', '255'))
            # MoveFileEx(MOVEFILE_DELAY_UNTIL_REBOOT) fails on Windows 9x (ERROR_CALL_NOT_IMPLEMENTED), so
            # installers write WININIT.INI themselves (Microsoft KB Q140570).
            self.assertEqual((facts['delay_move'], facts['delay_move_error'], facts['wininit_absent']), ('0', '120', '1'))
        self.run_probe(check)

    def test_the_image_probe_copies_its_own_restart_children(self):
        """fx-inst-acceptance: in the image shellaudit.exe has no help from a test, it copies the
        authored child.exe it sits beside to the RunOnce/RunOnceEx targets."""
        def check(service, facts):
            self.assertEqual((facts['copy_once'], facts['copy_ex']), ('1', '1'))
            temp = service.root / 'C/WINDOWS/TEMP'
            child = (self.fixtures / 'child.exe').read_bytes()
            self.assertEqual(((temp / 'ONCE.EXE').read_bytes(), (temp / 'EX.EXE').read_bytes()), (child, child))
            start = len(service.trace)
            service.restart()
            spawned = [row[1] for row in service.trace[start:] if row[0] == 'spawn']
            self.assertEqual(spawned, ['C:\\WINDOWS\\TEMP\\ONCE.EXE', 'C:\\WINDOWS\\TEMP\\EX.EXE'])
        self.run_probe(check)

    def test_program_manager_conversation(self):
        """`shellaudit progman`: DDEML CreateGroup + AddItem + the Groups request, as an installer does."""
        def check(service, facts):
            for name in ('progman_init', 'progman_connect', 'progman_create', 'progman_additem', 'progman_groups_listed'):
                self.assertEqual(facts.get(name), '1', (name, facts))
            links = sorted(p.relative_to(service.root).as_posix() for p in service.root.rglob('*.lnk'))
            self.assertEqual(links, ['C/WINDOWS/Start Menu/Programs/Ciuki Audit/Audit Item.lnk'])
        # DDEML needs a window for the client (the stand-in desktop of the game-exec adapter).
        self.run_probe(check, 'progman', desktop=True)

    def test_registrations_survive_and_the_restart_processes_them(self):
        def check(service, facts):
            snapshot = service.registry.snapshot()
            base = 'hklm\\software\\microsoft\\windows\\currentversion\\'
            self.assertEqual(snapshot[base + 'uninstall\\ciukishellaudit@displayname'][1], utf16('Ciuki Shell Audit').hex())
            self.assertEqual(snapshot[base + 'uninstall\\ciukishellaudit@uninstallstring'][1], utf16('C:\\WINDOWS\\TEMP\\UNINST.EXE').hex())
            self.assertEqual(snapshot[base + 'uninstall\\ciukishellaudit@displayicon'][1], utf16('C:\\WINDOWS\\TEMP\\UNINST.EXE,0').hex())
            self.assertEqual(snapshot[base + 'shareddlls@c:\\windows\\system\\ciukiaud.dll'], [4, '02000000'])   # count 2
            temp = service.root / 'C/WINDOWS/TEMP'
            self.assertIn('[rename]', (service.root / 'C/WINDOWS/WININIT.INI').read_text())
            for name in ('ONCE.EXE', 'EX.EXE'):
                shutil.copyfile(self.fixtures / 'child.exe', temp / name)
            start = len(service.trace)
            service.restart()
            spawned = [row[1] for row in service.trace[start:] if row[0] == 'spawn']
            # HKLM RunOnce first, then RunOnceEx "||command" (Microsoft KB 179365 / KB 232509); the
            # "dll|function" entry is consumed without a process.
            self.assertEqual(spawned, ['C:\\WINDOWS\\TEMP\\ONCE.EXE', 'C:\\WINDOWS\\TEMP\\EX.EXE'])
            # WININIT.INI [rename]: NUL deletes, "dest=source" moves; the file is retired as WININIT.BAK.
            self.assertFalse((temp / 'OLD.TMP').exists() or (temp / 'NEW.TMP').exists())
            self.assertEqual((temp / 'FINAL.DAT').read_text(), 'new')
            self.assertTrue((service.root / 'C/WINDOWS/WININIT.BAK').is_file())
            self.assertFalse((service.root / 'C/WINDOWS/WININIT.INI').exists())
            after = service.registry.snapshot()
            self.assertFalse([k for k in after if '\\runonce' in k and '@' in k])   # deleted before they ran
            self.assertIn(base + 'uninstall\\ciukishellaudit@displayname', after)
            self.assertEqual(after[base + 'shareddlls@c:\\windows\\system\\ciukiaud.dll'], [4, '02000000'])
        self.run_probe(check)


if __name__ == '__main__':
    unittest.main()
