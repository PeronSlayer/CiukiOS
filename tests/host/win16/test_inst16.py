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
import os, re, shutil, struct, subprocess, unittest, zipfile, resource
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

    def test_is3_acrobat_reader_16(self):
        """InstallShield 3 self-extractor (AR16E30.EXE), in two stages.
        1. The self-extractor runs: its progress dialog, the 3.2 MB archive expanded into C:\\WINDOWS\\~EXB0000
           (SETUP.EXE, _INST16.EX_, _SETUP.LIB, SETUP.INS ...), SETUP.EXE started with WinExec (its registered
           messages broadcast to the extractor's windows), which expands _INST16.EX_ into _INS0433._MP and
           expands and starts it. The extractor-to-SETUP "-sms" hand-off does not complete yet (docs/validation), so
           stage 1 is stopped by an instruction budget just after the engine file is created.
        2. The extracted SETUP.EXE runs on its own as D: (the files of stage 1): the engine (an NE of 246
           imports with 5 resource-DLL calls, a CTL3D WH_CBT hook) reaches the product's own gate, which
           refuses Windows 95/98 as on the real system ("requires Windows 3.1x - 16 bit, and you are
           running Windows 95")."""
        source = installer('ar30-16', 'AR16E30.EXE')
        if not source:
            self.skipTest('no local original ar30-16')
        extra = dict(CIUKI_APP16_CDROM=str(source), CIUKI_APP16_INSTRUCTIONS='40000000000', CIUKI_APP16_DEFAULTS='40',
                     CIUKI_APP16_POLL_TICK='1')
        # Stage 1 stops at 700 M guest instructions: SETUP.EXE was started at 682 M and its engine created
        # at 710 M, the self-extractor deletes the expanded files when SETUP.EXE ends.
        stage1 = dict(extra, CIUKI_APP16_INSTRUCTIONS='700000000')
        r, text = run_host(source / 'AR16E30.EXE', 'D:\\AR16E30.EXE', OUT / 'ar30-16-sfx.log', 3400, **stage1)
        disk = disk_of(text)
        payload = OUT / 'ar30-16-payload'
        shutil.rmtree(payload, ignore_errors=True)
        try:
            self.assertIn('This will install Adobe Acrobat Reader 3.0', text)
            extracted = disk / 'C/WINDOWS/~EXB0000'
            names = {f.name.lower() for f in extracted.iterdir()}
            for name in ('setup.exe', '_inst16.ex_', '_setup.lib', 'setup.ins', '_setup.dll', '_isdel.exe', 'setup.pkg'):
                self.assertIn(name, names)
            self.assertTrue((disk / 'C/WINDOWS/_INS0433._MP').is_file(), 'SETUP.EXE expanded _INST16')
            shutil.copytree(extracted, payload)
        finally:
            if disk:
                shutil.rmtree(disk, ignore_errors=True)
        extra['CIUKI_APP16_CDROM'] = str(payload)
        try:
            r, text = run_host(payload / 'setup.exe', 'D:\\setup.exe', OUT / 'ar30-16.log', 3400, **extra)
            disk = disk_of(text)
            self.finish(r, text, disk)
            self.assertIn('requires Windows 3.1x - 16 bit', text)
            self.assertIn('you are running Windows 95', text)
            engine = disk / 'C/WINDOWS/_INS0433._MP'
            self.assertTrue(engine.is_file())
            self.assert_closed(text, (engine, 'engine'), (payload / 'setup.exe', 'launcher'))
        finally:
            if disk:
                shutil.rmtree(disk, ignore_errors=True)
            shutil.rmtree(payload, ignore_errors=True)

    def test_is3_tiptap_first_disk(self):
        """InstallShield 3 (TipTap Lite 2.2.1, two data disks _SETUP.1/_SETUP.2 in one folder) in silent mode
        (-s, setup.iss response file): the engine expands and runs, CTL3D registers its WH_CBT hook, files of
        disk 1 are decompressed to C:\\TipTap and the uninstall log is written. The install stops where the
        data continues on _SETUP.2 (the disk change has no answer in a response file)."""
        source, r, text, disk = self.installer_run('is3-tiptap', 'setup.exe', command='-s -f1D:\\setup.iss -f2C:\\setup.log')
        try:
            self.finish(r, text, disk)
            for name in ('TIPTAP22.EXE', 'TT2NGN.EXE', 'TT2SAY.DLL', 'DEISL1.ISU'):
                self.assertTrue((disk / 'C/TipTap' / name).is_file(), name)
            self.assertTrue((disk / 'C/WINDOWS/SYSTEM/CTL3D.DLL').is_file())
            self.assertIn(b'ResultCode=', (disk / 'C/setup.log').read_bytes())
            self.assert_closed(text, (disk / 'C/WINDOWS/_INS0433._MP', 'engine'))
        finally:
            shutil.rmtree(disk, ignore_errors=True)


if __name__ == '__main__':
    unittest.main()
