"""fx-stockapps host launch, PE/icon, registry, menu and update integration.

Run with nice -n 19 python3 -B -m unittest tests.host.win32.test_stockapps -v.
No image build, H1 adapter or guest execution.
SPDX-License-Identifier: MIT
"""
import importlib.util
import json
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

from scripts.win32 import census, stockapps, stubs, tapi32

ROOT = Path(__file__).resolve().parents[3]
OUT = ROOT / 'build/host/win32/stockapps'
FLAGS = ['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
         '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
         '-ffunction-sections', '-fdata-sections', '-Wl,--gc-sections',
         '-D_POSIX_C_SOURCE=200809L', '-DW32_HOST_MODEL',
         '-I' + str(ROOT / 'sdk/win32/include'), '-I' + str(ROOT / 'src/kernel/include')]


def load(name, path):
    spec = importlib.util.spec_from_file_location(name, ROOT / path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


class StockAppsTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        OUT.mkdir(parents=True, exist_ok=True)
        cls.rows = stockapps.programs()
        cls.images = {p.name: p for p in stockapps.build(OUT / 'pe')}

    def execute(self, command, **kwargs):
        result = subprocess.run(list(map(str, command)), capture_output=True, text=True, timeout=180, **kwargs)
        if result.returncode:
            print(result.stdout[-8000:] + result.stderr[-8000:], flush=True)
        self.assertEqual(result.returncode, 0, result.stdout[-8000:] + result.stderr[-8000:])
        return result.stdout

    def test_each_launcher_arguments_and_failures(self):
        for row in self.rows:
            binary = OUT / (stockapps.fixture_name(row) + '-host')
            self.execute([*FLAGS, '-DSTOCK_PROGRAM=' + json.dumps(row['program']),
                          '-DSTOCK_ARGUMENTS=' + json.dumps(row['arguments']),
                          '-DSTOCK_MODE=' + str(stockapps.mode(row)),
                          ROOT / 'apps/accessories/stock_launcher.c',
                          ROOT / 'tests/host/win32/stockapps_launcher_test.c', '-o', binary])
            if stockapps.mode(row) in (1, 2, 3, 4):
                self.compatibility_cases(binary, row)
                continue
            prefix = '"' + row['program'] + '"' + (' ' + row['arguments'] if row['arguments'] else '')
            if stockapps.mode(row) == 5:
                prefix += ' --windows'
            for tail in ('', 'readme.txt', '"C:\\Team17\\Worms Armageddon\\readme.rtf"',
                         '/p "C:\\A B\\readme.txt"', '"" "a\\\"b" "C:\\Games\\\\"',
                         '\t"a b"  /p  ', '"relative file.txt"', '"C:\\caf\u00e9.txt"'):
                # Preserve everything after the image token; don't decode/requote it.
                tail = tail.lstrip(' \t')
                expected = prefix + (' ' + tail if tail else '')
                for image in ('notepad.exe', '"C:\\Program Files\\Accessories\\WORDPAD.EXE"',
                              'C:\\"Program Files"\\Accessories\\WORDPAD.EXE'):
                    with self.subTest(path=row['path'], image=image, tail=tail):
                        self.execute([binary, image + (' \t' + tail if tail else ''), expected, 0, 0])
            self.execute([binary, 'stock.exe file.txt', prefix + ' file.txt', 2, 2])
            self.execute([binary, '"unterminated', '', 87, 0])
            self.execute([binary, '   ', '', 87, 0])
            self.execute([binary, 'x ' + 'a' * 32767, '', 206, 0])
            # Maximum output accepted, then one extra byte refused, never truncated.
            n = 32766 - len(prefix) - 1
            self.execute([binary, 'x ' + 'a' * n, prefix + ' ' + 'a' * n, 0, 0])
            self.execute([binary, 'x ' + 'a' * (n + 1), '', 206, 0])

    def compatibility_cases(self, binary, row):
        mode = stockapps.mode(row)
        cases = {
            1: [('', ''), ('desk.cpl', ' --panel=display'), ('DESKTOP', ' --panel=display'),
                ('"C:\\WINDOWS\\SYSTEM\\desk.cpl"', ' --panel=display'),
                ('timedate.cpl', ' --panel=datetime'), ('date/time', ' --panel=datetime'), ('DATE/TIME', ' --panel=datetime'), ('main.cpl', ' --panel=mouse')],
            2: [('', ''), ('/e,C:\\WINDOWS', ' --explore "/WINDOWS"'),
                ('/n,C:\\WINDOWS', ' --open "/WINDOWS"'),
                ('/select,C:\\WINDOWS\\CALC.EXE', ' "--select=/WINDOWS/CALC.EXE"'),
                ('/e, /select,"D:\\A B\\file.txt"', ' --explore "--select=/mnt/d/A B/file.txt"'),
                ('"C:\\A B"', ' "/A B"')],
            # fx-win16beta round 3: "scandskw [drive:] [/A] [/N] [/P]" (Windows 98 Resource Kit chapter 10); drives are
            # a mask (letter order, once each); /A adds the fixture's fixed disks C: and D: (A: removable, E: CD-ROM,
            # F: remote); /SILENT only suppresses SCANDSKW's own message boxes.
            3: [('', ''), ('D:', ' "/mnt/d/"'), ('/P', ' --preview'),
                ('/Preview d:', ' --preview "/mnt/d/"'), ('C: /p', ' --preview "/"'),
                ('c: d: /n', ' --noninteractive "/" "/mnt/d/"'), ('E: c: d: e:', ' "/" "/mnt/d/" "/mnt/e/"'),
                ('/NonInteractive', ' --noninteractive'), ('/A', ' "/" "/mnt/d/"'),
                ('/all /n /p e:', ' --preview --noninteractive "/" "/mnt/d/" "/mnt/e/"'),
                ('A:', ' "/mnt/a/"'), ('b: /n', ' --noninteractive "/mnt/b/"'), ('/SILENT c:', ' "/"')],
            4: [('', ' --disk-tool=defrag'), ('D:', ' --disk-tool=defrag:D'),
                ('c:', ' --disk-tool=defrag:C')],
        }[mode]
        prefix = '"' + row['program'] + '"'
        for tail, native in cases:
            self.execute([binary, 'stock.exe ' + tail, prefix + native, 0, 0])
        # SCANDSKW answers with Table 10.7 codes only: FFh for an invalid switch or command line (as Windows 98 SE's
        # SCANDSKW.EXE), FAh/FBh when ScanDisk cannot be started (not found, insufficient memory).
        invalid, too_long = (255, 255) if mode == 3 else (87, 206)
        for tail in {1: ['unknown.cpl', 'desk.cpl,,2', '/bad'],
                     2: ['/root,C:\\WINDOWS', '/select,', '/e,C:\\A C:\\B'],
                     3: ['/bad', 'D:\\folder', 'D', '1:', '/N /n', '/p /Preview', '/A /all', '/silent /SILENT',
                         '/OLDFS', '/SAGESET:1', '/SAGERUN:1', '/N:', '"D: E:"'],
                     4: ['/all', '/Q', '/noprompt', 'D: E:', 'A:']}[mode]:
            self.execute([binary, 'stock.exe ' + tail, '', invalid, 0])
        self.execute([binary, 'stock.exe', prefix + cases[0][1], 250 if mode == 3 else 2, 2])
        self.execute([binary, '"unterminated', '', invalid, 0])
        self.execute([binary, 'x ' + 'a' * 32767, '', too_long, 0])
        if mode == 3:
            # start /w scandskw waits for ScanDisk's result: Table 10.7 codes pass through, anything else is FFh.
            for code in (0, 1, 0xfa, 0xfb, 0xfc, 0xfd, 0xfe, 0xff):
                self.execute([binary, 'stock.exe C: /N', prefix + ' --noninteractive "/"', code, 0, code])
            for code in (2, 0xf9, 0x100, 0xc0000005, 0xdead):   # 0xdead: GetExitCodeProcess fails
                self.execute([binary, 'stock.exe C: /N', prefix + ' --noninteractive "/"', 255, 0, code])
            self.execute([binary, 'stock.exe C:', prefix + ' "/"', 255, 0, 0, 0xffffffff])   # WAIT_FAILED
            for error, code in ((2, 250), (3, 250), (8, 251), (14, 251), (5, 255), (1455, 255)):
                self.execute([binary, 'stock.exe D:', prefix + ' "/mnt/d/"', code, error])

    def test_native_compatibility_parsers(self):
        include = OUT / 'include'
        include.mkdir(exist_ok=True)
        if not (include / 'ciuki').exists():
            (include / 'ciuki').symlink_to(ROOT / 'sdk/sysroot-overlay/include/ciuki')
        binary = OUT / 'native-parsers'
        sources = ['tests/host/win32/stockapps_parsers_test.c', 'apps/files/app.c', 'apps/files/model.c',
                   'apps/files/transfer.c', 'apps/control/app.c', 'apps/accessories/scandisk_view.c', 'apps/accessories/acc.c']
        self.execute(['clang', '-I' + str(include), *FLAGS[1:], '-Wno-macro-redefined',
                      '-include', ROOT / 'tests/host/desktop/replay_base.h',
                      '-mllvm', '-asan-globals=0',
                      *[ROOT / p for p in sources], '-pthread', '-o', binary])
        self.assertIn('PASS stock compatibility native parsers:', self.execute([binary]))

    def test_scandisk_preview_worker(self):
        ui = load('stockapps_preview_toolkit', 'tests/host/desktop/test_deskui.py')
        include = OUT / 'include'
        include.mkdir(exist_ok=True)
        if not (include / 'ciuki').exists():
            (include / 'ciuki').symlink_to(ROOT / 'sdk/sysroot-overlay/include/ciuki')
        binary = OUT / 'preview'
        sources = ['tests/host/desktop/pwst_scandisk_test.c', 'apps/accessories/scandisk_view.c', 'apps/accessories/acc.c', *ui.TOOLKIT]
        self.execute(['clang', '-I' + str(include), *FLAGS[1:], '-Wno-macro-redefined',
                      *ui.ICONS.defines(), *[ROOT / p for p in sources], '-pthread', '-o', binary])
        self.assertIn('PASS ScanDisk Preview:', self.execute([binary]))

    def test_native_child_window_handshake(self):
        from tests.host.win32.test_kernel_core import last_enumerator
        desktop = load('stockapps_handshake_desktop', 'tests/host/desktop/test_desktop.py')
        assets = load('stockapps_handshake_assets', 'tests/host/desktop/icon_assets.py')
        sources = ['tests/host/win32/kernel_core_test.c', 'src/kernel/fs/path.c',
                   'tests/host/proc/signal_legacy.c', 'tests/host/proc/desktop_legacy.c',
                   'tests/host/win32/stockapps_native_desktop.c',
                   *['apps/desktop/' + n + '.c' for n in ('client', 'protocol', 'input', 'compositor', 'theme', 'image')]]
        binary = OUT / 'native-handshake'
        kernel = OUT / 'native-kernel.o'
        self.execute([*[f for f in FLAGS if not f.startswith('-Wl,')],
                      '-Wno-macro-redefined',
                      '-DW32_TEST_LAST_FILE=' + last_enumerator('src/kernel/include/ciuki/w32_core.h', 'w32_file_action'),
                      '-DW32_TEST_LAST_SYSTEM=' + last_enumerator('src/kernel/include/ciuki/w32_core.h', 'w32_system_action'),
                      '-c', ROOT / sources[0], '-o', kernel])
        self.execute([*FLAGS, '-Wno-macro-redefined', '-include', ROOT / 'tests/host/desktop/replay_base.h',
                      *assets.defines(), kernel,
                      *dict.fromkeys([*[ROOT / p for p in sources[1:]], *desktop.SHELL_SOURCES,
                                      *[ROOT / p for p in assets.SOURCES]]), '-pthread', '-o', binary])
        self.assertIn('PASS fx-u13stockapps actual native HELLO', self.execute([binary, '--stock-native-desktop']))

    def test_windows_regedit_broker(self):
        work = OUT / 'registry'
        work.mkdir(exist_ok=True)
        include = work / 'include'
        include.mkdir(exist_ok=True)
        if not (include / 'ciuki').exists():
            (include / 'ciuki').symlink_to(ROOT / 'sdk/sysroot-overlay/include/ciuki')
        sources = ['tests/host/win32/stockapps_registry_test.c', 'apps/regedit/cmdline.c', 'apps/regedit/windows.c',
                   'apps/registry/broker.c', 'apps/registry/checker.c', 'apps/sysrecovery/regcheck.c',
                   *['apps/w32srv/' + n + '.c' for n in ('registry', 'storage', 'defaults', 'directory')],
                   *['sdk/libreg/' + n + '.c' for n in ('registry', 'storage', 'transport')],
                   'sdk/win32/advapi32/registry.c', 'sdk/win32/advapi32/text.c', 'sdk/win32/services/bytes.c']
        binary = work / 'regedit'
        self.execute(['clang', '-I' + str(include), *FLAGS[1:], '-Wno-macro-redefined', '-Wno-misleading-indentation',
                      '-DCIUKI_REG_TRANSPORT_FAKE', '-DRC_REMOTE_TEST', '-I' + str(include),
                      *[ROOT / p for p in sources], '-pthread', '-o', binary])
        with tempfile.TemporaryDirectory(dir=work) as drive:
            self.assertIn('PASS Windows REGEDIT:', self.execute([binary, drive]))

    def test_pe_resources_imports_and_identity(self):
        for row in self.rows:
            raw = self.images[stockapps.fixture_name(row)].read_bytes()
            pe = census.inspect(raw)
            self.assertEqual(pe['format'], 'PE32')
            self.assertEqual(pe['machine'], 'i386')
            imports = {i['dll'].lower(): set(i['symbols']) for i in pe['imports']}
            # fx-win16beta round 3: SCANDSKW (mode 3) reads the fixed disks for /A and waits for ScanDisk's exit code.
            scandskw = {'GetLogicalDrives', 'GetDriveTypeA', 'WaitForSingleObject', 'GetExitCodeProcess'}
            self.assertEqual(imports, {'kernel32.dll': {'CloseHandle', 'CreateProcessA', 'ExitProcess',
                                                       'GetCommandLineA', 'GetLastError',
                                                       *(scandskw if stockapps.mode(row) == 3 else ())}})
            resources = pe['resources']
            self.assertEqual(sum(r['type'] == 3 for r in resources), 3)
            self.assertEqual(sum(r['type'] == 14 for r in resources), 1)
            self.assertEqual(stubs.image_version(raw), [1, 0, 0, 0])
            self.assertIn('CiukiOS'.encode('utf-16le'), raw)
            self.assertIn(Path(row['path']).name.encode('utf-16le'), raw)
        # Compile and inspect the lead's runtime probe without executing H1.
        probe = tapi32.build_program(OUT / 'h1-probe', 'stockapps-shell',
                                    [ROOT / 'tests/win32/fixtures/installers/stockapps.c'])
        self.assertEqual(census.inspect(probe.read_bytes())['machine'], 'i386')

    def test_imports_resolve_against_existing_builtins(self):
        candidates = [ROOT / 'build/apps/win32', Path('/home/peronslayer/Desktop/CiukiOS/build/apps/win32')]
        dlls = next((p for p in candidates if (p / 'kernel32.dll').is_file()), None)
        if dlls is None:
            self.skipTest('No built kernel32.dll available; lead must verify builtin import resolution')
        for image in self.images.values():
            tapi32.resolve(image, dlls)

    def test_registry_table_and_program_inventory(self):
        self.assertEqual(stockapps.REGISTRY.read_text(), stockapps.render_registry())
        self.assertEqual(len(self.rows), 26)
        self.assertEqual(len({r['path'].casefold() for r in self.rows}), 26)
        staged = (ROOT / 'scripts/build_image.py').read_text()
        icon_map = (ROOT / 'apps/libdeskui/icon_map.c').read_text()
        for row in self.rows:
            self.assertIn('"' + row['program'] + '"', staged)
            if not row['arguments']:
                self.assertIn('{"program:' + Path(row['program']).name + '", "' + row['icon'] + '"}', icon_map)
        absent = json.loads((ROOT / 'config/stockapps.json').read_text())['unavailable']
        self.assertEqual(set(absent), {'DRWATSON.EXE'})

    def test_app_paths_and_persisted_hives(self):
        sources = ['sdk/win32/shell/' + n + '.c' for n in ('execute', 'strings', 'folders', 'pidl')]
        sources += ['sdk/win32/advapi32/' + n + '.c' for n in ('registry', 'text')]
        sources += ['apps/w32srv/' + n + '.c' for n in ('registry', 'storage', 'defaults', 'directory', 'posix_io')]
        sources += ['sdk/win32/services/bytes.c', 'sdk/win32/kernel32/text.c',
                    'tests/host/win32/installers/host.c', 'tests/host/win32/stockapps_shell_test.c']
        binary = OUT / 'shell'
        self.execute([*FLAGS, '-Wno-unused-parameter', '-Wno-sign-compare',
                      *[ROOT / p for p in sources], '-o', binary])
        with tempfile.TemporaryDirectory(dir=OUT) as root:
            self.assertIn('PASS persisted hive', self.execute([binary, root]))

    def test_worms_read_me_icon_and_census(self):
        tool = load('stockapps_icon_tool', 'tests/host/desktop/file_icon_tool.py')
        fx = load('stockapps_icon_fixtures', 'tests/host/desktop/icon_fixtures.py')
        assets = load('stockapps_icon_assets', 'tests/host/desktop/icon_assets.py')
        desktop = load('stockapps_desktop', 'tests/host/desktop/test_desktop.py')
        binary = tool.build(OUT / 'icons')
        with tempfile.TemporaryDirectory(dir=OUT) as directory:
            root = Path(directory)
            (root / 'WINDOWS').mkdir()
            # Authored reproduction of the installer shortcut; no private bytes copied.
            link = fx.ciuki_link('Read Me', 'C:\\WINDOWS\\write.exe',
                                 arguments='"c:\\Team17\\Worms Armageddon\\readme.rtf"')
            (root / 'Read Me.lnk').write_bytes(link)
            env = {**os.environ, 'FILE_ICONS_ROOT': str(root)}
            before = tool.parse(self.execute([binary, 'resolve', '/Read Me.lnk', 0, 32], env=env))
            shutil.copyfile(self.images['stock-write.exe'], root / 'WINDOWS/WRITE.EXE')
            # Check every launcher's embedded pixels against its native icon.
            for row in self.rows:
                image = self.images[stockapps.fixture_name(row)]
                for size in (16, 32, 48):
                    result = tool.parse(self.execute([binary, 'extract', image, 0, size]))
                    self.assertEqual(result['status'], '0')
                    # Reference: the desktop's own deterministic icon pixels.
                    icons = getattr(self, '_icons', None)
                    if icons is None:
                        self._icons = icons = stockapps.icon_sources()
                    rgba = icons[row['icon']]['png'][size][2]
                    argb = [int.from_bytes(bytes((rgba[i+2], rgba[i+1], rgba[i], rgba[i+3])), 'little')
                            for i in range(0, len(rgba), 4)]
                    self.assertEqual(result['fnv'], f'{fx.fnv(argb):08x}', row['path'])
            for size in (16, 32, 48):
                result = tool.parse(self.execute([binary, 'resolve', '/Read Me.lnk', 0, size], env=env))
                target = tool.parse(self.execute([binary, 'extract', self.images['stock-write.exe'], 0, size]))
                self.assertEqual((result['own'], result['loaded']), ('1', '1'))
                self.assertEqual(result['fnv'], target['fnv'])
                if size == 32:
                    self.assertNotEqual(before.get('fnv'), result['fnv'])
            parsed = self.execute([binary, 'link', root / 'Read Me.lnk'])
            self.assertIn('target=C:\\WINDOWS\\write.exe', parsed)
            sources = [ROOT / 'apps/desktop' / (n + '.c') for n in ('client', 'protocol', 'input', 'compositor', 'theme', 'image')]
            sources += desktop.SHELL_SOURCES
            sources += [ROOT / p for p in assets.SOURCES]
            sources += [ROOT / 'tests/host/desktop/fake.c', ROOT / 'tests/host/desktop/stockapps_menu_test.c',
                        ROOT / 'apps/areatest/model.c']
            menu = OUT / 'menu'
            self.execute([*FLAGS, '-include', ROOT / 'tests/host/desktop/replay_base.h',
                          '-I' + str(ROOT / 'apps/desktop'), *assets.defines(),
                          *sources, '-lpthread', '-o', menu])
            self.assertIn('zero generic/missing', self.execute([menu, root, 'own']))
            (root / 'WINDOWS/WRITE.EXE').unlink()
            self.assertIn('generic as expected', self.execute([menu, root, 'generic']))

    def test_worms_rtf_open(self):
        wp = load('stockapps_wordpad', 'tests/host/desktop/test_wordpad.py')
        folder = OUT / 'wordpad'
        folder.mkdir(exist_ok=True)
        sources = [*wp.CORE, *wp.IMPORT, 'apps/wordpad/app.c', 'apps/wordpad/image.c',
                   'apps/libdeskui/metafile.c', 'apps/ciuknote/doc.c', *wp.TOOLKIT, *wp.CLIPBOARD,
                   'apps/libprint/print.c', 'apps/libprint/render.c', 'tests/host/desktop/wordpad_test.c',
                   'tests/host/win32/stockapps_spawn_stub.c']
        # Reuse the production WordPad host build; run_binary's mandatory
        # LeakSanitizer gate is left for the lead's full test_wordpad rerun.
        binary = wp.WordpadTests().compile(folder, 'wordpad', sources,
                   extra=['-DWP_UNDO_BYTES=(1u<<20)', '-include', str(ROOT / 'tests/host/desktop/replay_base.h'),
                          # replay_base.h selects the CiukiOS paths, print.c's spawn.h among them (fx-pointprint)
                          '-idirafter', str(ROOT / 'sdk/sysroot-overlay/include')])
        self.assertIn('PASS stockapps WordPad opens', self.execute([binary, '--stockapps-readme']))

    def test_image_and_update_allowlists(self):
        from scripts import build_image, make_update
        build_cd = load('stockapps_build_cd', 'scripts/build_cd.py')
        components = json.loads((ROOT / 'config/cd-components.json').read_text())
        self.assertEqual(set(build_image.SFC_INCLUDE), set(make_update.INCLUDE))
        for row in self.rows:
            path = row['path'].casefold()
            self.assertTrue(path.startswith(build_image.SFC_INCLUDE))
            self.assertTrue(path.startswith(make_update.UPDATE_INCLUDE))
            # Keep the existing kernel update_manifest.c predicate: files
            # under Program Files require restart; Windows EXEs are live candidates.
            self.assertEqual(make_update.restart_path(path), not path.startswith('/windows/'))
            for group in ('components', 'optional_components'):
                self.assertEqual(build_cd.assign(row['path'], components[group])['id'], 'windows')
        # Do not broaden update authorization to arbitrary user executables.
        self.assertFalse('/program files/accessories/personal.exe'.startswith(make_update.UPDATE_INCLUDE))
        for name in ('cdplayer.exe', 'dialer.exe', 'hh.exe', 'winhlp32.exe'):
            self.assertTrue(('/windows/' + name).startswith(make_update.INCLUDE))


@unittest.skipUnless(os.environ.get('CIUKI_STOCKAPPS_H1') == '1',
                     'H1 opt-in: lead runs CIUKI_STOCKAPPS_H1=1 outside the sandbox')
class StockAppsH1Tests(unittest.TestCase):
    """Real i386 PE/kernel32 launches; native children are the H1 stand-ins.

    This verifies the actual PE import/calling convention and launch handoff,
    not native UI rendering or RTF parsing (covered separately on the host).
    """
    @classmethod
    def setUpClass(cls):
        from scripts.win32 import installer_fixture
        from tests.host.win32.installers import host_services, test_flow_fixtures as flow
        cls.services, cls.flow = host_services, flow
        cls.rows = stockapps.programs()
        cls.images = {p.name: p for p in stockapps.build(OUT / 'pe')}
        cls.fixtures = OUT / 'h1-fixtures'
        installer_fixture.build(cls.fixtures)
        cls.library, _, _ = host_services.build_bridge(OUT / 'h1-services')
        cls.probe = tapi32.build_program(OUT / 'h1-probe', 'stockapps-shell',
                                        [ROOT / 'tests/win32/fixtures/installers/stockapps.c'])

    def run_h1(self, shell=False):
        program = self.flow.h1_program(self.fixtures, self)
        with tempfile.TemporaryDirectory(dir=OUT) as directory:
            service = self.services.Services(directory, self.library, program)
            try:
                for row in self.rows:
                    path = service.root / ('C' + row['path'])
                    path.parent.mkdir(parents=True, exist_ok=True)
                    shutil.copyfile(self.images[stockapps.fixture_name(row)], path)
                if shell:
                    target = service.root / 'C/System/Win32/Fixtures/stockapps-shell.exe'
                    shutil.copyfile(self.probe, target)
                    image = 'C:\\System\\Win32\\Fixtures\\stockapps-shell.exe'
                    child = service.start(image, '"' + image + '"')
                    code, output = child.finish(120)
                    self.assertEqual(code, 0, output[-8000:])
                    service.finish_descendants(120)
                    self.assertCountEqual(service.native_launches, [
                        ('/Programs/wordpad', '"/Programs/wordpad"'),
                        ('/Programs/paint', '"/Programs/paint"'),
                        ('/Programs/ciuknote', '"/Programs/ciuknote"'),
                        ('/Programs/wordpad', '"/Programs/wordpad" "c:\\Team17\\Worms Armageddon\\readme.rtf"')])
                else:
                    for row in self.rows:
                        image = stockapps.windows_path(row['path'])
                        mode = stockapps.mode(row)
                        cases = {
                            1: [('', ''), ('desk.cpl', ' --panel=display')],
                            2: [('', ''), ('/e,/select,C:\\WINDOWS\\CALC.EXE', ' --explore "--select=/WINDOWS/CALC.EXE"')],
                            3: [('', ''), ('D: /P', ' --preview "/mnt/d/"')],
                            4: [('', ' --disk-tool=defrag'), ('D:', ' --disk-tool=defrag:D')],
                            5: [('', ' --windows'), ('/s "C:\\A B\\install.reg"', ' --windows /s "C:\\A B\\install.reg"')],
                        }.get(mode)
                        if cases is None:
                            tails = ('', '"C:\\Team17\\Worms Armageddon\\readme.rtf"', '/p "C:\\A B\\readme.txt"')
                            cases = [(tail, (' ' + row['arguments'] if row['arguments'] else '') + (' ' + tail if tail else '')) for tail in tails]
                        for tail, suffix in cases:
                            before = len(service.native_launches)
                            child = service.start(image, '"' + image + '"' + (' ' + tail if tail else ''))
                            code, output = child.finish(120)
                            self.assertEqual(code, 0, output[-8000:])
                            expected = '"' + row['program'] + '"' + suffix
                            self.assertEqual(service.native_launches[before:], [(row['program'], expected)])
                    service.finish_descendants(120)
                self.assertFalse(service.failures, service.failures)
                service.assert_quiescent()
            finally:
                service.close()

    def test_all_launcher_pes(self):
        self.run_h1()

    def test_shellexecute_app_paths_and_worms_read_me(self):
        self.run_h1(shell=True)


if __name__ == '__main__':
    unittest.main()
