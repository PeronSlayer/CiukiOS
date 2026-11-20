"""fx-tapi: TAPI 2.1 (tapi32.dll), Unimodem modems, Dialing Properties,
Phone Dialer and the Control Panel Modems/Telephony applets.

Host tests: the telephony core against the simulated V.250 modem, the
production tapi32 sources over the host Win32 model with the authored TAPI
client fixture, the Phone Dialer model, and the PE builds (exports cover the
pinned Wine tapi32.spec; the programs bind tapi32 exports that exist)."""
# SPDX-License-Identifier: LGPL-2.1-or-later
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[4]
if str(ROOT) not in sys.path:
    sys.path.insert(0, str(ROOT))
HERE = ROOT / 'tests/host/win32/tapi'
CORE = sorted((ROOT / 'sdk/win32/tapi32').glob('core_*.c'))
SANITIZE = ['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-fsanitize=address,undefined',
            '-fno-sanitize-recover=all']
PE_FLAGS = ['--target=i686-pc-windows-msvc', '-march=pentiumpro', '-ffreestanding', '-fno-builtin', '-fno-stack-protector',
            '-fno-omit-frame-pointer', '-mno-sse', '-mno-sse2', '-mno-mmx', '-O1', '-Wall', '-Wextra', '-Werror']


def work():
    parent = ROOT / 'build/host/win32/tapi'
    parent.mkdir(parents=True, exist_ok=True)
    return tempfile.TemporaryDirectory(prefix='tapi-', dir=parent)


def run(binary, env, timeout=240):
    result = subprocess.run([str(binary)], capture_output=True, text=True, env=env, timeout=timeout)
    return result.returncode, result.stdout + result.stderr


class TelephonyTests(unittest.TestCase):
    def build(self, temp, name, sources, extra=()):
        binary = Path(temp) / name
        subprocess.run([*SANITIZE, *extra, *map(str, sources), '-lpthread', '-o', str(binary)], check=True)
        return binary

    def env(self, temp):
        return dict(os.environ, TMPDIR=str(temp), ASAN_OPTIONS='detect_leaks=1', TAPI_TEST_DIR=str(temp))

    def test_core_against_modem_fixture(self):
        with work() as temp:
            binary = self.build(temp, 'core', [*CORE, HERE / 'core_test.c', HERE / 'memreg.c', HERE / 'modem_fixture.c'])
            code, out = run(binary, self.env(temp))
            self.assertEqual(code, 0, out)
            for line in ('PASS store', 'PASS translate', 'PASS canonical', 'PASS modems', 'PASS conversation', 'PASS telephony core'):
                self.assertIn(line, out)
            print(out, end='')

    def test_tapi32_with_client_fixture(self):
        sources = [*sorted((ROOT / 'sdk/win32/tapi32').glob('*.c')), ROOT / 'sdk/win32/services/bytes.c',
                   ROOT / 'src/probes/win32_tapi/client.c', HERE / 'tapi32_test.c', HERE / 'win32_fake.c',
                   HERE / 'memreg.c', HERE / 'modem_fixture.c']
        flags = ['-DW32_HOST_MODEL', '-I' + str(ROOT / 'sdk/win32/include'), '-I' + str(ROOT / 'src/kernel/include'),
                 '-I' + str(ROOT / 'sdk/win32/tapi32')]
        with work() as temp:
            binary = self.build(temp, 'tapi32', sources, flags)
            code, out = run(binary, self.env(temp))
            self.assertEqual(code, 0, out)
            for line in ('PASS tapi client', 'PASS client fixture', 'PASS hidden window', 'PASS failures', 'PASS inbound',
                         'PASS caps and DEVCFG', 'PASS translation API', 'PASS assisted telephony', 'PASS tapi32'):
                self.assertIn(line, out)
            print('\n'.join(l for l in out.splitlines() if l.startswith('PASS')))

    def test_dialer_model(self):
        with work() as temp:
            binary = self.build(temp, 'dialer', [ROOT / 'apps/accessories/dialer_model.c', *CORE, HERE / 'dialer_model_test.c'])
            code, out = run(binary, self.env(temp))
            self.assertEqual(code, 0, out)
            self.assertIn('PASS Phone Dialer model', out)
            print(out, end='')

    def test_pe_exports_and_program_bindings(self):
        """tapi32.dll exports every entry of Wine's pinned tapi32.spec (the
        TAPI 2.1 export set) plus internalConfig; DIALER.EXE, telephon.exe
        and TAPICLIENT.EXE bind only tapi32 exports that exist. The other
        DLLs' bindings are checked by the builtin import closure
        (tests/host/win32/test_kernel_loader.py)."""
        from scripts.win32 import census, tapi32
        with work() as temp:
            record = tapi32.build(temp, 0x7f000000, PE_FLAGS)
            image = (Path(temp) / 'tapi32.dll').read_bytes()
            exports = {n for e in census.inspect(image)['exports'] for n in e['names']}
            spec = ROOT / 'tests/host/win32/wine_specs/dlls/tapi32/tapi32.spec'
            names = [l.split()[2].split('(')[0] for l in spec.read_text().splitlines()
                     if l.strip() and not l.startswith('#') and len(l.split()) > 2]
            self.assertGreater(len(names), 150)
            self.assertEqual([n for n in names if n not in exports], [])
            self.assertIn('internalConfig', exports)
            self.assertEqual(record['version'], [4, 10, 0, 2222])  # fx-inst-sysfacts: Windows 98 SE
            imported = {row['dll'].lower() for row in census.inspect(image)['imports']}
            self.assertLessEqual(imported, {'kernel32.dll', 'user32.dll', 'advapi32.dll', 'comctl32.dll'})
            for program in tapi32.build_programs(temp):
                rows = census.inspect(program.read_bytes())['imports']
                tapi = [s for r in rows if r['dll'].lower() == 'tapi32.dll' for s in r['symbols']]
                self.assertTrue(tapi, program.name)
                self.assertEqual([s for s in tapi if s not in exports], [], program.name)
                # fx-aboutui: Phone Dialer's About is shell32's ShellAboutA.
                self.assertLessEqual({r['dll'].lower() for r in rows},
                                     {'kernel32.dll', 'user32.dll', 'advapi32.dll', 'comctl32.dll', 'tapi32.dll', 'shell32.dll'}, program.name)
                if program.name == 'dialer.exe':
                    self.assertIn('ShellAboutA', [s for r in rows if r['dll'].lower() == 'shell32.dll' for s in r['symbols']])

    def test_shipping_and_control_panel_wiring(self):
        builtins = (ROOT / 'scripts/win32/builtins.py').read_text()
        self.assertIn('telephony.build(out,tapi_base,flags)', builtins)
        self.assertIn('telephony.build_programs(fixture_source,out)', builtins)
        image = (ROOT / 'scripts' / ('build_' + 'image.py')).read_text()
        self.assertIn('sources["/WINDOWS/DIALER.EXE"]', image)
        self.assertIn('sources["/System/Win32/telephon.exe"]', image)
        catalog = (ROOT / 'apps/desktop/settings_catalog.h').read_text()
        self.assertRegex(catalog, r'\{CP_MODEMS, CP_CAT_CONNECTIONS, "modems", "Modems", "[a-z-]+"\}')
        self.assertRegex(catalog, r'\{CP_TELEPHONY, CP_CAT_CONNECTIONS, "telephony", "Telephony", "[a-z-]+"\}')
        main = (ROOT / 'apps/control/main.c').read_text()
        self.assertIn('ciuki_spawn("/System/Win32/telephon.exe"', main)
        # fx-areafix1: argv[1] is the whole Win32 command line (personality.c); the bare
        # word "modems" was skipped as the program name and Modems opened Dialing Properties.
        self.assertIn('"C:\\\\System\\\\Win32\\\\telephon.exe modems"', main)
        self.assertIn('"C:\\\\System\\\\Win32\\\\telephon.exe telephony"', main)
        self.assertNotIn('modems ? "modems" : "telephony"', main)
        shell = (ROOT / 'apps/desktop/shell.c').read_text()
        # fx-l10n (6eae8dff6) marks Start menu labels for translation; the
        # launcher name, icon, folder and path stay as Windows 98 has them.
        # fx-iconaudit: its own composite icon; the sixth field is its seeded Start Menu folder.
        self.assertIn('{"dialer", N_("Phone Dialer"), "tango-phone-dialer", "communications", "C:\\\\WINDOWS\\\\DIALER.EXE", "Accessories/Communications"}', shell)
        it = (ROOT / 'apps/desktop/po/it.po').read_text()
        self.assertRegex(it, r'msgid "Phone Dialer"\nmsgstr "[^"]+"')
        self.assertIn('SH_MENU_COMMUNICATIONS', shell)
        notice = (ROOT / 'sdk/win32/NOTICE.md').read_text()
        self.assertIn('include/tapi.h', notice)
        # review fix 1: every staged TAPI payload belongs to a CD licence
        # component (build_cd.py aborts otherwise) and to the removable
        # "windows" Setup component, whose cleanup drops its shortcuts
        import importlib.util, json
        spec = importlib.util.spec_from_file_location('fx_tapi_build_cd', ROOT / 'scripts/build_cd.py')
        build_cd = importlib.util.module_from_spec(spec); spec.loader.exec_module(build_cd)
        config = json.loads((ROOT / 'config/cd-components.json').read_text())
        for path in ('/WINDOWS/DIALER.EXE', '/System/Win32/telephon.exe', '/System/Win32/tapi32.dll'):
            self.assertEqual(build_cd.assign(path, config['components'])['id'], 'windows', path)
            self.assertEqual(build_cd.assign(path, config['optional_components'])['id'], 'windows', path)
        self.assertIn('strcasecmp(path,"/WINDOWS/DIALER.EXE")', (ROOT / 'apps/control/setup_io.inc').read_text())
        # review fix 3: the Calling Card dialog never shows the number in clear
        self.assertRegex((ROOT / 'sdk/win32/tapi32/ui.c').read_text(), r'item\(&t, C_PIN, EDIT, [^;]*ES_PASSWORD')
        # tapi32 is appended after every builtin whose hash is pinned
        order = [m.start() for m in re.finditer(r"glu32\.build\(|telephony\.build\(out", builtins)]
        self.assertEqual(len(order), 2)
        self.assertLess(order[0], order[1])


if __name__ == '__main__':
    unittest.main()
