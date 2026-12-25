"""IS5 bootstrap host checks; the commercial CD is optional and read-only."""
# SPDX-License-Identifier: LGPL-2.1-or-later
from pathlib import Path
import errno
import os
import re
import shutil
import struct
import subprocess
import tempfile
import time
import unittest
from unittest.mock import patch

from . import host_services

ROOT = Path(__file__).resolve().parents[4]
HERE = Path(__file__).resolve().parent
# The owner's Half-Life disc as mounted on the workstation; CIUKI_HL_CD names
# another local copy of it (a directory named after the volume label, e.g.
# an extracted image under the ignored build/), never a tracked path.
CD = Path(os.environ.get('CIUKI_HL_CD', '/run/media/peronslayer/Halflife'))
OUT = ROOT / 'build/host/win32/is5boot'
_WORK = {}   # cd_services(): the private build folder of this process for each OUT


def require_cd_files(test, *names):
    """A leftover mount point or incomplete local disc is not test media.

    Check only the inputs this exercise needs, before any build or PE launch.
    Once admitted, extraction, execution and dialog failures remain failures.
    """
    try:
        files = {p.name.upper(): p for p in CD.iterdir() if p.is_file()}
        for name in names:
            path = files.get(name.upper())
            if path is None:
                test.skipTest('original Half-Life CD input missing: ' + name)
            with path.open('rb') as source:
                if not source.read(1):
                    test.skipTest('original Half-Life CD input empty: ' + name)
    except OSError:
        test.skipTest('original Half-Life CD inputs are not readable')
    return files


class MediaPrerequisiteTests(unittest.TestCase):
    def test_missing_or_incomplete_disc_skips(self):
        OUT.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(dir=OUT) as folder:
            root = Path(folder)
            for disc in (root / 'absent', root):
                with self.subTest(disc=disc.name), patch(__name__ + '.CD', disc):
                    with self.assertRaises(unittest.SkipTest):
                        require_cd_files(self, 'SETUP.EXE')
            (root / 'setup.exe').write_bytes(b'MZ')
            with patch(__name__ + '.CD', root):
                with self.assertRaises(unittest.SkipTest):
                    require_cd_files(self, 'SETUP.EXE', '_INST32I.EX_')
                (root / '_inst32i.ex_').touch()
                with self.assertRaises(unittest.SkipTest):
                    require_cd_files(self, 'SETUP.EXE', '_INST32I.EX_')

    def test_readable_inputs_use_case_insensitive_disc_names(self):
        OUT.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(dir=OUT) as folder:
            root = Path(folder)
            setup = root / 'setup.exe'
            setup.write_bytes(b'MZ')
            with patch(__name__ + '.CD', root):
                self.assertEqual(require_cd_files(self, 'SETUP.EXE')['SETUP.EXE'], setup)

    def test_incomplete_disc_never_starts_harness(self):
        OUT.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(dir=OUT) as folder:
            with patch(__name__ + '.CD', Path(folder)), patch(__name__ + '.cd_services') as start:
                case = LocalEngineTests('test_original_setup_to_first_dialog')
                with self.assertRaises(unittest.SkipTest):
                    case.harness()
                start.assert_not_called()


class BootstrapTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        OUT.mkdir(parents=True, exist_ok=True)
        cls.binary = OUT / 'units'
        command = ['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                   '-fno-sanitize-recover=all', ROOT / 'sdk/win32/is5boot/archive.c',
                   ROOT / 'sdk/win32/is5boot/handoff.c', HERE / 'is5boot_test.c']
        subprocess.run([*command, '-fsanitize=undefined', '-o', cls.binary], check=True)
        cls.sanitized = OUT / 'units-asan'
        subprocess.run([*command, '-fsanitize=address,undefined', '-o', cls.sanitized], check=True)

    def test_address_and_leak_sanitizers(self):
        result = subprocess.run([self.sanitized], capture_output=True, text=True)
        if 'LeakSanitizer has encountered a fatal error' in result.stderr:
            self.skipTest('LeakSanitizer cannot inspect threads in this sandbox; leak detection was not disabled')
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_synthetic(self):
        subprocess.run([self.binary], check=True)

    @unittest.skipUnless(CD.is_dir(), 'original Half-Life CD is not mounted')
    def test_local_archive_sizes(self):
        archive = require_cd_files(self, '_INST32I.EX_')['_INST32I.EX_']
        subprocess.run([self.binary, archive], check=True)

    @unittest.skipUnless(CD.is_dir(), 'original Half-Life CD is not mounted')
    def test_local_error_resources(self):
        module = require_cd_files(self, '_SETUP.DLL')['_SETUP.DLL']
        subprocess.run([self.binary, '--errors', module], check=True)

    def test_helper_pe_build(self):
        from scripts.win32 import is5boot, census
        image = is5boot.build(OUT)
        pe = census.PE(image.read_bytes())
        self.assertEqual(pe.base, 0x400000)
        raw = image.read_bytes()
        optional = struct.unpack_from('<I', raw, 60)[0] + 24
        self.assertEqual(struct.unpack_from('<II', raw, optional + 72), (1048576, 65536))

    def test_production_helper_on_service_model(self):
        binary = OUT / 'runtime'
        subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                        '-DW32_HOST_MODEL', '-fsanitize=undefined', '-fno-sanitize-recover=all',
                        '-I' + str(ROOT / 'sdk/win32/include'), '-I' + str(ROOT / 'src/kernel/include'),
                        ROOT / 'sdk/win32/is5boot/archive.c', ROOT / 'sdk/win32/is5boot/handoff.c',
                        HERE / 'is5boot_runtime_test.c', '-o', binary], check=True)
        subprocess.run([binary], check=True)


def records(process):
    """An H1 child's own records, read in memory only (never persisted)."""
    if process.output is not None:
        return process.output
    return os.pread(process.log.fileno(), 1024 * 1024, 0).decode(errors='replace')


def diagnostics(service):
    """CiukiOS's own records for a failure message. Window titles and file
    names are the engine's text: each record is cut before such a field."""
    ours = []
    for process in list(service.children):
        log = records(process)
        ours.append('process %d: %d bytes, %d lines' % (process.process.pid, len(log), len(log.splitlines())))
        ours += [line.split(' title=')[0].split(' path=')[0][:160] for line in log.splitlines()
                 if line.startswith(('[', 'GAME', 'H1', 'adapter', 'FAULT', 'fault', 'REPORT', 'REFUSE'))]
    return '\n'.join(dict.fromkeys(ours))


PROFILE = 'C:\\Windows\\Profiles\\u000003e8'


def profile_environment(root=PROFILE):
    """A profile session's Win32 environment (sdk/win32/services/start.c
    DOS-spells the kernel's USERPROFILE and TEMP/TMP = <profile>\\Local
    Settings\\Temp, src/kernel/proc/spawn.c), as the H1 environment block."""
    temp = root + '\\Local Settings\\Temp'
    entries = ['USERPROFILE=' + root, 'TEMP=' + temp, 'TMP=' + temp, 'WINDIR=C:\\WINDOWS',
               'PATH=C:\\WINDOWS;C:\\WINDOWS\\SYSTEM']
    return ''.join(e + '\0' for e in entries).encode() + b'\0'


# fx-scinst: the trial machine's session (net log boot-000063: "[layout] system
# volume C: layout=1", "[desktop] logon session 1 profile=/CiukiOS/Users/CiukiUser").
NATIVE_USER = 'CiukiUser'
NATIVE_ROOT = '/CiukiOS/Users/' + NATIVE_USER
# apps/accounts/owner_kernel.c native_folders: the profile folders account
# creation makes (src/shared/native_locations.h nl_name_profile_suffix, ids
# 5-19 and 23-32), parents first.
NATIVE_FOLDERS = ('Desktop', 'Documents', 'Documents/Saves', 'Pictures', 'Music', 'Videos', 'Downloads',
                  'Start Menu', 'Start Menu/Programs', 'Start Menu/Programs/StartUp', 'AppData',
                  'AppData/Roaming', 'AppData/Local', 'AppData/Local/Temp', 'AppData/Local/CiukiOS',
                  'AppData/Local/CiukiOS/Logs', 'Favorites', 'Recent', 'SendTo', 'Templates', 'NetHood',
                  'PrintHood', 'Settings', 'Settings/Registry', 'Settings/Restart', 'Settings/DOS')


def native_environment(root=NATIVE_ROOT, user=NATIVE_USER):
    """The kernel's environment of a native-layout profile session
    (src/kernel/proc/spawn.c credential_environment: USERPROFILE, TEMP/TMP
    = <profile>/AppData/Local/Temp, APPDATA, LOCALAPPDATA, ALLUSERSPROFILE =
    /CiukiOS/Shared, HOMEDRIVE, windir), DOS-spelled as KERNEL32 hands it to a
    Win32 program (sdk/win32/services/start.c). fx-instexit round 2 (lead
    decision 1, 2026-11-27): TEMP and TMP are Windows 98's C:\\WINDOWS\\TEMP,
    the name at which the kernel's session view shows the private Temp
    (native_session installs that view; tests/host/win32/native_session_test.c
    pins the production conversion)."""
    dos = 'C:' + root.replace('/', '\\')
    temp = 'C:\\WINDOWS\\TEMP'
    entries = ['USER=' + user, 'USERPROFILE=' + dos, 'TEMP=' + temp, 'TMP=' + temp,
               'APPDATA=' + dos + '\\AppData\\Roaming', 'LOCALAPPDATA=' + dos + '\\AppData\\Local',
               'ALLUSERSPROFILE=C:\\CiukiOS\\Shared', 'HOMEDRIVE=C:', 'windir=C:\\WINDOWS',
               'SystemRoot=C:\\WINDOWS', 'PATH=C:\\CiukiOS\\System\\Commands;C:\\CiukiOS\\System\\Applications']
    return ''.join(e + '\0' for e in entries).encode() + b'\0'


def native_session(service, root=NATIVE_ROOT, user=NATIVE_USER):
    """fx-scinst: make `service` the trial machine's logged-on native session:
    the profile folders, the profile's registry hive selected as at logon
    (Explorer values REG_EXPAND_SZ on %USERPROFILE%), the shared folders and
    the session environment. Returns the profile's host folder."""
    folder = service.root / 'C' / root.lstrip('/')
    for name in NATIVE_FOLDERS:
        (folder / name).mkdir(parents=True, exist_ok=True)
    for name in ('Desktop', 'Start Menu/Programs/StartUp', 'Documents', 'AppData'):
        (service.root / 'C/CiukiOS/Shared' / name).mkdir(parents=True, exist_ok=True)
    (service.root / 'hives' / root.lstrip('/') / 'Settings/Registry').mkdir(parents=True, exist_ok=True)
    error = service.registry.select_profile(user, root)
    if error:
        raise RuntimeError('profile selection failed: %d' % error)
    service.environment = native_environment(root, user)
    # fx-instexit round 2: the session view of the logged-on user (src/kernel/fs/native_namespace.inc
    # "/Windows/TEMP" -> "{profile}/AppData/Local/Temp"): the files a program writes below
    # C:\WINDOWS\TEMP are the user's private Temp, as on the image.
    service.views = (('C:\\WINDOWS\\TEMP', 'C:' + root.replace('/', '\\') + '\\AppData\\Local\\Temp'),)
    return folder


def cd_services(self, root, options=None, volume=None, fonts=False, profile=None, cd=None, label=None):
    """The H1 installer services with a read-only D: view of the mounted
    CD and the kernel's IS5 admission, over the service root `root` (kept by
    the caller: a temporary tree, or fx-hlrun's local installed tree).
    `options` are H1 game-exec harness settings (h1_game.c h1_game_options);
    `volume` overrides the fixture C: free/total bytes reported by
    GetDiskFreeSpace; `fonts` adds the w32srv font service (text in frames).
    `profile` (fx-hlis5) runs a profile session as CiukiOS logs users on:
    'temp' with <profile>\\Local Settings\\Temp present (the desktop
    creates it at logon), 'no-temp' without it (a fresh profile before that
    fix); 'native' (fx-scinst) is the native-layout session the trial
    machine runs: /CiukiOS/Users/CiukiUser with the folders account
    creation makes, the profile selected in the registry service as the
    desktop selects it at logon, and the kernel's environment of such a
    session (src/kernel/proc/spawn.c credential_environment, DOS-spelled);
    None keeps the Windows 98 C:\\WINDOWS\\TEMP environment.
    `cd` names another read-only disc tree for D: (fx-scinst: a private
    StarCraft copy) and `label` its volume label (default: the folder name).
    The services close at the test's cleanup."""
    from scripts.win32 import is5boot, installer_fixture
    from tests.host.win32.wine import test_wine_upper as upper
    from . import host_services, test_flow_fixtures
    disc = Path(cd) if cd else CD
    disc_label = label or disc.name
    # Optional read-only build inputs; never mutate another worktree.
    saved = upper.CORE, upper.BUILD
    upper.CORE = Path(os.environ.get('CIUKI_IS5_CORE', upper.CORE))
    upper.BUILD = Path(os.environ.get('CIUKI_IS5_UPPER', upper.BUILD))
    self.addCleanup(setattr, upper, 'CORE', saved[0])
    self.addCleanup(setattr, upper, 'BUILD', saved[1])
    if not (upper.CORE / 'builtin-store.json').is_file() or not upper.local_build_matches():
        self.skipTest('H1 core outputs / qualified reused PEs absent')
    # Run the normal H1 confinement preflight before reading commercial
    # payload or compiling fixtures. A post-startup PE fault is a failure.
    preflight = os.environ.get('CIUKI_IS5_H1_PREFLIGHT')
    if preflight:
        upper.require_h1_sandbox(self, Path(preflight))
    # One private folder per process and per OUT (census and ikernel patch OUT): the callers
    # (this module, msi, dlgthread, xf5hive, xprocwin, demoshield, halflife, starcraft, worms,
    # installer media) run as parallel sweep units, and the fixture, the services library and
    # the helper were rebuilt in place in the shared OUT (rv-rcfix5 finding 1, 2026-12-24).
    work = _WORK.get(Path(OUT))
    if work is None:
        work = _WORK[Path(OUT)] = test_flow_fixtures.private_folder(OUT, 'cd')
    fixtures = work / 'fixtures'
    installer_fixture.build(fixtures)
    program = test_flow_fixtures.h1_program(fixtures, self)
    library, _, _ = host_services.build_bridge(work / 'services', fonts)
    helper = is5boot.build(work / 'pe')
    # fx-instacc round 2 (lead decision 3): every entry of the disc, file or
    # folder, reads back with FILE_ATTRIBUTE_READONLY, as the kernel's ISO 9660
    # driver gives it (src/kernel/fs/iso9660.c FS_RO_READONLY) and Wine 10.0
    # does for a read-only mount (dlls/ntdll/unix/file.c get_file_attributes),
    # whatever the host tree's permissions: a private copy of a disc may be
    # writable on the host, and then a CopyFile from D: kept no read-only bit
    # here while QEMU's did (acc-installer-iexpress 9e3ea3e8).
    disc_entries = set()
    for base, folders, names in os.walk(disc):
        for name in [*folders, *names]:
            try:
                st = os.stat(os.path.join(base, name))
            except OSError:
                continue
            disc_entries.add((st.st_dev, st.st_ino))
    if disc.is_dir():
        st = disc.stat()
        disc_entries.add((st.st_dev, st.st_ino))

    class Session(host_services.Session):
        def fat_attributes(self, st):
            fat = super().fat_attributes(st)
            return fat | 1 if (st.st_dev, st.st_ino) in disc_entries else fat

        def path(self, name, writing=False):
            full = self.fullpath(name)
            if full[0] != 'D':
                return super().path(name, writing)
            if writing:
                raise PermissionError(errno.EACCES, 'original CD is read-only')
            p = disc
            parts = full[3:].split('\\')
            for index, part in enumerate(parts):
                if not part:
                    continue
                if index == len(parts) - 1 and ('*' in part or '?' in part):
                    return p / part  # FindFirstFile pattern: the enumeration reads p.parent
                matches = [x for x in p.iterdir() if x.name.casefold() == part.casefold()]
                if not matches:
                    raise FileNotFoundError(errno.ENOENT, 'CD file absent')
                p = matches[0]
            return p

        def handle_path(self, h, writing=False):
            # A handle opened on the read-only CD view maps back to D:.
            current = Path(os.readlink(f'/proc/self/fd/{h.value}'))
            try:
                relative = current.relative_to(disc)
            except ValueError:
                return super().handle_path(h, writing)
            if writing:
                raise PermissionError(errno.EACCES, 'original CD is read-only')
            return self.path('D:\\' + '\\'.join(relative.parts))

        def file(self, a, raw):
            super().file(a, raw)
            # GetDiskFreeSpace (action 19) of C: on a volume large enough
            # for the title; the files really land on the host disk.
            drive = self.fullpath(self.string(raw, a[6]) or '')[0] if a[4] == 19 and not a[17] else ''
            if volume and drive == 'C':
                struct.pack_into('<4I', raw, a[8] + 24, volume[0] & 0xffffffff, volume[0] >> 32,
                                 volume[1] & 0xffffffff, volume[1] >> 32)
            # fx-hlrun: D: is the mounted CD, as the kernel reports a CD
            # drive (GetDriveType DRIVE_CDROM, the disc's label, CDFS, no
            # free space): Half-Life looks for its disc among the CD drives.
            if drive == 'D':
                size = os.statvfs(disc)
                total = size.f_blocks * size.f_frsize
                struct.pack_into('<I', raw, a[8] + 4, 5)
                # fx-scrun: 2048-byte sectors and clusters, as the kernel
                # reports an ISO 9660 volume (files.c W32_F_DISK: the
                # device's sector size); Storm's CD check reads them.
                struct.pack_into('<II', raw, a[8] + 12, 2048, 2048)
                struct.pack_into('<4I', raw, a[8] + 24, 0, 0, total & 0xffffffff, total >> 32)
                # fx-ntfsbeta round 2: the label is 100 bytes (was 64).
                struct.pack_into('<100s16s', raw, a[8] + 40, disc_label.encode()[:99], b'CDFS')
                # fx-redsw32: filesystem_flags (+156, +120 before fx-ntfsbeta round 2), which
                # KERNEL32 returns as is since fx-cxrevcd: a plain ISO 9660 disc (no Joliet SVD,
                # as the StarCraft disc, docs/validation/fx-scrun.md) answers
                # FILE_READ_ONLY_VOLUME only (iso9660.c).
                struct.pack_into('<I', raw, a[8] + 156, 0x80000)

        def dispatch(self, kind, raw, cap):
            # w32srv's own directory records identify dialog windows:
            # WINDOW_ALLOC (17) of the dialog class atom WC_DIALOG
            # (#32770, 0x8002); the reply key is the HWND. MessageBox
            # and DialogBox both build #32770 windows.
            status, out = super().dispatch(kind, raw, cap)
            if (kind == 2 and not status and len(raw) >= 40 and len(out) >= 40 and
                    struct.unpack_from('<I', raw, 4)[0] == 17 and struct.unpack_from('<I', raw, 16)[0] == 0x8002 and
                    not struct.unpack_from('<I', out, 4)[0]):
                with self.service.lock:
                    self.service.dialogs.add((self.pid, struct.unpack_from('<I', out, 8)[0]))
            return status, out

    class Services(host_services.Services):
        def session(self, cwd='C:\\WINDOWS\\TEMP'):
            with self.lock:
                self.next_pid += 1
                result = Session(self, self.next_pid, cwd)
                self.sessions.append(result)
                return result

        def start(self, image, command, cwd='C:\\WINDOWS\\TEMP', flags=0, desktop=True):
            # Every child gets the game-exec desktop here (a program on the
            # image's desktop starts its children there too); `desktop` is
            # the base Services.start keyword a spawn passes (fx-instcensus).
            native = self.native_stand_in(image, command)  # fx-inst-engines: a shipped native program
            if native:
                return native
            source = Session(self, 0, cwd).path(image)
            with source.open('rb') as f:
                dos = f.read(64)
                ne = b''
                if len(dos) == 64 and dos[:2] == b'MZ':
                    f.seek(struct.unpack_from('<I', dos, 60)[0]); ne = f.read(64)
            # H1 replaces the kernel admission only. The native helper,
            # decoder and original engine execute unchanged as PE32.
            if len(ne) == 64 and ne[:2] == b'NE' and ne[54] == 2 and not struct.unpack_from('<H', ne, 12)[0] & 0x8000:
                siblings = {p.name.upper() for p in source.parent.iterdir()}
                bundle = 'SETUP.INS' in siblings and siblings.intersection({'_INST32I.EX_', '_INST32A.EX_', '_INST32M.EX_', '_INST32P.EX_'})
                cleanup = False
                if source.name.upper() == '_ISDEL.EXE':
                    ini = Session(self, 0, cwd).path('C:\\WINDOWS\\_delis43.ini')
                    if ini.is_file() and ini.stat().st_size <= 4096:
                        data = ini.read_bytes()
                        cleanup = data.startswith(b'[file') and all(key in data for key in
                            (b'\nmain=', b'\nexeostype=1\r\n', b'\nalt0=', b'\nalt1='))
                if bundle or cleanup:
                    text = command.lstrip()
                    if text.startswith('"'):
                        end = text.find('"', 1); tail = text[end+1:].lstrip() if end >= 0 else ''
                    else:
                        tail = text.split(None, 1)[1] if len(text.split(None, 1)) > 1 else ''
                    command = '"' + image + '" ' + tail
                    image = 'C:\\System\\Win32\\is5boot.exe'
            return self.start_adapter(['game-exec', image, command, *([options] if options else [])], image, cwd, flags)

    service = Services(Path(root), library, program, fonts)
    service.dialogs = set()
    if profile == 'native':
        native_session(service)
    elif profile:
        folder = Session(service, 0, 'C:\\').path(PROFILE)   # C:\\WINDOWS's own spelling
        folder.mkdir(parents=True, exist_ok=True)
        if profile == 'temp':
            (folder / 'Local Settings' / 'Temp').mkdir(parents=True, exist_ok=True)
        service.environment = profile_environment()
    # Close before the TemporaryDirectory is removed: no commercial
    # expanded engine/support or installed bytes remain on disk.
    self.addCleanup(service.close)
    target = service.root / 'C/System/Win32/is5boot.exe'
    target.parent.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(helper, target)
    stage_upper_files(service.root)
    return service


def stage_upper_files(root):
    """fx-inst-ikernel: the reused Wine files the image puts in C:\\WINDOWS\\SYSTEM
    (scripts/build_image staging: RPCSS.EXE, STDOLE2.TLB, STDOLE32.TLB), so
    out-of-process COM and typelib marshalling find them as on the image."""
    from scripts.win32 import upper_dlls
    from tests.host.win32.wine import test_wine_upper as upper
    staged = Path(root) / 'upper-staged'
    staged.mkdir(exist_ok=True)
    try:
        files = {**upper_dlls.stage_programs(staged, upper.BUILD / 'pe')[0],
                 **upper_dlls.stage_typelibs(staged, upper.BUILD / 'pe')}
        for install, source in files.items():
            destination = Path(root) / 'C' / install.lstrip('/')
            destination.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(source, destination)
    finally:
        shutil.rmtree(staged, ignore_errors=True)


def dialog_shown(service, process):
    """Whether PROCESS showed a dialog: w32srv's WINDOW_ALLOC record of the
    dialog class names its HWND, the stand-in desktop maps it to a wire
    window (DESK_V3_WIN32_HWND) and that window generation got a GDI frame."""
    log = records(process)
    hwnds = {h for pid, h in set(service.dialogs) if pid == process.process.pid}
    wires = {(w, g) for w, g, h in re.findall(
        r'^GAME desktop op=78 window=(\d+) generation=(\d+) bytes=\d+ hwnd=(\d+)', log, re.M) if int(h) in hwnds}
    shown = set(re.findall(r'^GAME frame n=\d+ kind=gdi window=(\d+) generation=(\d+) ', log, re.M))
    return bool(wires & shown)


# fx-hlis5: the disc's own menu (AUTORUN.EXE, 540x420) draws its items as
# text; "Install Half-Life" is the first item. The click is the user's.
MENU_CLICK = 'click=330,199,540,420'


class CdTwinAttributeTests(unittest.TestCase):
    """fx-instacc round 2 (lead decision 3): the twins' D: is read-only as the ISO is."""
    def test_every_disc_entry_reads_back_read_only(self):
        OUT.mkdir(parents=True, exist_ok=True)
        scratch = tempfile.TemporaryDirectory(dir=OUT)
        self.addCleanup(scratch.cleanup)
        disc = Path(scratch.name) / 'TWIN'
        (disc / 'SUB').mkdir(parents=True)
        (disc / 'SETUP.EXE').write_bytes(b'MZ')
        (disc / 'SUB' / 'DATA.CAB').write_bytes(b'cab')
        for path in (disc, disc / 'SUB', disc / 'SETUP.EXE', disc / 'SUB' / 'DATA.CAB'):
            self.assertTrue(os.stat(path).st_mode & 0o200)   # a writable private copy on the host
        service = cd_services(self, Path(scratch.name) / 'root', cd=disc, label='TWIN')
        session = service.session()
        for path in (disc / 'SETUP.EXE', disc / 'SUB' / 'DATA.CAB', disc / 'SUB', disc):
            self.assertEqual(session.fat_attributes(os.stat(path)) & 1, 1, path)
        own = session.path('C:\\WINDOWS\\TEMP\\COPY.CAB', writing=True)
        own.parent.mkdir(parents=True, exist_ok=True)
        own.write_bytes(b'cab')
        self.assertEqual(session.fat_attributes(os.stat(own)) & 1, 0)
        self.assertEqual(session.path('D:\\SUB\\data.cab'), disc / 'SUB' / 'DATA.CAB')
        with self.assertRaises(OSError):
            session.path('D:\\SETUP.EXE', writing=True)


@unittest.skipUnless(CD.is_dir(), 'original Half-Life CD is not mounted')
class LocalEngineTests(unittest.TestCase):
    def harness(self, options=None, volume=None, profile=None):
        """cd_services over a temporary root removed at cleanup."""
        required = ['SETUP.EXE', 'SETUP.INS', '_INST32I.EX_', '_SETUP.DLL', '_SYS1.CAB', '_USER1.CAB']
        if options and options.startswith('click='):
            required.append('AUTORUN.EXE')
        require_cd_files(self, *required)
        OUT.mkdir(parents=True, exist_ok=True)
        scratch = tempfile.TemporaryDirectory(dir=OUT)
        self.addCleanup(scratch.cleanup)
        return cd_services(self, Path(scratch.name) / 'root', options, volume, profile=profile)

    def spawned(self, service, name):
        return [c for c in list(service.children) if c.session.image.rsplit('\\', 1)[-1].casefold() == name.casefold()]

    def test_disc_menu_install_in_profile_session(self):
        """fx-hlis5: the way a user starts it on CiukiOS: the disc's menu
        (AUTORUN.EXE), a click on its install item, ShellExecute("setup.exe")
        with SW_HIDE, the kernel's IS5 admission, the native bootstrap and the
        engine, in a logged-on profile session whose TEMP is <profile>\\Local
        Settings\\Temp. The engine gets the 8.3 spelling of TEMP (its
        operands are space-separated), extracts its support files there and
        shows its first dialog; the bootstrap shows no window."""
        service = self.harness(MENU_CLICK, profile='temp')
        menu = service.start('D:\\AUTORUN.EXE', '"D:\\AUTORUN.EXE"', 'D:\\')
        profile = host_services.Session(service, 0, 'C:\\').path(PROFILE)
        temp = profile / 'Local Settings' / 'Temp'
        deadline = time.monotonic() + 120
        while time.monotonic() < deadline:
            helper, engine = self.spawned(service, 'is5boot.exe'), [c for c in list(service.children)
                                                                   if c.session.image.upper().endswith('._MP')]
            extracted = list(temp.glob('_ISTMP*.DIR/*'))
            if helper and engine and extracted and dialog_shown(service, engine[0]):
                # AUTORUN.EXE's ShellExecute: STARTF_USESHOWWINDOW, SW_HIDE.
                self.assertEqual(helper[0].session.startup, (1, 0))
                self.assertNotIn(' ', engine[0].session.image)
                self.assertIn('LOCALS~1', engine[0].session.image.upper())
                self.assertFalse((profile / 'Local').exists(), 'TEMP split at its space')
                self.assertFalse(dialog_shown(service, helper[0]), diagnostics(service))
                self.assertNotIn('is5-', records(helper[0]))
                print('Half-Life H1: disc menu, install click, IS5 bootstrap (SW_HIDE) and engine in the profile '
                      'session; %d support files, first dialog' % len(extracted))
                return
            if menu.process.poll() is not None and not helper:
                self.fail('the disc menu exited without starting the setup\n' + diagnostics(service))
            if helper and helper[0].process.poll() is not None:
                self.fail('bootstrap exited before the engine showed a dialog; exit=%s\n%s'
                          % (helper[0].process.returncode, diagnostics(service)))
            time.sleep(0.05)
        self.fail('disc menu install did not reach the engine\'s first dialog within 120 s\n' + diagnostics(service))

    @unittest.skipUnless(os.environ.get('CIUKI_IS5_INSTALL'),
                         'opt-in: the whole Half-Life install from the disc menu (about 400 MB, minutes)')
    def test_disc_menu_complete_install_in_profile_session(self):
        """fx-hlis5: the whole install as the user starts it (disc menu,
        install item) in a profile session, to the bootstrap's exit with the
        engine's status 0; the answers are those of
        test_original_setup_complete_install."""
        service = self.harness(MENU_CLICK + ' defaults=5000,80 answers=..y', (4 << 30, 8 << 30), profile='temp')
        began = time.monotonic()
        service.start('D:\\AUTORUN.EXE', '"D:\\AUTORUN.EXE"', 'D:\\')
        limit = time.monotonic() + int(os.environ.get('CIUKI_IS5_INSTALL_SECONDS', '1800'))
        helper = []
        while time.monotonic() < limit and not helper:
            helper = self.spawned(service, 'is5boot.exe')
            time.sleep(0.2)
        self.assertTrue(helper, diagnostics(service))
        try:
            code, _ = helper[0].finish(max(1, limit - time.monotonic()))
        except subprocess.TimeoutExpired:
            self.fail('Half-Life install from the disc menu did not finish\n' + diagnostics(service))
        installed = [p for p in (service.root / 'C').rglob('*') if p.is_file() and 'WINDOWS' not in p.parts
                     and 'System' not in p.parts]
        size = sum(p.stat().st_size for p in installed)
        self.assertEqual(code, 0, diagnostics(service))
        self.assertGreater(size, 300 << 20, 'installed %d files, %d bytes' % (len(installed), size))
        engine = [c for c in list(service.children) if c.session.image.upper().endswith('._MP')]
        self.assertTrue(engine and ' ' not in engine[0].session.image)
        temp = host_services.Session(service, 0, 'C:\\').path(PROFILE) / 'Local Settings' / 'Temp'
        self.assertFalse(list(temp.glob('_INS*._MP')), 'the bootstrap left its engine in TEMP')
        print('Half-Life H1: install from the disc menu in a profile session complete in %.1f s, %d files, %d bytes'
              % (time.monotonic() - began, len(installed), size))

    def test_bootstrap_failure_box_is_shown(self):
        """fx-hlis5: QEMU c02b6731. A fresh profile had no Local Settings\\Temp;
        the bootstrap could not write its engine and its error box (unowned,
        captioned) took AUTORUN.EXE's SW_HIDE from the first-ShowWindow
        override: an invisible modal box, the setup apparently hung. The
        failure is now recorded and the system-modal box is shown."""
        service = self.harness(MENU_CLICK, profile='no-temp')
        service.start('D:\\AUTORUN.EXE', '"D:\\AUTORUN.EXE"', 'D:\\')
        deadline = time.monotonic() + 120
        while time.monotonic() < deadline:
            helper = self.spawned(service, 'is5boot.exe')
            if helper and dialog_shown(service, helper[0]):
                self.assertEqual(helper[0].session.startup, (1, 0))
                self.assertRegex(records(helper[0]), r'is5-engine-file-\d+')
                self.assertFalse([c for c in list(service.children) if c.session.image.upper().endswith('._MP')])
                return
            if helper and helper[0].process.poll() is not None:
                self.fail('bootstrap exited; exit=%s\n%s' % (helper[0].process.returncode, diagnostics(service)))
            time.sleep(0.05)
        self.fail('no visible bootstrap error box within 120 s\n' + diagnostics(service))

    def test_original_setup_to_first_dialog(self):
        service = self.harness()
        child = service.start('D:\\SETUP.EXE', '"D:\\SETUP.EXE"', 'D:\\')
        deadline = time.monotonic() + 90
        while time.monotonic() < deadline:
            extracted = list((service.root / 'C/WINDOWS/TEMP').glob('_ISTMP*.DIR/*'))
            dialogs = False
            for process in list(service.children):
                log = records(process)
                # The dialog's wire window (DESK_V3_WIN32_HWND) and a GDI
                # frame (DESK_DAMAGE) of that window generation.
                hwnds = {h for pid, h in set(service.dialogs) if pid == process.process.pid}
                wires = {(w, g) for w, g, h in re.findall(
                    r'^GAME desktop op=78 window=(\d+) generation=(\d+) bytes=\d+ hwnd=(\d+)', log, re.M)
                    if int(h) in hwnds}
                shown = set(re.findall(r'^GAME frame n=\d+ kind=gdi window=(\d+) generation=(\d+) ', log, re.M))
                if wires & shown:
                    dialogs = True
            if extracted and dialogs:
                print('Half-Life H1: native bootstrap, _ISTMP support extraction (%d files) and the first dialog frame'
                      % len(extracted))
                return
            if child.process.poll() is not None:
                self.fail('Half-Life helper exited before support extraction and a dialog frame; exit=%s\n%s'
                          % (child.process.returncode, diagnostics(service)))
            time.sleep(0.05)
        self.fail('Half-Life engine did not reach support extraction and first dialog within 90 seconds; extracted=%d\n%s'
                  % (len(extracted), diagnostics(service)))

    @unittest.skipUnless(os.environ.get('CIUKI_IS5_INSTALL'),
                         'opt-in: the whole Half-Life install into a scratch C: (about 400 MB, minutes)')
    def test_original_setup_complete_install(self):
        """The whole original install in H1, to the engine's exit.

        Defaults on every page (Enter after 5 s without window or write
        activity), except the third prompt: H1 has no sound device (winmm's
        int 0x80 is refused by the confinement), so Sierra's system test
        reports the missing sound card and its "continue?" box defaults to
        No; the answer there is the &Yes mnemonic. C: reports 4 GiB free
        (the fixture volume's 128 MiB is too small for the title)."""
        service = self.harness('defaults=5000,80 answers=..y', (4 << 30, 8 << 30))
        child = service.start('D:\\SETUP.EXE', '"D:\\SETUP.EXE"', 'D:\\')
        try:
            code, _ = child.finish(int(os.environ.get('CIUKI_IS5_INSTALL_SECONDS', '1800')))
        except subprocess.TimeoutExpired:
            self.fail('Half-Life install did not finish\n' + diagnostics(service))
        installed = [p for p in (service.root / 'C').rglob('*') if p.is_file() and 'WINDOWS' not in p.parts
                     and 'System' not in p.parts]
        size = sum(p.stat().st_size for p in installed)
        engine = [process for process in service.children if process is not child][:1]
        log = records(engine[0]) if engine else ''
        self.assertEqual(code, 0, diagnostics(service))
        self.assertNotIn('REFUSE ', log, diagnostics(service))
        self.assertNotIn('REPORT action=1', log, diagnostics(service))
        self.assertGreater(size, 300 << 20, 'installed %d files, %d bytes' % (len(installed), size))
        print('Half-Life H1: install complete, engine exit 0, %d files, %d bytes' % (len(installed), size))
        # fx-exeicons: the Start menu shortcuts the installer created show the
        # programs' own icons (read in place under the scratch C:).
        import importlib.util
        spec = importlib.util.spec_from_file_location('file_icon_tool', ROOT / 'tests/host/desktop/file_icon_tool.py')
        tool = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(tool)
        binary = tool.build(OUT / 'icons')
        menu = service.root / 'C/WINDOWS/Start Menu/Programs'
        links = sorted(menu.rglob('*.lnk'))
        self.assertTrue(links, 'no Start menu shortcuts')
        own = 0
        for link in links:
            r = tool.resolve(binary, service.root / 'C', '/' + link.relative_to(service.root / 'C').as_posix())
            own += r['own'] == '1' and r.get('loaded') == '1'
            print('Half-Life shortcut %s: own=%s loaded=%s icon=%s,%s' % (link.name, r['own'], r.get('loaded'), r.get('file'), r.get('index')))
        game = [link for link in links if link.stem.lower() == 'half-life']
        self.assertTrue(game and own, 'the Half-Life shortcut has no own icon')


if __name__ == '__main__':
    unittest.main()
