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
from its headers and sections and starts. On H1 it exits 1 after the CD
checks because the private copy is damaged (fx-scrun: from byte 359,497,728
one 2048-byte sector repeats to the end, so the MPQ hash and block tables at
the end of INSTALL.EXE do not decrypt), so the
licence/key/directory walkthrough is opt-in (CIUKI_SC_H1_DIALOGS=1), and the
complete install (CIUKI_SC_INSTALL=1) also needs the owner's CD key in
build/host/win32/starcraft/cdkey (one line, mode 600) or $CIUKI_SC_CDKEY_FILE.

  nice -n 19 python3 -B -m unittest tests.host.win32.installers.test_starcraft

fx-scrun: StarCraft.exe reported its disc missing on the trial machine
(upd12p) because Storm's CD check (SFileOpenArchive of the disc archive)
rejected CiukiOS's CD volume flags (FILE_UNICODE_ON_DISK); cdprobe.exe
(tests/win32/fixtures/installers/cdprobe.c, self-authored) makes the CD scan,
the check and the archive open with the production KERNEL32 (CdArchiveCalls).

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
# fx-scrun: the CD-archive probe (Storm's SFileOpenArchive CD check and header
# search, the CD scan, handle queries); every import is KERNEL32's.
CDPROBE = ROOT / 'tests/win32/fixtures/installers/cdprobe.c'
PROBE_TEXT = b'CiukiOS fx-scrun CD archive probe'
HEADER_OFFSET = 0x40000


def mpq_table():
    """The MoPaQ 1.0 encryption table (StormLib, "The MoPaQ File Format 1.0")."""
    table, seed = [0] * 0x500, 0x00100001
    for index in range(0x100):
        for step in range(5):
            seed = (seed * 125 + 3) % 0x2AAAAB
            high = (seed & 0xFFFF) << 16
            seed = (seed * 125 + 3) % 0x2AAAAB
            table[index + step * 0x100] = high | (seed & 0xFFFF)
    return table


MPQ_TABLE = mpq_table()


def mpq_hash(text, kind):
    a, b = 0x7FED7FED, 0xEEEEEEEE
    for c in text.upper().encode('ascii'):
        a = (MPQ_TABLE[kind * 0x100 + c] ^ (a + b)) & 0xFFFFFFFF
        b = (c + a + b + (b << 5) + 3) & 0xFFFFFFFF
    return a


def mpq_encrypt(data, key):
    import struct
    words = struct.unpack('<%dI' % (len(data) // 4), data)
    out, key2 = [], 0xEEEEEEEE
    for word in words:
        key2 = (key2 + MPQ_TABLE[0x400 + (key & 0xFF)]) & 0xFFFFFFFF
        out.append(word ^ ((key + key2) & 0xFFFFFFFF))
        key = ((((~key) << 21) + 0x11111111) | (key >> 11)) & 0xFFFFFFFF
        key2 = (word + key2 + (key2 << 5) + 3) & 0xFFFFFFFF
    return struct.pack('<%dI' % len(out), *out)


def install_exe(offset=HEADER_OFFSET):
    """A self-authored stand-in for a Blizzard disc's INSTALL.EXE: an 'MZ'
    stub, then at OFFSET (a multiple of 512) a MoPaQ 1.0 archive with
    PROBE.TXT, a 16-entry hash table and a 1-entry block table encrypted
    with the standard keys; archive size = file size - offset."""
    import struct
    hashes = bytearray(b'\xff' * 16 * 16)
    slot = mpq_hash('PROBE.TXT', 0) & 15
    struct.pack_into('<IIHHI', hashes, slot * 16, mpq_hash('PROBE.TXT', 1), mpq_hash('PROBE.TXT', 2), 0, 0, 0)
    hash_at = 32 + len(PROBE_TEXT) + 3          # an unaligned table, as archives place them
    block_at = hash_at + len(hashes)
    size = block_at + 16
    header = struct.pack('<4sIIHHIIII', b'MPQ\x1a', 32, size, 0, 3, hash_at, block_at, 16, 1)
    blocks = struct.pack('<IIII', 32, len(PROBE_TEXT), len(PROBE_TEXT), 0x80000000)
    body = header + PROBE_TEXT + bytes(3) + mpq_encrypt(bytes(hashes), mpq_hash('(hash table)', 3)) + \
        mpq_encrypt(blocks, mpq_hash('(block table)', 3))
    return b'MZ' + bytes(offset - 2) + body


def storm_fold(flags, free_clusters, bytes_per_sector, filesystem, drive_type):
    """Storm's CD check value (INSTALL.EXE 0x419e52): 0x1f00 or 0x805 is a CD."""
    import struct
    first = struct.unpack('<I', (filesystem.encode() + bytes(4))[:4])[0]
    v = (flags & 4) ^ free_clusters ^ bytes_per_sector ^ first ^ drive_type
    return (v ^ (v >> 16)) & 0xFFFF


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


class StormCdCheck(unittest.TestCase):
    """fx-scrun: the arithmetic of Storm's CD check on Windows' and CiukiOS's answers."""

    def test_fold(self):
        # Windows (Wine 10.0 ISO 9660; Microsoft CDFS without Joliet): no FILE_UNICODE_ON_DISK.
        self.assertEqual(storm_fold(0x80000, 0, 2048, 'CDFS', 5), 0x1F00)
        # CiukiOS before fx-scrun: FILE_CASE_PRESERVED_NAMES | FILE_UNICODE_ON_DISK | FILE_READ_ONLY_VOLUME.
        self.assertEqual(storm_fold(0x80006, 0, 2048, 'CDFS', 5), 0x1F04)
        # A hard disk, or a CD answering 512-byte sectors, is not the disc.
        self.assertNotIn(storm_fold(6, 1000, 512, 'FAT32', 3), (0x1F00, 0x805))
        self.assertNotIn(storm_fold(0x80000, 0, 512, 'CDFS', 5), (0x1F00, 0x805))


class CdArchiveCalls(unittest.TestCase):
    """fx-scrun: StarCraft's CD check and archive open (cdprobe.exe) on H1 with the production
    KERNEL32, D: a CD-ROM drive with the disc's label."""

    @classmethod
    def setUpClass(cls):
        OUT.mkdir(parents=True, exist_ok=True)
        cls.probe = installer_fixture.authored_pe(OUT / 'probe', 'cdprobe.exe', CDPROBE, {})

    def run_probe(self, disc_folder=None):
        scratch = tempfile.TemporaryDirectory(dir=OUT)
        self.addCleanup(scratch.cleanup)
        disc = Path(disc_folder) if disc_folder else Path(scratch.name) / 'disc'
        if not disc_folder:
            disc.mkdir()
            (disc / 'INSTALL.EXE').write_bytes(install_exe())
        service = test_is5boot.cd_services(self, Path(scratch.name) / 'root', cd=disc, label=LABEL)
        target = service.root / 'C/System/Win32/Fixtures/cdprobe.exe'
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_bytes(self.probe.read_bytes())
        image = 'C:\\System\\Win32\\Fixtures\\cdprobe.exe'
        child = service.start(image, '"' + image + '"', 'C:\\')
        code, output = child.finish(600)
        self.assertEqual(code, 0, test_is5boot.diagnostics(service))
        log = service.root / 'C/WINDOWS/TEMP/CDPROBE.LOG'
        self.assertTrue(log.is_file(), output[-3000:])
        return facts(log), output

    def test_cd_check_and_archive_open(self):
        f, output = self.run_probe()
        # GetFileType of NULL / INVALID_HANDLE_VALUE: FILE_TYPE_UNKNOWN, ERROR_INVALID_HANDLE (the
        # C runtime's _ioinit), answered by KERNEL32 without a kernel file-fail record.
        self.assertEqual((f['null_type'], f['null_type_error']), ('0', '6'))
        self.assertEqual((f['invalid_type'], f['invalid_type_error']), ('0', '6'))
        self.assertNotIn('api=GetFileType', output)
        # The CD scan: D: is DRIVE_CDROM; Storm's check reads CDFS, no FILE_UNICODE_ON_DISK,
        # 2048 bytes per sector, no free clusters: 0x1f00 (before fx-scrun 0x1f04: disc "missing").
        self.assertEqual(f['drive_D'], '5', f)
        self.assertEqual((f['cd_type'], f['cd_flags'], f['cd_fs'], f['cd_bps'], f['cd_free'], f['cd_queries']),
                         ('5', '00080000', 'CDFS', '2048', '0', '1'), f)
        self.assertEqual((f['cd_fold'], f['cd_check']), ('1f00', '1'), f)
        # SFileOpenArchive: the header 512-byte search to the archive, its encrypted tables, PROBE.TXT.
        self.assertEqual(f['archive_path'], 'D:\\INSTALL.EXE')
        self.assertEqual((f['header_found'], f['header_offset'], f['header_reads']),
                         ('1', str(HEADER_OFFSET), str(HEADER_OFFSET // 512 + 1)), f)
        self.assertEqual((f['tables_valid'], f['probe_found'], f['probe_text'], f['archive']), ('1', '1', '1', 'opened'), f)
        # The handle: GetFileInformationByHandle (size, one link), GetFileType FILE_TYPE_DISK.
        self.assertEqual((f['handle_info'], f['handle_size'], f['handle_links'], f['handle_type']),
                         ('1', f['archive_file_size'], '1', '1'), f)
        self.assertEqual(f['cd_label'], LABEL)
        print('StarCraft H1: CD check 0x%s, archive at %s opened, PROBE.TXT read' % (f['cd_fold'], f['header_offset']))

    @unittest.skipUnless(CD, 'no local copy of the StarCraft installer (legacy/local/starcraft)')
    def test_owner_disc_copy(self):
        """The owner's INSTALL.EXE copy as D:: the CD check passes and the archive header is found at
        260096 (8 + 508 reads). Its hash/block tables lie in the copy's damaged tail (from byte
        359,497,728 one 2048-byte sector repeats to the end; docs/validation/fx-scrun.md), so they
        do not decrypt: reported, not asserted."""
        f, _ = self.run_probe(CD)
        self.assertEqual((f['cd_fold'], f['cd_check']), ('1f00', '1'), f)
        self.assertEqual((f['header_found'], f['header_offset']), ('1', '260096'), f)
        print('StarCraft H1 (owner copy): CD check 0x%s, header at %s, tables_valid=%s' %
              (f['cd_fold'], f['header_offset'], f.get('tables_valid')))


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
                         'opt-in: the private INSTALL.EXE copy is damaged from byte 359,497,728 (one sector '
                         'repeated to the end), so its MPQ tables do not decrypt and install.exe exits 1 on H1; '
                         'needs a verified copy of the disc (docs/validation/fx-scrun.md)')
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
