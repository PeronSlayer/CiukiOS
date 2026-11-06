"""fx-bc w32a: strict upstream common-control/dialog/rich-edit gates.

Production PE DLLs, H1 services and real USER/GDI. A missing binary or a
host-denied i386 preflight is explicitly unavailable, never a passing unit.
SPDX-License-Identifier: LGPL-2.1-or-later
"""
import json
from pathlib import Path
import re
import shutil
import struct
import subprocess
import unittest

from scripts.win32 import wine_upper as wu
from tests.host.win32.wine import test_filedlg as fd

UNITS = {
    'comctl32': ('animate', 'button', 'combo', 'datetime', 'edit', 'header',
                 'imagelist', 'ipaddress', 'listbox', 'listview', 'misc', 'monthcal',
                 'pager', 'progress', 'propsheet', 'rebar', 'static', 'status',
                 'tab', 'toolbar', 'tooltips', 'trackbar', 'treeview', 'updown'),
    'comdlg32': ('finddlg', 'fontdlg', 'printdlg', 'filedlg'),
    'riched20': ('editor', 'richole', 'txtsrv'),
}
SUMMARY = re.compile(r'^\S+:(\w+): (\d+) tests executed \((\d+) marked as todo, (\d+) as flaky, '
                     r'(\d+) failures?\), (\d+) skipped\.', re.M)


def install_printer(root):
    """Fixed little-endian cp_config, independent of the producer's packer."""
    name = b'PostScript\0'.ljust(64, b'\0')
    port = b'/WINDOWS/TEMP/ui-test.prn\0'.ljust(256, b'\0')
    page = struct.pack('<10I', 612, 792, 0, 36, 36, 36, 36, 1, 0, 0)
    printer = struct.pack('<3I', 1, 1, 0) + name + port + page
    config = struct.pack('<3I', 0x31435043, 1, 0) + printer + bytes(7 * len(printer))
    spool = Path(root) / 'C/WINDOWS/SPOOL'
    spool.mkdir(parents=True, exist_ok=True)
    (spool / 'printers').write_bytes(config)


class CommonUIConformance(unittest.TestCase):
    def test_native_ui_exports_and_private_document_namespace(self):
        core = wu.CORE_DIR
        dll = core / 'user32.dll'
        if not dll.is_file():
            self.skipTest('core PE outputs absent: scripts/win32/builtins.py')
        exports = {n for e in wu.census.PE(dll.read_bytes()).exports() for n in e['names']}
        self.assertTrue({'CiukiRichEditRegister', 'CreatePropertySheetPageA',
                         'CreatePropertySheetPageW', 'DestroyPropertySheetPage',
                         'PropertySheetA', 'PropertySheetW'} <= exports)
        names = set()
        for path in sorted((core / 'user32-objects').glob('*.obj')):
            if path.stem.split('-', 1)[-1] not in ('rich', 'rtf'):
                continue
            result = subprocess.run(['llvm-nm', '--defined-only', '--extern-only', '-j', str(path)],
                                    capture_output=True, text=True, check=True)
            names.update(result.stdout.split())
        self.assertIn('_u32_wp_rtf_read', names)
        self.assertIn('_u32_wp_rtf_write', names)
        self.assertIn('_u32_wp_free', names)
        self.assertFalse(any(n.startswith('_wp_') for n in names), sorted(names))
        independent = wu.ROOT / 'build/host/win32/dialogs'
        app_names = set()
        for stem in ('rich', 'rtf'):
            path = independent / ('independent-' + stem + '.o')
            if not path.is_file():
                self.skipTest('independent document objects absent: dialogs host suite')
            result = subprocess.run(['llvm-nm', '--defined-only', '--extern-only', '-j', str(path)],
                                    capture_output=True, text=True, check=True)
            app_names.update('_' + n for n in result.stdout.split())
        self.assertIn('_wp_rtf_read', app_names)
        self.assertFalse(names & app_names, sorted(names & app_names))

    def test_core_printer_exports_and_forwarders(self):
        core=wu.CORE_DIR
        if not (core/'gdi32.dll').is_file() or not (core/'winspool.drv').is_file():
            self.skipTest('core PE outputs absent: scripts/win32/builtins.py')
        names=('GetPrinterDriverA','GetPrinterDriverW','DocumentPropertiesA',
               'DocumentPropertiesW','DeviceCapabilitiesA','DeviceCapabilitiesW')
        gdi={n for e in wu.census.PE((core/'gdi32.dll').read_bytes()).exports() for n in e['names']}
        spool={n:e['forwarder'] for e in wu.census.PE((core/'winspool.drv').read_bytes()).exports() for n in e['names']}
        for name in names:
            self.assertIn(name,gdi)
            self.assertEqual(spool.get(name),'gdi32.'+name)
        audit=json.loads((core/'gdi32-audit.json').read_text())
        self.assertEqual(audit['sha256'],wu.sha(core/'gdi32.dll'))
        self.assertEqual(audit['fpu_simd_instructions'],[])

    def test_implemented_printer_binding_supersedes_historical_w21_label(self):
        name='GetPrinterDriverA'
        entry=dict(action='core-w21-stub',importer='comdlg32.dll',kind='import',
                   linked='winspool.drv',symbol=name,owner='winspool.drv',
                   provider='winspool.drv',retarget=None)
        rows={'comdlg32.dll':{'imports':[{'dll':'winspool.drv','required':[name],
              'resolutions':{name:{'error':None,'chain':['winspool.drv!'+name,'gdi32.dll!'+name]}}}]}}
        self.assertEqual(wu.closure(entry,rows,[]),'closed: implemented core export -> gdi32.dll!'+name)
        self.assertIn('core typed W21 failure',wu.closure(entry,rows,[entry]))

    def test_selected_units_cover_every_requested_control(self):
        for module, units in UNITS.items():
            self.assertTrue(set(units) <= set(wu.CONFORMANCE[module]), module)

    def test_production_pe_units_have_no_unexpected_failures(self):
        fd.OUT.mkdir(parents=True, exist_ok=True)
        path = wu.CACHE / 'tests-pe/programs.json'
        if not path.is_file():
            self.skipTest('upstream PE units absent: wine_upper.py conformance-build build/win32/upper')
        programs = json.loads(path.read_text())
        folder = fd.scratch(self)
        service = fd.services(self, folder / 'root')
        install_printer(service.root if hasattr(service, 'root') else folder / 'root')
        service.environment = ('TEMP=C:\\WINDOWS\\TEMP\0TMP=C:\\WINDOWS\\TEMP\0WINDIR=C:\\WINDOWS\0'
                               'PATH=C:\\WINDOWS;C:\\WINDOWS\\SYSTEM\0WINETEST_PLATFORM=wine\0\0').encode()
        results = []
        for module, units in UNITS.items():
            info = programs[module]
            source = path.parent / info['program']
            self.assertEqual(wu.sha(source), info['sha256'])
            self.assertTrue(set(units) <= set(info['units']))
            shutil.copyfile(source, folder / 'root/C/TEST' / source.name)
            image = 'C:\\TEST\\' + source.name
            for unit in units:
                with self.subTest(module=module, unit=unit):
                    code, output = fd.run(service, image, '"' + image + '" ' + unit, 300)
                    (fd.OUT / ('fx-bc-' + module + '-' + unit + '.log')).write_text(output)
                    summary = SUMMARY.search(output)
                    self.assertIsNotNone(summary, output[-6000:])
                    name, executed, todo, flaky, failures, skipped = summary.groups()
                    results.append({'module': module, 'unit': name, 'program_sha256': info['sha256'],
                                    'executed': int(executed), 'todo': int(todo), 'flaky': int(flaky),
                                    'failures': int(failures), 'skipped': int(skipped), 'exit': code})
                    self.assertEqual(name, unit)
                    self.assertGreater(int(executed), 0)
                    self.assertEqual(int(failures), 0, output[-6000:])
                    self.assertEqual(code, 0, output[-6000:])
                    self.assertNotIn('unhandled exception', output)
        (fd.OUT / 'fx-bc-controls.json').write_text(json.dumps(results, indent=2) + '\n')
        self.assertEqual(len(results), sum(map(len, UNITS.values())))


if __name__ == '__main__':
    unittest.main()
