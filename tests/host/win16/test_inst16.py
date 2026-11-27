"""fx-inst-win16: 16-bit installer families on the production Win16 host.

- test_installer_engine_api: an Open Watcom program with the Windows 3.1
  calls of InstallShield 3, Microsoft Setup Toolkit, Wise 16-bit and
  self-extractor engines (apps/inst16.c): local heap growth, moveable
  handles in segment registers, WIN87EM, DDEML to PROGMAN, the added
  USER/GDI/KERNEL exports.
- test_self_loading_program: an authored self-loading NE (apps/selfload16.asm,
  NE flag 0800h) runs its BootApp/LoadAppSeg on the host (Wine 10.0
  ne_segment.c NE_LoadAllSegments) and its program segment executes.
- test_wise16_*, test_mssetup_toolkit, test_is3_*: the lawful original
  installers in legacy/local/installers/<id>/ of this tree or of the main
  checkout (never tracked, receipts beside each file; skipped without them),
  read in place as the D: CD-ROM, each run to the installer's own final
  dialog with the operator's Enter (the H1 harness "defaults" action) and,
  for each, the static closure of its NE files and the dynamic closure of
  every KERNEL/USER/GDI/... ordinal the run called.

Each test fails on the code before fx-inst-win16 (validation record:
docs/validation/fx-inst-win16.md).
"""
import os, re, shutil, struct, subprocess, unittest, zipfile, zlib, resource
from pathlib import Path
from tests.host.win16 import app_fixtures, test_apps
from scripts.win16 import closure, fixtures
ROOT = test_apps.ROOT
OUT = test_apps.OUT


def run_host(image, guest, log, timeout=600, command='', **extra):
    """The production host on one image; returns (returncode, log text)."""
    test_apps.setup_media()
    binary = test_apps.production_binary()
    env = dict(os.environ, ASAN_OPTIONS=os.environ.get('ASAN_OPTIONS', '') + ':detect_stack_use_after_return=0',
               CIUKI_APP16_DLL=str(OUT / 'CIUKIDLL.DL_'), CIUKI_APP16_IMAGE=str(image), CIUKI_APP16_COMMAND=command,
               CIUKI_APP16_GUEST=guest, CIUKI_USER_OUTGOING_RING='1', **extra)
    with log.open('w') as f:
        r = subprocess.run([str(binary)], stdout=f, stderr=subprocess.STDOUT, timeout=timeout, env=env,
                           preexec_fn=lambda: resource.setrlimit(resource.RLIMIT_FSIZE, (64 << 20, 64 << 20)))
    return r.returncode, log.read_text(errors='replace')


def calls_of(text):
    return set(re.findall(r'^([A-Z0-9]+\.\d+) ', text, re.M))


def disk_of(text):
    found = re.search(r'APP16_FILES (.+)', text) or re.search(r'APP16_FILES_ROOT (.+)', text)
    return Path(found[1]) if found else None


def private_installers():
    common = ROOT / '.git'
    main = Path(common.read_text().split(':', 1)[1].strip()).parents[2] if common.is_file() else ROOT
    configured = os.environ.get('CIUKI_INSTALLERS')
    return [Path(configured)] if configured else [ROOT / 'legacy/local/installers', main / 'legacy/local/installers']


def installer(name, entry):
    for base in private_installers():
        if (base / name / entry).is_file():
            return base / name
    return None


COMPAT_SETUP = '[Compatibility]\r\nACMSETUP=0x00200000\r\n'


class Inst16(unittest.TestCase):
    def test_installer_engine_api(self):
        tools = app_fixtures.watcom()
        self.assertIsNotNone(tools, 'pinned Open Watcom installer required')
        exe = app_fixtures.build_app(tools, 'inst16', ('ddeml.lib', 'shell.lib', 'ver.lib'))
        r, text = run_host(exe, 'C:\\CIUKI\\INST16.EXE', OUT / 'inst16.log', 300)
        disk = disk_of(text)
        try:
            self.assertEqual(r, 0, text[-5000:])
            self.assertIn('status=0 exit=77 faults=0', text, text[-3000:])
            calls = calls_of(text)
            for call in ('KERNEL.152', 'WIN87EM.1', 'DDEML.2', 'DDEML.21', 'DDEML.7', 'DDEML.11', 'DDEML.8', 'DDEML.3',
                         'USER.101', 'USER.421', 'USER.76', 'USER.411', 'USER.161', 'USER.483', 'USER.54', 'USER.224',
                         'USER.129', 'USER.290', 'USER.287', 'USER.200', 'USER.207', 'GDI.11', 'GDI.97', 'GDI.148', 'GDI.149',
                         'GDI.483', 'GDI.78', 'GDI.366', 'GDI.330', 'GDI.153'):
                self.assertIn(call, calls)
            group = disk / 'C/WINDOWS/Start Menu/Programs/Ciuki Inst16'
            self.assertTrue(group.is_dir(), 'PROGMAN [CreateGroup] from a Win16 DDEML client')
            self.assertTrue(list(group.glob('*.lnk')), 'PROGMAN [AddItem] from a Win16 DDEML client')
            self.assertFalse((disk / 'C/WINDOWS/Start Menu/Programs/Ciuki Inst16 Tmp').exists(), 'PROGMAN [DeleteGroup]')
            self.assertIn(b'Installed=yes', (disk / 'C/WINDOWS/WIN.INI').read_bytes(), 'WIN.INI edit')
            self.assertIn(b'ciuki16=1', (disk / 'C/WINDOWS/SYSTEM.INI').read_bytes(), 'SYSTEM.INI edit')
            self.assertTrue((disk / 'C/WINDOWS/SYSTEM/CIUKIDLL.DLL').is_file(), 'VerInstallFile expanded the source')
        finally:
            if disk:
                shutil.rmtree(disk, ignore_errors=True)

    def test_getversion_windows98_and_compatibility_flags(self):
        """Windows 98 Resource Kit, ch. 25: KERNEL.GetVersion answers 3.98 (DOS 7.10); WIN.INI [Compatibility]
        <module>=0x00200000 gives the named module Windows 3.10. The module name is the NE module name (the
        compiled name QuickView shows), the key match is case-insensitive, the flag is the 0x00200000 bit
        (another flag value changes nothing) and decimal values are read as decimal."""
        tools = app_fixtures.watcom()
        self.assertIsNotNone(tools, 'pinned Open Watcom installer required')
        exe = app_fixtures.build_app(tools, 'inst16', ('ddeml.lib', 'shell.lib', 'ver.lib'))
        for log, command, winini in (
                ('inst16-ver98.log', '', ''),
                ('inst16-ver98-other-module.log', '', '[Compatibility]\r\nOTHERAPP=0x00200000\r\n'),
                ('inst16-ver98-other-flag.log', '', '[Compatibility]\r\nInst16=0x00000002\r\n'),
                ('inst16-ver31.log', 'compat', '[Compatibility]\r\nINST16=0x00200000\r\n'),
                ('inst16-ver31-lower.log', 'compat', '[compatibility]\r\ninst16=0X00200002\r\n'),
                ('inst16-ver31-decimal.log', 'compat', '[Compatibility]\r\nInst16=2097152\r\n')):
            with self.subTest(log=log):
                r, text = run_host(exe, 'C:\\CIUKI\\INST16.EXE', OUT / log, 300, command=command, CIUKI_APP16_WININI=winini)
                disk = disk_of(text)
                try:
                    self.assertEqual(r, 0, text[-3000:])
                    self.assertIn('status=0 exit=77 faults=0', text, text[-3000:])
                finally:
                    if disk:
                        shutil.rmtree(disk, ignore_errors=True)

    def test_acme_engine_api(self):
        """The calls of the ACME setup engine and the WinZip SE stub (apps/acme16.c): window properties, the
        Setup Toolkit GDI/USER additions, NULL-safe lstrcpy, and the 9x long-file-name interface of DOS3Call."""
        tools = app_fixtures.watcom()
        self.assertIsNotNone(tools, 'pinned Open Watcom installer required')
        exe = app_fixtures.build_app(tools, 'acme16')
        r, text = run_host(exe, 'C:\\CIUKI\\ACME16.EXE', OUT / 'acme16.log', 300)
        disk = disk_of(text)
        try:
            self.assertEqual(r, 0, text[-5000:])
            self.assertIn('status=0 exit=77 faults=0', text, text[-3000:])
            calls = calls_of(text)
            for call in ('USER.24', 'USER.25', 'USER.26', 'USER.131', 'USER.166', 'USER.167', 'USER.236', 'USER.238',
                         'USER.517', 'USER.518', 'GDI.38', 'GDI.154', 'GDI.156', 'GDI.313', 'GDI.104', 'KERNEL.88',
                         'KERNEL.89', 'KERNEL.353'):
                self.assertIn(call, calls)
        finally:
            if disk:
                shutil.rmtree(disk, ignore_errors=True)

    def test_exit_windows_restart_does_not_return(self):
        """ExitWindows(EW_REBOOTSYSTEM) of an installer's last step (InstallShield 3 SdFinishReboot): an accepted
        request ends the calling task as the real system going down does, instead of returning TRUE to an engine that
        takes a return as a failed restart and rolls its installation back. The program returns 120 when the host
        lets it go on (old code)."""
        tools = app_fixtures.watcom()
        self.assertIsNotNone(tools, 'pinned Open Watcom installer required')
        exe = app_fixtures.build_app(tools, 'inst16', ('ddeml.lib', 'shell.lib', 'ver.lib'))
        r, text = run_host(exe, 'C:\\CIUKI\\INST16.EXE', OUT / 'inst16-restart.log', 300, command='restart')
        disk = disk_of(text)
        try:
            self.assertEqual(r, 0, text[-5000:])
            self.assertIn('status=0 exit=0 faults=0', text, text[-3000:])
            self.assertIn('USER.7', calls_of(text))
        finally:
            if disk:
                shutil.rmtree(disk, ignore_errors=True)

    def test_self_loading_program(self):
        nasm = shutil.which('nasm')
        if not nasm:
            self.skipTest('nasm required to assemble the self-loader')
        out = OUT / 'selfload'
        out.mkdir(parents=True, exist_ok=True)
        seg1 = out / 'selfload16.bin'
        subprocess.run([nasm, '-f', 'bin', '-o', str(seg1), str(ROOT / 'tests/host/win16/apps/selfload16.asm')],
                       check=True, timeout=60)
        code = seg1.read_bytes()
        boot, load = struct.unpack_from('<H', code, 4)[0], struct.unpack_from('<H', code, 8)[0]
        data = bytearray(32)
        data[0x10] = 42
        model = {'header': {'flags': 0x0802 | 0x0800, 'autodata': 3, 'heap': 0, 'stack': 0x100, 'cs': 2, 'ip': 0,
                            'ss': 3, 'sp': 0x1f0},
                 'resident': [['SELFLD16', 0]],
                 'modules': ['KERNEL'],
                 'entries': [],
                 'segments': [{'flags': 0x0050, 'hex': code.hex(), 'allocation': len(code), 'relocs': [
                                 {'type': 3, 'flags': 0, 'source': 4, 'target1': 1, 'target2': boot},
                                 {'type': 3, 'flags': 0, 'source': 8, 'target1': 1, 'target2': load}]},
                              # program: mov al,[10h]; mov ah,4Ch; int 21h (exit with the DGROUP marker)
                              {'flags': 0x0050, 'hex': 'a01000b44ccd21', 'allocation': 16},
                              {'flags': 0x0041, 'hex': data.hex(), 'allocation': 0x200}]}
        image = out / 'selfld16.exe'
        image.write_bytes(fixtures.synthetic({'model': model}))
        r, text = run_host(image, 'C:\\CIUKI\\SELFLD16.EXE', OUT / 'selfload16.log', 120)
        disk = disk_of(text)
        if disk:
            shutil.rmtree(disk, ignore_errors=True)
        self.assertEqual(r, 0, text[-5000:])
        self.assertIn('status=0 exit=42 faults=0', text, text[-3000:])
        calls = calls_of(text)
        for call in ('KERNEL.668', 'KERNEL.403', 'KERNEL.667'):
            self.assertIn(call, calls)

    # ---- original installers ------------------------------------------------------------------
    def installer_run(self, name, entry, command='', defaults='40', timeout=3000, script=None, instructions='40000000000',
                      env=None):
        """One original installer from <name>/<entry> read in place as D:. Returns (directory, log text, disk)."""
        source = installer(name, entry)
        if not source:
            self.skipTest('no local original ' + name)
        extra = dict(CIUKI_APP16_CDROM=str(source), CIUKI_APP16_INSTRUCTIONS=instructions,
                     CIUKI_APP16_DEFAULTS=defaults, CIUKI_APP16_POLL_TICK='1', **(env or {}))
        if script:
            extra['CIUKI_APP16_SCRIPT'] = script
        guest = 'D:\\' + entry
        r, text = run_host(source / entry, guest, OUT / (name + '.log'), timeout, command=command, **extra)
        disk = disk_of(text)
        return source, r, text, disk

    def assert_closed(self, text, *images):
        """Static closure of each NE image (every import it names is implemented) and dynamic closure
        (every module.ordinal the run called is an implemented export)."""
        for path, role in images:
            result = closure.close([closure.inspect(path, role)])
            self.assertEqual(result['missing'], [], str(path))
        available = {(module, ordinal) for (module, _), ordinal in closure.exports().items() if ordinal}
        for call in calls_of(text):
            module, ordinal = call.split('.')
            self.assertIn((module, int(ordinal)), available, call + ' is not an implemented export')

    def finish(self, r, text, disk):
        self.assertEqual(r, 0, text[-4000:])
        self.assertRegex(text, r'status=0 exit=\d+ faults=0', text[-3000:])

    def test_wise16_letris(self):
        """Wise 16-bit (GLBSSTUB, WISE0001 engine): Letris, 1998 shareware."""
        source, r, text, disk = self.installer_run('wise16-letris', 'letrisinstall.exe')
        try:
            self.finish(r, text, disk)
            self.assertIn('Installation Complete!', text)
            self.assertTrue((disk / 'C/program_/xtreme/Letris/Letris.exe').is_file())
            self.assertTrue((disk / 'C/program_/xtreme/Letris/INSTALL.LOG').is_file())
            self.assert_closed(text, (source / 'letrisinstall.exe', 'launcher'))
        finally:
            shutil.rmtree(disk, ignore_errors=True)

    def test_wise16_opera(self):
        """Wise 16-bit: Opera 3.10 for Windows 3.1; WM_WININICHANGE is posted at the end."""
        source, r, text, disk = self.installer_run('wise16-opera', 'o310e16.exe')
        try:
            self.finish(r, text, disk)
            self.assertIn('Opera has been successfully installed', text)
            self.assert_closed(text, (source / 'o310e16.exe', 'launcher'))
        finally:
            shutil.rmtree(disk, ignore_errors=True)

    def test_wise16_popdemo(self):
        """Wise 16-bit: a 1998 game demo; a TrueType font with its .FOT, a shared DLL, a Start menu group, WIN.INI."""
        source, r, text, disk = self.installer_run('wise16-popdemo', 'Setup.exe')
        try:
            self.finish(r, text, disk)
            self.assertIn('Installation Completed!', text)
            self.assertTrue((disk / 'C/Zero/Pop!/Pop.exe').is_file())
            self.assertTrue((disk / 'C/Zero/Pop!/INSTALL.LOG').is_file())
            self.assertTrue((disk / 'C/WINDOWS/SYSTEM/Jester.FOT').is_file())
            self.assertTrue((disk / 'C/WINDOWS/Start Menu/Programs/Pop!').is_dir())
            self.assertTrue((disk / 'C/WINDOWS/WIN.INI').is_file())
            self.assert_closed(text, (source / 'Setup.exe', 'launcher'))
        finally:
            shutil.rmtree(disk, ignore_errors=True)

    def test_mssetup_toolkit(self):
        """Microsoft Setup Toolkit (SETUP.EXE, _MSSETUP, MSCOMSTF/MSUILSTF/MSINSSTF/MSSHLSTF, WING.MST): the
        Windows 3.x WinG SDK, a ZIP self-extractor expanded once beside the run."""
        source = installer('mssetup-wing', 'WING10.EXE')
        if not source:
            self.skipTest('no local original mssetup-wing')
        cd = OUT / 'wing-cd'
        shutil.rmtree(cd, ignore_errors=True)
        cd.mkdir(parents=True)
        with zipfile.ZipFile(source / 'WING10.EXE') as z:
            z.extractall(cd)
        r, text = run_host(cd / 'SETUP.EXE', 'D:\\SETUP.EXE', OUT / 'mssetup-wing.log', 1500, CIUKI_APP16_CDROM=str(cd),
                           CIUKI_APP16_INSTRUCTIONS='40000000000', CIUKI_APP16_DEFAULTS='40', CIUKI_APP16_POLL_TICK='1')
        disk = disk_of(text)
        try:
            self.finish(r, text, disk)
            self.assertIn('Setup Succeeded!', text)
            self.assertNotIn('Setup Failed', text)
            for name in ('BIN/WING.DLL', 'BIN/WINGDE.DLL', 'HELP/WING.HLP', 'INCLUDE/WING.H', 'LIB/WING.LIB'):
                self.assertTrue((disk / 'C/WING' / name).is_file(), name)
            self.assertTrue((disk / 'C/WINDOWS/SYSTEM/WING.DLL').is_file())
            group = disk / 'C/WINDOWS/Start Menu/Programs/WinG SDK'
            self.assertTrue(group.is_dir() and len(list(group.glob('*.lnk'))) >= 5, 'Program Manager group items')
            self.assert_closed(text, (cd / 'SETUP.EXE', 'launcher'))
        finally:
            if disk:
                shutil.rmtree(disk, ignore_errors=True)
            shutil.rmtree(cd, ignore_errors=True)

    def test_vb3_setup_toolkit_bootstrap(self):
        """Microsoft Visual Basic 3.0 Setup Toolkit bootstrap (the original 1993 SETUP.EXE, version 1.00.004 of the
        toolkit update SETUPK.EXE): it reads SETUP.LST, finds VER.DL_ and the second stage on the source medium,
        copies the second stage to the Windows directory, starts it with the source directory on its command line and
        waits. The second stage is an authored stand-in for a Visual Basic SETUP1.EXE (apps/vbsetup1.c: VerInstallFile,
        a PROGMAN group by DDE, an INI entry), since a VB-built SETUP1.EXE needs VBRUN300.DLL of the product."""
        source = installer('vb3-setupk', 'SETUPK.EXE')
        if not source:
            self.skipTest('no local original vb3-setupk')
        tools = app_fixtures.watcom()
        self.assertIsNotNone(tools, 'pinned Open Watcom installer required')
        cd = OUT / 'vb3-cd'
        shutil.rmtree(cd, ignore_errors=True)
        cd.mkdir(parents=True)
        with zipfile.ZipFile(source / 'SETUPK.EXE') as z:
            (cd / 'SETUP.EXE').write_bytes(z.read('SETUP.EXE'))
        shutil.copy(app_fixtures.build_app(tools, 'vbsetup1', ('ddeml.lib', 'ver.lib')), cd / 'SETUP1.EXE')
        (cd / 'VER.DL_').write_bytes(app_fixtures.szdd(app_fixtures.versioned_ne('VER', 0x3000a, 0x67), 'VER.DLL'))
        (cd / 'SETUP.LST').write_bytes(b'SETUP1.EXE\r\n')
        r, text = run_host(cd / 'SETUP.EXE', 'D:\\SETUP.EXE', OUT / 'vb3-setup.log', 900, CIUKI_APP16_CDROM=str(cd),
                           CIUKI_APP16_INSTRUCTIONS='40000000', CIUKI_APP16_DEFAULTS='40', CIUKI_APP16_POLL_TICK='1')
        disk = disk_of(text)
        try:
            self.finish(r, text, disk)
            self.assertIn('APP16_CHILD status=0 exit=55', text, 'the second stage ran every step')
            self.assertNotIn('APP16_MESSAGEBOX', text, 'the bootstrap reported no error')
            self.assertTrue((disk / 'C/WINDOWS/setup1.exe').is_file(), 'the bootstrap copied the second stage')
            self.assertTrue((disk / 'C/VBAPP/VER.DLL').is_file(), 'VerInstallFile of the expanded VER.DL_')
            self.assertTrue((disk / 'C/VBAPP/SETUP1.LOG').read_text().startswith('source=D:'))
            self.assertIn('InstallDir=C:\\VBAPP', (disk / 'C/WINDOWS/WIN.INI').read_text(errors='replace'))
            self.assertTrue((disk / 'C/WINDOWS/Start Menu/Programs/VB Sample/VB Sample.lnk').is_file())
            self.assert_closed(text, (cd / 'SETUP.EXE', 'launcher'), (cd / 'SETUP1.EXE', 'engine'))
        finally:
            if disk:
                shutil.rmtree(disk, ignore_errors=True)
            shutil.rmtree(cd, ignore_errors=True)

    def test_vb4_setup_toolkit_real_second_stage(self):
        """Microsoft Visual Basic 4.0 Setup Toolkit, a real installer: MeggieSoft Rummy 500 (SETUP.EXE bootstrap + the
        VB4-16-built SETUP1.EXE, SETUP.LST, STKIT416.DLL) with the Microsoft VB4 16-bit runtime installed on the
        host's C:\\WINDOWS\\SYSTEM (VB40016.DLL, OC25.DLL, TYPELIB.DLL and the OLE 2 DLLs of the redistributable
        vb40016a.EXE). The bootstrap runs SETUP1.EXE /REGSERVER (the $(EXESelfRegister) File1 entry: the VB runtime
        loads OC25/OLE 2, registers its window classes and exits 0), then SETUP1.EXE "D:\\" itself. Known stop: the
        VB runtime of the full start refuses TYPELIB.DLL as out of date and ends (docs/validation/fx-inst-win16.md,
        Round 3); the run is checked for what is proven: both second-stage launches complete without a fault."""
        source = installer('vb-runtime16', 'x-mrummy/setup.exe')
        if not source or not installer('vb-runtime16', 'x-vb4rt16/OC25.DLL'):
            self.skipTest('no local original vb-runtime16 (Rummy 500 and the vb40016a.EXE files)')
        library = OUT / 'vb4-runtime'
        shutil.rmtree(library, ignore_errors=True)
        library.mkdir(parents=True)
        for name in ('VB40016.DLL', 'OC25.DLL', 'TYPELIB.DLL', 'OLE2.DLL', 'COMPOBJ.DLL', 'STORAGE.DLL', 'OLE2DISP.DLL',
                     'OLE2NLS.DLL', 'OLE2PROX.DLL', 'STKIT416.DLL', 'VAEN2.DLL', 'SCP.DLL', 'CTL3DV2.DLL', 'COMDLG16.OCX'):
            shutil.copy(source / 'x-vb4rt16' / name, library / name)
        cd = source / 'x-mrummy'
        r, text = run_host(cd / 'setup.exe', 'D:\\setup.exe', OUT / 'vb4-rummy.log', 900, CIUKI_APP16_CDROM=str(cd),
                           CIUKI_APP16_LIBDIR=str(library), CIUKI_APP16_DESKTOP='640x480x32',
                           CIUKI_APP16_INSTRUCTIONS='40000000000', CIUKI_APP16_DEFAULTS='40', CIUKI_APP16_POLL_TICK='1')
        disk = disk_of(text)
        try:
            self.assertEqual(r, 0, text[-3000:])
            self.assertIn('faults=0', text)
            self.assertIn('APP16_CHILDREN 2', text, 'SETUP1.EXE /REGSERVER and SETUP1.EXE "D:\\"')
            self.assertEqual(text.count('APP16_CHILD status=0 exit=0'), 2)
            self.assertNotIn('undefined dynalink', text)
            def present(folder, name):
                return any(p.name.lower() == name.lower() for p in (disk / folder).iterdir())
            for name in ('VB40016.DLL', 'OC25.DLL', 'TYPELIB.DLL', 'COMPOBJ.DLL'):
                self.assertTrue(present('C/WINDOWS/SYSTEM', name), name + ' loaded from the system directory')
        finally:
            if disk:
                shutil.rmtree(disk, ignore_errors=True)
            shutil.rmtree(library, ignore_errors=True)

    # ---- 16-bit self-extractors and the Microsoft ACME setup -------------------------------------
    @staticmethod
    def zip_matches(archive, root):
        """Every file of a ZIP payload is under `root` (names compared without case) with its CRC-32."""
        seen = {}
        for path in Path(root).rglob('*'):
            if path.is_file():
                seen[path.relative_to(root).as_posix().lower()] = zlib.crc32(path.read_bytes()) & 0xffffffff
        with zipfile.ZipFile(archive) as z:
            members = [i for i in z.infolist() if not i.is_dir()]
            for i in members:
                name = i.filename.lower()
                tail = [k for k in seen if k == name or k.endswith('/' + name)]
                if not tail or seen[tail[0]] != i.CRC:
                    return False, i.filename
        return True, len(members)

    def acme_closed(self, text, folder, names=('MSSETUP', 'MSCPYDIS', 'TRANS16', 'ACMSETUP')):
        """Static closure of the ACME bootstrap, engine and libraries (imports of the product's own libraries
        resolve to the shipped files) and dynamic closure of every ordinal the run called."""
        for path, role in (('Setup.exe', 'launcher'), ('setup/acmsetup.exe', 'engine'), ('setup/mssetup.dll', 'helper'),
                           ('setup/mscpydis.dll', 'helper'), ('setup/trans16.dll', 'helper')):
            image = next((p for p in Path(folder).rglob('*') if p.is_file() and p.relative_to(folder).as_posix().lower() == path.lower()), None)
            if image is None:
                image = next(p for p in Path(folder).rglob('*') if p.is_file() and p.name.lower() == Path(path).name.lower())
            missing = [m for m in closure.close([closure.inspect(image, role)])['missing'] if m['module'] not in names]
            self.assertEqual(missing, [], path)
        available = {(module, ordinal) for (module, _), ordinal in closure.exports().items() if ordinal}
        for call in calls_of(text):
            module, ordinal = call.split('.')
            self.assertIn((module, int(ordinal)), available, call + ' is not an implemented export')

    def test_microhelp_sfx_nfs2sea(self):
        """MicroHelp Self-Extracting Windows Application (NE, ZIP payload, CTL3D): the Need for Speed II demo."""
        source, r, text, disk = self.installer_run('sfx-nfs2sea', 'NFS2SEA.EXE')
        try:
            self.finish(r, text, disk)
            self.assertIn('Extraction Complete!', text)
            ok, detail = self.zip_matches(source / 'NFS2SEA.EXE', disk / 'C')
            self.assertTrue(ok, detail)
            self.assertEqual(detail, 77, 'every file of the archive extracted')
            self.assert_closed(text, (source / 'NFS2SEA.EXE', 'launcher'))
        finally:
            if disk:
                shutil.rmtree(disk, ignore_errors=True)

    def test_winzip_sfx16_ppview16(self):
        """WinZip Self-Extractor 16-bit (1995-96 stub): it finds its own image through the 9x long-file-name
        interface of DOS3Call (7160h then 716Ch) and unzips 36 files with the right CRC-32."""
        source, r, text, disk = self.installer_run('acme-ppview16', 'PPVIEW16.EXE')
        try:
            self.finish(r, text, disk)
            self.assertIn('36 file(s) unzipped successfully', text)
            ok, detail = self.zip_matches(source / 'PPVIEW16.EXE', disk / 'C/PPSetup')
            self.assertTrue(ok, detail)
            self.assertEqual(detail, 36)
            self.assert_closed(text, (source / 'PPVIEW16.EXE', 'launcher'))
        finally:
            if disk:
                shutil.rmtree(disk, ignore_errors=True)

    def acme_cd(self, name, entry, member_root=''):
        source = installer(name, entry)
        if not source:
            self.skipTest('no local original ' + name)
        cd = OUT / (name + '-cd')
        shutil.rmtree(cd, ignore_errors=True)
        cd.mkdir(parents=True)
        with zipfile.ZipFile(source / entry) as z:
            z.extractall(cd)
        return cd / member_root

    def acme_run(self, cd, log, entry='SETUP.EXE', **extra):
        env = dict(CIUKI_APP16_CDROM=str(cd), CIUKI_APP16_INSTRUCTIONS='40000000000', CIUKI_APP16_DEFAULTS='40',
                   CIUKI_APP16_POLL_TICK='1', **extra)
        r, text = run_host(cd / entry, 'D:\\' + entry, OUT / log, 3000, **env)
        return r, text, disk_of(text)

    def test_acme16_ppview97_installs(self):
        """Microsoft ACME Setup 16-bit (SETUP.EXE bootstrap, ACMSETUP.EXE, MSSETUP.DLL, MSCPYDIS.DLL, TRANS16.DLL,
        TRANS16.STF): PowerPoint Viewer 97 for Windows 3.x copied, its OLE2 files and registrations done through
        ShellExecute(regedit), the Program Manager group made, ending in the restart ExitWindowsExec. The run uses
        the Windows 3.1 GetVersion (WIN.INI [Compatibility] ACMSETUP=0x00200000, the NE module name of the engine): the product itself refuses a 32-bit Windows."""
        cd = self.acme_cd('acme-ppview16', 'PPVIEW16.EXE')
        r, text, disk = self.acme_run(cd, 'acme-ppview97.log', 'Setup.exe', CIUKI_APP16_WININI=COMPAT_SETUP)
        try:
            self.finish(r, text, disk)
            self.assertIn('APP16_CHILD status=0 exit=0', text)
            self.assertIn('Install Now Click here to install the Microsoft PowerPoint Viewer 97', text)
            for name in ('PPTVIEW/PPTVIEW.EXE', 'PPTVIEW/PPTVIEW.DLL', 'PPTVIEW/README.TXT', 'PPTVIEW/XLATORS/PP8TRANS.DLL',
                         'WINDOWS/SYSTEM/OLE2.DLL', 'WINDOWS/SYSTEM/COMPOBJ.DLL', 'WINDOWS/SYSTEM/DIB.DRV',
                         'WINDOWS/MSAPPS/GRPHFLT/PICTIMP.FLT', 'WINDOWS/_MSSETUP.BAT'):
                self.assertTrue((disk / 'C' / name).is_file(), name)
            self.assertTrue((disk / 'C/WINDOWS/Start Menu/Programs/Microsoft Office/PowerPoint Viewer.lnk').is_file(),
                            'Program Manager group item')
            self.assertIn('APP16_SHELLEXECUTE verb=open file=regedit.exe parameters=/s C:\\WINDOWS\\SYSTEM\\ole2.reg', text)
            self.assertIn('APP16_EXITWINDOWS flags=0', text, 'the restart that completes the system files')
            self.acme_closed(text, cd)
        finally:
            if disk:
                shutil.rmtree(disk, ignore_errors=True)
            shutil.rmtree(cd, ignore_errors=True)

    def test_acme16_ppview97_refuses_win9x(self):
        """The same engine on the host's own Windows 9x version: TRANS16.DLL's WarnOn32BitOS custom action ends
        the setup with its own message, as the product does on Windows 95 (not a host defect)."""
        cd = self.acme_cd('acme-ppview16', 'PPVIEW16.EXE')
        r, text, disk = self.acme_run(cd, 'acme-ppview97-9x.log', 'Setup.exe')
        try:
            self.finish(r, text, disk)
            self.assertIn('is designed to run on Windows 16-bit operating systems like Microsoft Windows 3.x', text)
            self.assertIn('was not completed successfully', text)
            self.assertIn('APP16_CHILD status=0 exit=1', text)
            self.assertFalse((disk / 'C/PPTVIEW').exists())
            self.acme_closed(text, cd)
        finally:
            if disk:
                shutil.rmtree(disk, ignore_errors=True)
            shutil.rmtree(cd, ignore_errors=True)

    def test_acme16_translator_precondition(self):
        """ACME 16-bit, PowerPoint 97 Translator for PowerPoint 4.0: the script runs its CheckPPV/WarnOn32BitOS custom
        actions; without PowerPoint 4.0 or the Viewer the product's own check ends the setup."""
        cd = self.acme_cd('acme-pp8trans', 'PP8TRANS.EXE', 'PP8TRANS')
        r, text, disk = self.acme_run(cd, 'acme-pp8trans.log')
        try:
            self.finish(r, text, disk)
            self.assertIn('Welcome to the PowerPoint 97 Translator installation program', text)
            self.assertIn('was not completed successfully', text)
            self.assertIn('APP16_CHILD status=0 exit=1', text)
            self.acme_closed(text, cd)
        finally:
            if disk:
                shutil.rmtree(disk, ignore_errors=True)
            shutil.rmtree(cd, ignore_errors=True)

    def test_acme16_cabinet_bootstrap_hands_off_to_32bit(self):
        """The Excel Viewer's 16-bit ACME bootstrap (SETUP.EXE, SETUP.LST [Windows 95 Files]) expands its cabinet
        and hands off to the 32-bit ACMSETUP through WinExec of a PE (fx-installcompat semantics)."""
        cd = self.acme_cd('acme-excelvwr', 'EXCELVWR.EXE')
        r, text, disk = self.acme_run(cd, 'acme-excelvwr.log')
        try:
            self.finish(r, text, disk)
            self.assertRegex(text, r'APP16_LAUNCH_PE show=1 "C:\\~MSSETUP\.T\\~MSSTFQF\.T\\ACMSETUP\.EXE" /T xlview\.stf /S D:\\')
            self.assert_closed(text, (cd / 'SETUP.EXE', 'launcher'))
        finally:
            if disk:
                shutil.rmtree(disk, ignore_errors=True)
            shutil.rmtree(cd, ignore_errors=True)

    def test_is3_acrobat_reader_16_own_gate(self):
        """InstallShield 3 self-extractor (AR16E30.EXE) on its own: the three-task chain the original builds
        (self-extractor -> SETUP.EXE -sms -> engine) runs to the engine's own gate, which refuses Windows 95/98
        as on the real system ("requires Windows 3.1x - 16 bit, and you are running Windows 95"); the extractor
        removes its expanded files again."""
        source = installer('ar30-16', 'AR16E30.EXE')
        if not source:
            self.skipTest('no local original ar30-16')
        extra = dict(CIUKI_APP16_CDROM=str(source), CIUKI_APP16_INSTRUCTIONS='40000000000', CIUKI_APP16_DEFAULTS='40',
                     CIUKI_APP16_POLL_TICK='1')
        r, text = run_host(source / 'AR16E30.EXE', 'D:\\AR16E30.EXE', OUT / 'ar30-16.log', 3400, **extra)
        disk = disk_of(text)
        try:
            self.finish(r, text, disk)
            self.assertIn('This will install Adobe Acrobat Reader 3.0', text)
            self.assertIn('requires Windows 3.1x - 16 bit', text)
            self.assertIn('you are running Windows 95', text)
            self.assertNotIn('Setup Initialization Error', text)    # the -sms hand-off to SETUP.EXE and the engine
            self.assertNotIn('APP16_CHILD_LEFT', text)
            self.assertFalse((disk / 'C/WINDOWS/~EXB0000').exists(), 'the self-extractor removes its files')
            self.assert_closed(text, (source / 'AR16E30.EXE', 'launcher'))
        finally:
            if disk:
                shutil.rmtree(disk, ignore_errors=True)

    def test_is3_acrobat_reader_16_installs_on_windows_3x(self):
        """The same self-extractor chain on the Windows version its product accepts (the fixture answers
        KERNEL.GetVersion 3.11, `CIUKI_APP16_GETVERSION`): the four tasks (extractor, SETUP.EXE, engine, `_ISDEL.EXE`)
        install Acrobat Reader 3.0 16-bit to the product's own "Setup is Complete!", the extractor sees the engine
        gone and ends, and every task ends. Before fx-inst-win16 the windows a task left behind stayed alive after
        it ended; SETUP.EXE's HWND_BROADCAST SendMessage waited for the receiver that no longer existed, the extractor
        polled GetModuleHandle for the rest of the run, and the extractor's own progress window procedure (destroying
        its window from WM_TIMER, then DefWindowProc on the handle just destroyed) took a fault."""
        source = installer('ar30-16', 'AR16E30.EXE')
        if not source:
            self.skipTest('no local original ar30-16')
        extra = dict(CIUKI_APP16_CDROM=str(source), CIUKI_APP16_INSTRUCTIONS='4000000000', CIUKI_APP16_DEFAULTS='40',
                     CIUKI_APP16_POLL_TICK='1', CIUKI_APP16_GETVERSION='0b03')
        r, text = run_host(source / 'AR16E30.EXE', 'D:\\AR16E30.EXE', OUT / 'ar30-16-win311.log', 3400, **extra)
        disk = disk_of(text)
        try:
            self.finish(r, text, disk)
            self.assertIn('APP16_CHILDREN 3', text)
            self.assertNotIn('APP16_CHILD_LEFT', text)
            self.assertIn('Setup is Complete!', text)
            self.assertNotIn('Setup Initialization Error', text)
            self.assertIn('progman op=AddItem group=Adobe Acrobat item=Acrobat Reader 3.0', text)
            self.assertIn('progman op=AddItem group=Adobe Acrobat item=Uninstall Acrobat Reader 3.0', text)
            read16 = disk / 'C/Acrobat3/Read16'
            for name in ('ACRORD16.EXE', 'ACROCORE.DLL', 'README.TXT', 'ACROBAT.PDF'):
                self.assertTrue((read16 / name).is_file(), name)
            group = disk / 'C/WINDOWS/Start Menu/Programs/Adobe Acrobat'
            self.assertEqual(sorted(p.name for p in group.glob('*.lnk')),
                             ['Acrobat Reader 3.0.lnk', 'Uninstall Acrobat Reader 3.0.lnk'])
            self.assertTrue((disk / 'C/WINDOWS/UNINST16.EXE').is_file(), 'the uninstaller stays for the user')
            self.assertFalse((disk / 'C/WINDOWS/~EXB0000').exists(), 'the self-extractor removes its files')
            self.assert_closed(text, (source / 'AR16E30.EXE', 'launcher'))
        finally:
            if disk:
                shutil.rmtree(disk, ignore_errors=True)

    def test_is3_tiptap_two_disks(self):
        """InstallShield 3 (TipTap Lite 2.2.1, two data disks _SETUP.1/_SETUP.2 in one folder) in silent mode
        (-s, setup.iss): launcher, engine and `_ISDEL.EXE` and the engine's decompression server (`_INz0433._MP
        0 /S`, started by the engine because TT211K8.DLL, 768000 bytes, continues on _SETUP.2) are tasks of one host;
        the server and the engine exchange messages. The install completes: the whole product tree (TT211K8.DLL
        included), the five TrueType fonts with their .FOT files and the WIN.INI [Fonts] entries, the SYSTEM.INI
        device, the private INI, the Program Manager group with its six items (Start menu), `ResultCode=0` in the
        response log and the restart the script ends with: `ExitWindows(EW_REBOOTSYSTEM)` is accepted and ends the
        session (the engine leaves its temporary files to WININIT.INI for the restart, as on Windows 9x); a return
        of that call made the engine run `UNINST16 -a` and roll everything back (the old behaviour)."""
        source, r, text, disk = self.installer_run('is3-tiptap', 'setup.exe', command='-s -f1D:\\setup.iss -f2C:\\setup.log',
                                                   defaults='0')
        try:
            self.finish(r, text, disk)
            self.assertIn('APP16_CHILDREN 3', text)
            self.assertNotIn('APP16_CHILD_LEFT', text)
            self.assertNotIn('app16 fault', text)
            self.assertIn('USER.7', calls_of(text), 'the script ends with ExitWindows')
            for item in ('TipTap Lite v2.2.1 Shareware', 'TipTap Readme English', 'TipTap Readme Deutsch',
                         'TipTap Readme Espa\u00f1ol', 'TipTap Font Deleter', 'Uninstall'):
                self.assertIn('progman op=AddItem group=PolyVision Software item=' + item, text)
            self.assertNotIn('progman op=DeleteItem', text, 'the installation was rolled back')
            tip = disk / 'C/TipTap'
            for name, size in (('TIPTAP22.EXE', 68624), ('TT2NGN.EXE', 30208), ('TT2SAY.DLL', 16400), ('DEISL1.ISU', 4204),
                               ('TT211K8.DLL', 768000)):   # TT211K8.DLL is the data that continues on _SETUP.2
                self.assertEqual((tip / name).stat().st_size, size, name)
            group = disk / 'C/WINDOWS/Start Menu/Programs/PolyVision Software'
            self.assertEqual(len(list(group.glob('*.lnk'))), 6)
            system = disk / 'C/WINDOWS/SYSTEM'
            for font in ('TIPTG___', 'TIPTGL__', 'TIPTS___', 'TIPTK___', 'TIPTP___'):
                self.assertTrue((system / (font + '.TTF')).is_file() and (system / (font + '.FOT')).is_file(), font)
            self.assertTrue((system / 'CTL3D.DLL').is_file() and (system / 'DVA.386').is_file())
            win_ini = (disk / 'C/WINDOWS/WIN.INI').read_text(errors='replace')
            self.assertIn('TipTap Gothic (TrueType)=TIPTG___.FOT', win_ini)
            self.assertIn('device=DVA.386', (disk / 'C/WINDOWS/SYSTEM.INI').read_text(errors='replace'))
            self.assertIn('provw=C:\\TipTap', (disk / 'C/WINDOWS/TIPTAPL.INI').read_text(errors='replace'))
            log = (disk / 'C/setup.log').read_text(errors='replace')
            self.assertIn('ResultCode=0', log)
            self.assertNotIn('ResultCode=-1', log)
            self.assertTrue((disk / 'C/WINDOWS/UNINST16.EXE').is_file(), 'the uninstaller stays for the user')
            self.assertIn('NUL=C:\\WINDOWS\\_INS0433._MP', (disk / 'C/WINDOWS/WININIT.INI').read_text(errors='replace'))
            self.assert_closed(text)
        finally:
            shutil.rmtree(disk, ignore_errors=True)


if __name__ == '__main__':
    unittest.main()
