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
# fx-bc-w32q (lead decision 2026-11-11): the comctl32 v6 loader in Wine's
# dlls/comctl32/tests/v6util.h needs side-by-side activation contexts
# (CreateActCtxA, ActivateActCtx, FindActCtxSectionStringA), a Windows XP API
# that Windows 98 does not have (Microsoft "CreateActCtxA": minimum client
# Windows XP). Exactly these four assertions of load_v6_module are not
# applicable to the Windows 98 personality; every other failure counts. A unit
# reports at most one of each.
NOT_APPLICABLE = (
    re.compile(r'^v6util\.h:105: Test failed: Expected context handle\r?$', re.M),
    re.compile(r'^v6util\.h:110: Test failed: Failed to activate context, error 120\.\r?$', re.M),
    re.compile(r'^v6util\.h:114: Test failed: A problem during context activation occurred\.\r?$', re.M),
    re.compile(r'^v6util\.h:121: Test failed: failed to find comctl32\.dll in active context, 120\r?$', re.M),
)
NOT_APPLICABLE_REASON = ('comctl32 v6 activation contexts (CreateActCtx) are a Windows XP API; '
                         'Windows 98 has none')


def not_applicable(output):
    """The count of the recorded Windows XP-only assertions in a unit's output."""
    counts = [len(pattern.findall(output)) for pattern in NOT_APPLICABLE]
    if any(n > 1 for n in counts):
        raise AssertionError('activation-context assertion repeated: ' + repr(counts))
    return sum(counts)


# fx-bc-w32q round 5 (lead decision 2026-11-11): the status-bar hit tests of
# Wine's dlls/comctl32/tests/status.c test_notify (pinned Wine 10.0, lines
# 651-672 "not maximized and right-to-left" and 706-727 "maximized with
# right-to-left") set WS_EX_LAYOUTRTL and expect mirrored client coordinates.
# Mirrored layout (WS_EX_LAYOUTRTL, SetLayout) came with Windows 2000 and the
# Windows 98 Arabic/Hebrew editions (Microsoft Learn, "Window Features":
# "WS_EX_LAYOUTRTL ... Windows 2000"; SetLayout: minimum client Windows
# 2000); the Windows 98 personality has none. Only the expect() assertions on
# those lines, each at most once; any other status failure counts.
RTL_LINES = frozenset((660, 662, 664, 666, 668, 670, 672, 715, 717, 719, 721, 723, 725, 727))
RTL_ASSERTION = re.compile(r'^status\.c:(\d+): Test failed: Expected \d+, got \d+\r?$', re.M)
RTL_REASON = ('mirrored right-to-left layout (WS_EX_LAYOUTRTL) is Windows 2000 and the Windows 98 '
              'Middle East editions; the Windows 98 personality has none')


# fx-bc-w32q round 5: the units run with WINETEST_PLATFORM=wine, so a
# todo_wine assertion is expected to fail (a known defect of Wine's own
# implementation) and its success counts as a failure ("Test succeeded inside
# todo block"). Where CiukiOS's USER/GDI give the Windows-recorded answer the
# Wine DLL above them did not get on Wine, the success is the Windows
# behaviour. Exactly these pinned Wine 10.0 assertions, each at most once:
# propsheet.c 1296 (IsThemeDialogTextureEnabled FALSE without comctl32 v6, as
# Windows 98), editor.c 9228 (CreateWindow of the RichEdit50 classes fails
# with ERROR_CANNOT_FIND_WND_CLASS, as on Windows without msftedit),
# txtsrv.c 846 (TxGetNaturalSize width as Windows).
TODO_SUCCEEDED = {
    'propsheet': re.compile(r'^propsheet\.c:1296: Test succeeded inside todo block: '
                            r'Wrong theme dialog texture status\.\r?$', re.M),
    'editor': re.compile(r'^editor\.c:9228: Test succeeded inside todo block: got 1407\r?$', re.M),
    'txtsrv': re.compile(r'^txtsrv\.c:846: Test succeeded inside todo block: got wrong width: '
                         r'(\d+), expected: \1 \{\+1\}\.\r?$', re.M),
}
TODO_SUCCEEDED_REASON = ('a todo_wine assertion that succeeds: CiukiOS USER/GDI give the '
                         'Windows-recorded answer')


def todo_succeeded(unit, output):
    """The count of the recorded todo_wine assertions that succeeded."""
    pattern = TODO_SUCCEEDED.get(unit)
    n = len(pattern.findall(output)) if pattern else 0
    if n > 1:
        raise AssertionError('todo assertion repeated: ' + unit)
    return n


def not_applicable_rtl(unit, output):
    """The count of the recorded right-to-left status-bar assertions."""
    if unit != 'status':
        return 0
    lines = [int(n) for n in RTL_ASSERTION.findall(output) if int(n) in RTL_LINES]
    if len(lines) != len(set(lines)):
        raise AssertionError('right-to-left assertion repeated: ' + repr(lines))
    return len(lines)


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

    def test_only_the_recorded_activation_context_assertions_are_excused(self):
        text = ('v6util.h:105: Test failed: Expected context handle\n'
                'v6util.h:110: Test failed: Failed to activate context, error 120.\n'
                'v6util.h:114: Test failed: A problem during context activation occurred.\n'
                'v6util.h:121: Test failed: failed to find comctl32.dll in active context, 120\n')
        self.assertEqual(not_applicable(text), 4)
        self.assertEqual(not_applicable(text + 'button.c:12: Test failed: Expected context handle\n'), 4)
        self.assertEqual(not_applicable('v6util.h:110: Test failed: Failed to activate context, error 5.\n'), 0)
        with self.assertRaises(AssertionError):
            not_applicable(text + text)

    def test_only_the_recorded_right_to_left_status_assertions_are_excused(self):
        text = ('status.c:662: Test failed: Expected 1, got 16\n'
                'status.c:715: Test failed: Expected 1, got 0\n'
                'status.c:727: Test failed: Expected 1, got 0\n')
        self.assertEqual(not_applicable_rtl('status', text), 3)
        self.assertEqual(not_applicable_rtl('tab', text), 0)
        # Left-to-right hit tests (692-704) and other lines still count.
        self.assertEqual(not_applicable_rtl('status', 'status.c:692: Test failed: Expected 1, got 0\n'), 0)
        self.assertEqual(not_applicable_rtl('status', 'status.c:662: Test failed: wrong part\n'), 0)
        with self.assertRaises(AssertionError):
            not_applicable_rtl('status', text + text)

    def test_only_the_recorded_todo_successes_are_excused(self):
        self.assertEqual(todo_succeeded('editor', 'editor.c:9228: Test succeeded inside todo block: got 1407\n'), 1)
        self.assertEqual(todo_succeeded('txtsrv', 'txtsrv.c:846: Test succeeded inside todo block: '
                                                  'got wrong width: 69, expected: 69 {+1}.\n'), 1)
        self.assertEqual(todo_succeeded('txtsrv', 'txtsrv.c:846: Test succeeded inside todo block: '
                                                  'got wrong width: 69, expected: 70 {+1}.\n'), 0)
        self.assertEqual(todo_succeeded('editor', 'editor.c:9229: Test succeeded inside todo block: got 1407\n'), 0)
        self.assertEqual(todo_succeeded('tab', 'editor.c:9228: Test succeeded inside todo block: got 1407\n'), 0)
        with self.assertRaises(AssertionError):
            todo_succeeded('propsheet', 2 * 'propsheet.c:1296: Test succeeded inside todo block: '
                                            'Wrong theme dialog texture status.\n')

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
                    v6 = not_applicable(output) if module == 'comctl32' else 0
                    rtl = not_applicable_rtl(unit, output) if module == 'comctl32' else 0
                    todo = todo_succeeded(unit, output)
                    excused = v6 + rtl + todo
                    reasons = [r for n, r in ((v6, NOT_APPLICABLE_REASON), (rtl, RTL_REASON),
                                              (todo, TODO_SUCCEEDED_REASON)) if n]
                    results.append({'module': module, 'unit': name, 'program_sha256': info['sha256'],
                                    'executed': int(executed), 'todo': int(todo), 'flaky': int(flaky),
                                    'failures': int(failures), 'skipped': int(skipped), 'exit': code,
                                    'not_applicable': excused,
                                    'not_applicable_reason': '; '.join(reasons) or None})
                    self.assertEqual(name, unit)
                    self.assertGreater(int(executed), 0)
                    # The exit code is the failure count (Wine test.h); only the
                    # recorded XP-only assertions are excused.
                    self.assertEqual(int(failures) - excused, 0, output[-6000:])
                    self.assertEqual(code, excused, output[-6000:])
                    self.assertNotIn('unhandled exception', output)
        (fd.OUT / 'fx-bc-controls.json').write_text(json.dumps(results, indent=2) + '\n')
        self.assertEqual(len(results), sum(map(len, UNITS.values())))


if __name__ == '__main__':
    unittest.main()
