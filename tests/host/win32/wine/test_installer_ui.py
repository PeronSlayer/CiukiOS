"""Specification-based Windows 98 UI fixture; no original media required.

Compilation/import closure is separate from runtime evidence. H1 uses the
production DLLs; a demonstrated sandbox preflight denial remains a skip.
"""
# SPDX-License-Identifier: LGPL-2.1-or-later
import json
from pathlib import Path
import re
import shutil
import subprocess
import tarfile
import unittest

from scripts.win32 import census, upper_dlls, wine_upper as wu
from tests.host.win32.wine import test_filedlg as fd

OUT = wu.ROOT / 'build/host/win32/installer-ui'
SOURCE = wu.ROOT / 'tests/win32/fixtures/ui_contract.c'
CASES = ('common-controls', 'common-dialogs', 'rich-edit-wizard', 'folder-browse')
IMPORTS = {
    'comctl32': ('InitCommonControlsEx', 'ImageList_Create', 'ImageList_SetImageCount',
                'ImageList_GetImageCount', 'ImageList_Destroy', 'ImageList_ReplaceIcon',
                'ImageList_GetImageInfo', 'CreatePropertySheetPageA',
                'PropertySheetA'),
    'comdlg32': ('PrintDlgA', 'PrintDlgW', 'PageSetupDlgA', 'ChooseFontA', 'ChooseColorA',
                'FindTextA', 'ReplaceTextA', 'CommDlgExtendedError'),
    'gdi32': ('DeleteDC',),
    'shell32': ('SHBrowseForFolderA', 'SHBrowseForFolderW', 'SHGetPathFromIDListA'),
    'ole32': ('CoInitialize', 'CoUninitialize', 'CoTaskMemFree'),
    'user32': ('DefWindowProcA', 'CreateWindowExA', 'RegisterClassA', 'SendMessageA', 'SendMessageW', 'PostMessageW',
               'DestroyWindow', 'SetWindowTextA', 'GetWindowTextA', 'SetScrollInfo',
               'GetScrollInfo', 'SetParent', 'PostMessageA', 'IsWindowEnabled',
               'RegisterWindowMessageA', 'GetParent', 'SetWindowLongA', 'GetWindowLongA',
               'IsDlgButtonChecked', 'GetDlgItem', 'SendDlgItemMessageA', 'PeekMessageA',
               'IsDialogMessageA', 'TranslateMessage', 'DispatchMessageA', 'CreateIcon',
               'DestroyIcon', 'OpenClipboard', 'EmptyClipboard', 'SetClipboardData', 'GetClipboardData',
               'CloseClipboard'),
    'kernel32': ('GetLastError', 'GetModuleHandleA', 'WriteFile', 'GetStdHandle',
                 'GlobalLock', 'GlobalUnlock', 'GlobalSize', 'GlobalFree',
                 'LoadLibraryA', 'FreeLibrary', 'ExitProcess', 'GlobalAlloc',
                 'GetCommandLineA', 'CreateProcessA', 'WaitForSingleObject', 'GetExitCodeProcess',
                 'CloseHandle'),
}


def headers():
    """Only headers/notices, from the already pinned release. No C inclusion,
    source-tree extraction, host Wine runtime, or network dependency."""
    pin = json.loads((wu.ROOT / 'config/wine-pin.json').read_text())
    archive = wu.ARCHIVE
    if wu.sha(archive) != pin['archive_sha256']:
        raise ValueError('Wine SDK archive differs from the pin')
    folder = OUT / 'wine-sdk'
    folder.mkdir(parents=True, exist_ok=True)
    # Do not trust an installed system Wine SDK or an unverified cached copy.
    with tarfile.open(archive) as package:
        for member in package:
            relative = Path(member.name).relative_to('wine-10.0')
            if '..' in relative.parts:
                raise ValueError('invalid SDK member')
            if not member.isfile():
                continue
            if not (str(relative) in ('LICENSE', 'COPYING.LIB', 'AUTHORS') or
                    (relative.parts[0] == 'include' and relative.suffix in ('.h', '.rh'))):
                continue
            destination = folder / relative
            destination.parent.mkdir(parents=True, exist_ok=True)
            raw = package.extractfile(member).read()
            if not destination.is_file() or destination.read_bytes() != raw:
                destination.write_bytes(raw)
    return folder / 'include'


def program():
    OUT.mkdir(parents=True, exist_ok=True)
    include = headers()
    obj = OUT / 'ui-contract.obj'
    subprocess.run(['clang', '--target=i686-windows-gnu', '-march=pentiumpro', '-O1',
                    '-mno-sse', '-mno-sse2', '-mno-mmx', '-mno-80387', '-ffreestanding',
                    '-fno-builtin', '-fno-stack-protector', '-fno-vectorize', '-fno-slp-vectorize',
                    '-Wall', '-Wextra', '-Werror', '-Wno-pragma-pack',
                    '-D__WINESRC__', '-D__WINE_PE_BUILD',
                    '-DDECLSPEC_IMPORT=', '-D_ACRTIMP=', '-D_CRTIMP=',
                    '-I' + str(include), '-isystem', str(include / 'msvcrt'),
                    '-c', str(SOURCE), '-o', str(obj)], check=True)
    undefined = subprocess.run(['llvm-nm', '-u', str(obj)], capture_output=True, text=True,
                               check=True).stdout
    owners = {name: dll for dll, names in IMPORTS.items() for name in names}
    by_dll = {}
    for symbol in re.findall(r'\bU (\S+)', undefined):
        match = re.fullmatch(r'_([A-Za-z]\w*)@(\d+)', symbol)
        if not match or match[1] not in owners:
            raise ValueError('unowned fixture import: ' + symbol)
        by_dll.setdefault(owners[match[1]], []).append(match[1] + '@' + match[2])
    libraries = []
    for dll, names in sorted(by_dll.items()):
        definition = OUT / (dll + '.def')
        definition.write_text('LIBRARY ' + dll + '.dll\nEXPORTS\n' +
                              ''.join(' ' + n + '\n' for n in sorted(names)))
        library = OUT / (dll + '.lib')
        subprocess.run(['llvm-dlltool', '-m', 'i386', '-k', '-d', str(definition),
                        '-l', str(library)], check=True)
        libraries.append(str(library))
    image = OUT / 'ui-contract.exe'
    subprocess.run(['lld-link', '/machine:x86', '/entry:entry@0', '/nodefaultlib', '/safeseh:no',
                    '/timestamp:0', '/incremental:no', '/base:0x00400000',
                    '/subsystem:windows,4.0', '/osversion:4.0', '/out:' + str(image),
                    str(obj), *libraries], check=True)
    (OUT / 'build.json').write_text(json.dumps({
        'source_sha256': wu.sha(SOURCE), 'wine_archive_sha256': wu.sha(wu.ARCHIVE),
        'program_sha256': wu.sha(image), 'cases': CASES,
        'evidence': 'i686 compile and independent Win98 record assertions; execution separate',
    }, indent=2) + '\n')
    return image


class InstallerUIContracts(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.image = program()

    def test_i686_fixture_imports_resolve_to_production_providers(self):
        if not wu.CORE_DIR.is_dir() or not (wu.CACHE / 'pe').is_dir():
            # Missing build products, not a resolution failure: make CAP= apps
            # (build/apps/win32) and make CAP= upper (build/win32/upper/pe).
            self.skipTest('production providers unavailable: ' + str(wu.CORE_DIR) + ', ' + str(wu.CACHE / 'pe'))
        pe = census.PE(self.image.read_bytes())
        self.assertEqual(pe.u16(pe.u32(60) + 4), 0x14c)
        images = {}
        for directory in (wu.CORE_DIR, wu.CACHE / 'pe'):
            images.update(upper_dlls.read_images(directory))
        index = {name: upper_dlls.export_index(info) for name, (_, info) in images.items()}
        imports = {}
        for row in pe.imports():
            imports[row['dll']] = row['symbols']
            for symbol in row['symbols']:
                resolution = upper_dlls.resolve(index, row['dll'], symbol)
                self.assertIsNone(resolution['error'], resolution)
        self.assertEqual(set(imports), {dll + '.dll' for dll in IMPORTS})
        self.assertTrue(set(IMPORTS['comdlg32']) <= set(imports['comdlg32.dll']))
        # Real DLL implementations are imported; no successful test stubs.
        self.assertIn('PropertySheetA', imports['comctl32.dll'])
        self.assertIn('LoadLibraryA', imports['kernel32.dll'])
        (OUT / 'imports.json').write_text(json.dumps(imports, indent=2) + '\n')

    def test_installer_common_controls_dialogs_rich_edit_on_h1(self):
        fd.OUT.mkdir(parents=True, exist_ok=True)
        folder = fd.scratch(self)
        root = folder / 'root'
        service = fd.services(self, root)
        from tests.host.win32.wine.test_w32a_controls import install_printer
        install_printer(root)
        shutil.copyfile(self.image, root / 'C/TEST/ui-contract.exe')
        code, output = fd.run(service, 'C:\\TEST\\ui-contract.exe',
                              '"C:\\TEST\\ui-contract.exe"', 300)
        (OUT / 'runtime.log').write_text(output)
        rows = re.findall(r'^UIFIX case=(\S+) result=(PASS|FAIL)\r?$', output, re.M)
        self.assertEqual(dict(rows), {case: 'PASS' for case in CASES}, output[-6000:])
        self.assertEqual(len(rows), len(CASES))
        self.assertRegex(output, r'UIFIX done checks=[1-9]\d* errors=0')
        self.assertEqual(code, 0, output[-6000:])
        self.assertNotIn('unhandled exception', output)


if __name__ == '__main__':
    unittest.main()
