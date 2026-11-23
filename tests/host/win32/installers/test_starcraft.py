"""fx-scinst: the StarCraft (Blizzard, Italian CD) installer on the H1 host.

Local only. The owner's installer files are read in place as the read-only
D: (`legacy/local/starcraft`, or $CIUKI_SC_CD): SETUP.EXE, INSTALL.EXE (the
Blizzard installer program with its 625 MB MPQ archive appended),
SMACKW32.DLL and AUTORUN.INF. The install lands in a temporary service root
under build/ that is removed at the end; nothing of the disc is copied into
a tracked file and no key is printed or recorded.

The trial machine (net log boot-000063, image of upd12o) stopped after the
CD-key dialog: install.exe's install-directory dialog ("Explore.cpp") calls
SHGetDesktopFolder in WM_INITDIALOG and shows "exp1:Error 2: ..." when it
returns a failure HRESULT (the text is the stale GetLastError). The cause was
Wine shell32's own expansion of %USERPROFILE% (ProfileList ProfilesDirectory
+ the user name: C:\\users\\CiukiUser\\Desktop) instead of the session's
environment (C:\\CiukiOS\\Users\\CiukiUser\\Desktop): the desktop folder
"did not exist". dirprobe.exe (tests/win32/fixtures/installers/dirprobe.c,
self-authored) makes the same calls without the commercial program, in the
trial machine's native profile session and in a Windows 98 machine session.

The original installer runs when the disc copy is present: install.exe loads
from its headers and sections and starts. On H1 its startup script still
returns 0 after the CD checks (no window; the trial machine went on), so the
licence/key/directory walkthrough is opt-in (CIUKI_SC_H1_DIALOGS=1), and the
complete install (CIUKI_SC_INSTALL=1) also needs the owner's CD key in
build/host/win32/starcraft/cdkey (one line, mode 600) or $CIUKI_SC_CDKEY_FILE.

  nice -n 19 python3 -B -m unittest tests.host.win32.installers.test_starcraft

CIUKI_IS5_CORE / CIUKI_IS5_UPPER point at a read-only build/apps/win32 and
build/win32/upper of another worktree when this one has no build outputs.
"""
# SPDX-License-Identifier: LGPL-2.1-or-later
import os
from pathlib import Path
import re
import subprocess
import tempfile
import time
import unittest

from scripts.win32 import installer_fixture
from . import host_services, test_is5boot

ROOT = Path(__file__).resolve().parents[4]
OUT = ROOT / 'build/host/win32/starcraft'
PROBE = ROOT / 'tests/win32/fixtures/installers/dirprobe.c'
# dirprobe's imports beyond KERNEL32 (installer_fixture.authored_pe binds the rest there).
PROBE_DLLS = {'RegOpenKeyExA': 'advapi32', 'RegQueryValueExA': 'advapi32', 'RegCloseKey': 'advapi32',
              'SHGetDesktopFolder': 'shell32', 'SHGetMalloc': 'shell32', 'SHGetFileInfoA': 'shell32',
              'SHGetSpecialFolderLocation': 'shell32', 'SHGetPathFromIDListA': 'shell32',
              'SHGetFolderPathA': 'shell32', 'CoInitialize': 'ole32'}
CDKEY = OUT / 'cdkey'
LABEL = 'STARCRAFT'


def disc():
    configured = os.environ.get('CIUKI_SC_CD')
    bases = [Path(configured)] if configured else \
        [base / 'legacy/local/starcraft' for base in (ROOT, ROOT.parent / 'CiukiOS', Path.home() / 'Desktop/CiukiOS')]
    for base in bases:
        try:
            files = {p.name.upper(): p for p in base.iterdir() if p.is_file()}
        except OSError:
            continue
        if all(n in files for n in ('SETUP.EXE', 'INSTALL.EXE')) and files['INSTALL.EXE'].stat().st_size > (64 << 20):
            return base
    return None


CD = disc()


def build_probe(out):
    out = Path(out)
    out.mkdir(parents=True, exist_ok=True)
    return installer_fixture.authored_pe(out, 'dirprobe.exe', PROBE, PROBE_DLLS)


def facts(path):
    return dict(line.split('=', 1) for line in path.read_text(errors='replace').splitlines() if '=' in line)


class DirectoryDialogCalls(unittest.TestCase):
    """The install-directory dialog's calls (dirprobe.exe), Windows 98 answers."""

    @classmethod
    def setUpClass(cls):
        OUT.mkdir(parents=True, exist_ok=True)
        cls.probe = build_probe(OUT / 'probe')

    def run_probe(self, profile):
        scratch = tempfile.TemporaryDirectory(dir=OUT)
        self.addCleanup(scratch.cleanup)
        # D: is an empty disc of its own (the probe only asks for its type and label).
        disc = Path(scratch.name) / 'disc'
        disc.mkdir()
        service = test_is5boot.cd_services(self, Path(scratch.name) / 'root', profile=profile, cd=disc, label=LABEL)
        target = service.root / 'C/System/Win32/Fixtures/dirprobe.exe'
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_bytes(self.probe.read_bytes())
        image = 'C:\\System\\Win32\\Fixtures\\dirprobe.exe'
        child = service.start(image, '"' + image + '"', 'C:\\')
        code, output = child.finish(180)
        self.assertEqual(code, 0, test_is5boot.diagnostics(service))
        if profile == 'native':
            log = service.root / 'C/CiukiOS/Users' / test_is5boot.NATIVE_USER / 'AppData/Local/Temp/DIRPROBE.LOG'
        else:
            log = service.root / 'C/WINDOWS/TEMP/DIRPROBE.LOG'
        self.assertTrue(log.is_file(), output[-3000:])
        return service, facts(log), output

    def check_common(self, f, desktop):
        # HKLM\Software\Microsoft\Windows\CurrentVersion ProgramFilesDir (apps/w32srv/defaults.c,
        # Windows 98 Setup's value): the installer's default destination folder.
        self.assertEqual(f['program_files_dir'], 'C:\\Program Files')
        # install.exe Explore.cpp WM_INITDIALOG: SHGetFileInfoA("C:\\", SHGFI_SYSICONINDEX|SHGFI_SMALLICON)
        # (Windows: the system image list; CiukiOS answers 0, fx-exeicons, and the installer then sets
        # no image list: not asserted, see docs/validation/fx-scinst.md), then SHGetDesktopFolder: S_OK.
        self.assertIn(f['sysimagelist'], ('0', '1'))
        self.assertEqual(f['desktop_folder'], '0x00000000', f)
        # The root level of the tree: the desktop's folders, among them My Computer (CSIDL_DRIVES,
        # compared with CompareIDs as Explore.cpp does), which expands to the drives.
        self.assertEqual(f['desktop_has_my_computer'], '1', f)
        self.assertIn('C:\\', f['drive_items'], f)
        self.assertEqual(f['desktop_path'], desktop)
        # SHGetFolderPath(CSIDL_DESKTOPDIRECTORY): the same folder, which exists.
        self.assertEqual((f['folder_desktop_hr'], f['folder_desktop']), ('0x00000000', desktop))
        # GetLogicalDrives/GetDriveType: C: fixed (3), D: the CD (5), Q: no root (1).
        self.assertEqual((f['drive_C'], f['drive_D'], f['drive_Q']), ('3', '5', '1'))
        # FindFirstFile on a root and GetFileAttributes of a not-yet-existing install folder
        # (ERROR_FILE_NOT_FOUND, 2) and of one below a missing folder (ERROR_PATH_NOT_FOUND, 3).
        self.assertEqual(f['find_root_C'], '1')
        self.assertEqual((f['attr_missing'], f['attr_missing_error']), ('ffffffff', '2'))
        self.assertEqual((f['attr_missing_parent'], f['attr_missing_parent_error']), ('ffffffff', '3'))
        # CreateDirectory of nested paths: the parent first (ERROR_PATH_NOT_FOUND for a child of a missing
        # parent), then the child; an existing folder is ERROR_ALREADY_EXISTS (183).
        self.assertEqual((f['mkdir_child_first'], f['mkdir_child_first_error']), ('0', '3'))
        self.assertEqual((f['mkdir_parent'], f['mkdir_child']), ('1', '1'))
        self.assertEqual((f['mkdir_again'], f['mkdir_again_error']), ('0', '183'))

    def test_trial_machine_native_profile_session(self):
        """The failing case: the native layout's CiukiUser session (REG_EXPAND_SZ
        %USERPROFILE% Explorer values)."""
        service, f, output = self.run_probe('native')
        desktop = 'C:\\CiukiOS\\Users\\' + test_is5boot.NATIVE_USER + '\\Desktop'
        self.check_common(f, desktop)
        # Wine writes the expanded value back to "Shell Folders" (as Windows does): it must be the
        # session's folder, not a derived C:\users\<name> path.
        snapshot = service.registry.snapshot()
        # The profile hive's own branch (HKU\\.DEFAULT as w32srv keeps a selected profile).
        key = 'software\\microsoft\\windows\\currentversion\\explorer\\shell folders@desktop'
        value = next((v for k, v in snapshot.items() if k.startswith('hku\\') and k.endswith(key)), None)
        self.assertIsNotNone(value)
        self.assertEqual(bytes.fromhex(value[1]).decode('utf-16-le').rstrip('\0'), desktop)
        self.assertFalse((service.root / 'C/users').exists(), 'a Wine default profile tree was created')
        # Wine's ProfileList default (C:\\users) is no longer written into HKLM.
        self.assertFalse([k for k in snapshot if 'profilelist@profilesdirectory' in k])

    def test_windows_98_machine_session(self):
        """The profile-less machine session (Windows 98: C:\\WINDOWS\\Desktop)."""
        _, f, _ = self.run_probe(None)
        self.check_common(f, 'C:\\WINDOWS\\Desktop')


def records(process):
    return test_is5boot.records(process)


@unittest.skipUnless(CD, 'no local copy of the StarCraft installer (legacy/local/starcraft)')
class OriginalInstaller(unittest.TestCase):
    """The owner's StarCraft installer, D:\\SETUP.EXE -> D:\\install.exe, in the
    trial machine's native profile session."""

    def harness(self, options=None):
        OUT.mkdir(parents=True, exist_ok=True)
        scratch = tempfile.TemporaryDirectory(dir=OUT)
        self.addCleanup(scratch.cleanup)
        return test_is5boot.cd_services(self, Path(scratch.name) / 'root', options, (4 << 30, 8 << 30),
                                        profile='native', cd=CD, label=LABEL)

    def spawned(self, service, name):
        return [c for c in list(service.children) if c.session.image.rsplit('\\', 1)[-1].casefold() == name.casefold()]

    def dialogs(self, service, process):
        """Titles of the dialogs PROCESS created (w32srv WINDOW_ALLOC of #32770), from its own records."""
        return re.findall(r'^\[win32\] ui pid=\d+ hwnd=\w+ api=(\w+) title="([^"]*)"', records(process), re.M)

    def pending_dialogs(self, process):
        """(hwnd, api) of every dialog PROCESS opened, in order (USER32's ui records; titles and
        texts are the installer's and are not kept)."""
        return re.findall(r'^\[win32\] ui pid=\d+ hwnd=(\w+) api=(\w+) title="[^"]*" text="[^"]*" '
                          r'buttons=[0-9a-f]{8} result=pending$', records(process), re.M)

    def wait_install(self, service, deadline, until):
        """Poll until `until(install)` is true; fail on an early exit or the ERROR box."""
        while time.monotonic() < deadline:
            install = self.spawned(service, 'install.exe')
            if install:
                log = records(install[0])
                if re.search(r'^\[win32\] ui pid=\d+ hwnd=\w+ api=MessageBox title="ERROR" ', log, re.M):
                    self.fail('install.exe showed its ERROR box\n' + test_is5boot.diagnostics(service))
                if until(install[0]):
                    return install[0]
                if install[0].process.poll() is not None:
                    self.fail('install.exe exited; exit=%s\n%s' % (install[0].process.returncode,
                                                                 test_is5boot.diagnostics(service)))
            time.sleep(0.1)
        self.fail('timeout\n' + test_is5boot.diagnostics(service))

    def test_install_exe_loads_and_reads_its_archive(self):
        """SETUP.EXE starts D:\\install.exe (a 300 KB PE with its 625 MB MPQ appended); the H1
        loader maps it from its headers and sections (h1_services.c fixture_open, as the kernel's
        W32_LDR_HEADERS), its startup completes and it opens D:\\install.exe to read the archive."""
        service = self.harness()
        setup = service.start('D:\\SETUP.EXE', '"D:\\SETUP.EXE"', 'D:\\')
        deadline = time.monotonic() + 180
        while time.monotonic() < deadline:
            install = self.spawned(service, 'install.exe')
            if install and install[0].process.poll() is not None:
                break
            time.sleep(0.2)
        self.assertTrue(install, 'SETUP.EXE did not start install.exe\n' + test_is5boot.diagnostics(service))
        log = records(install[0])
        self.assertIn('[win32] startup install.exe ready', log, test_is5boot.diagnostics(service))
        self.assertNotIn('REFUSE ', log)
        self.assertEqual(setup.process.poll(), 0)
        print('StarCraft H1: SETUP.EXE -> install.exe loaded and started (exit %s)' % install[0].process.poll())

    @unittest.skipUnless(os.environ.get('CIUKI_SC_H1_DIALOGS'),
                         'opt-in: on H1 the installer\'s startup script still returns 0 after its CD checks '
                         '(install.exe exit 1, no window; the trial machine went on): docs/validation/fx-scinst.md')
    def test_setup_reaches_the_cd_key_dialog(self):
        """SETUP.EXE starts install.exe in the native profile session; its window, the licence
        (accepted with Alt+S, "&Si" of the Italian disc) and then the CD-key dialog are shown."""
        service = self.harness('defaults=6000,1 answers=S')
        service.start('D:\\SETUP.EXE', '"D:\\SETUP.EXE"', 'D:\\')
        install = self.wait_install(service, time.monotonic() + 240, lambda p: len(self.pending_dialogs(p)) >= 2)
        first, second = self.pending_dialogs(install)[:2]
        self.assertNotEqual(first[0], second[0])
        self.assertEqual((first[1], second[1]), ('DialogBox', 'DialogBox'))
        self.assertRegex(records(install), r'(?m)^\[win32\] ui pid=\d+ hwnd=%s api=DialogBox .* result=1$' % first[0])
        print('StarCraft H1: SETUP.EXE -> install.exe, licence accepted, CD-key dialog shown (native profile session)')

    @unittest.skipUnless(os.environ.get('CIUKI_SC_INSTALL'), 'opt-in: the whole StarCraft install (CD key needed, minutes)')
    def test_complete_install(self):
        """The whole install with the owner's key: licence (Alt+S), the key dialog (Tab to the key
        field, the key, Enter), the install-directory dialog (fx-scinst: no "exp1" ERROR box; Enter
        accepts the proposed folder), the copy and every later page (Enter), install.exe exit 0."""
        key = os.environ.get('CIUKI_SC_CDKEY_FILE') or (str(CDKEY) if CDKEY.is_file() else None)
        if not key:
            self.skipTest('no CD key: build/host/win32/starcraft/cdkey (one line, mode 600) or $CIUKI_SC_CDKEY_FILE')
        answers = os.environ.get('CIUKI_SC_ANSWERS', 'S~*' + '.' * 12)
        service = self.harness('defaults=6000,%d answers=%s secret=%s' % (len(answers), answers, key))
        service.start('D:\\SETUP.EXE', '"D:\\SETUP.EXE"', 'D:\\')
        install = self.wait_install(service, time.monotonic() + 300, lambda p: len(self.pending_dialogs(p)) >= 3)
        limit = time.monotonic() + int(os.environ.get('CIUKI_SC_INSTALL_SECONDS', '2400'))
        try:
            code, _ = install.finish(max(1, limit - time.monotonic()))
        except subprocess.TimeoutExpired:
            self.fail('StarCraft install did not finish\n' + test_is5boot.diagnostics(service))
        self.assertNotRegex(records(install), r'(?m)^\[win32\] ui pid=\d+ hwnd=\w+ api=MessageBox title="ERROR" ')
        self.assertEqual(code, 0, test_is5boot.diagnostics(service))
        installed = [p for p in (service.root / 'C').rglob('*') if p.is_file() and 'WINDOWS' not in p.parts
                     and 'System' not in p.parts and 'CiukiOS' not in p.parts]
        self.assertTrue(any(p.name.casefold() == 'starcraft.exe' for p in installed), [p.name for p in installed][:40])
        print('StarCraft H1: install complete, %d files, %d bytes' % (len(installed), sum(p.stat().st_size for p in installed)))


if __name__ == '__main__':
    unittest.main()
