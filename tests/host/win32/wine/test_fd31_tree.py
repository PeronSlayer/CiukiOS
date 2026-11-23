"""fx-t31-ddraw: the Windows 3.1-style Directories list of the reused comdlg32.

The pinned Wine 10.0 dlls/comdlg32/filedlg31.c, with the CiukiOS patches of
the upper recipe that touch it (scripts/win32/wine_upper.py PATCHES: 0017,
0023), compiled natively against Wine's headers and the stand-ins of
fd31_tree_test.c: no PE build, no make apps/upper. Evidence for the layout:
Wine bug 48589 (Windows shows the path folders and the subfolders as an
indented tree with plain names; a hook reading the list strings failed on
Wine's "[name]").

  nice -n 19 python3 -B -m unittest tests.host.win32.wine.test_fd31_tree
"""
# SPDX-License-Identifier: LGPL-2.1-or-later
import json
from pathlib import Path
import re
import shutil
import subprocess
import tarfile
import unittest

from scripts.win32 import wine_upper as wu

ROOT = wu.ROOT
HERE = Path(__file__).resolve().parent
OUT = ROOT / 'build/host/win32/fd31'
TARGET = 'dlls/comdlg32/filedlg31.c'
FLAGS = ['clang', '-std=c17', '-D_GNU_SOURCE', '-DWINE_NO_TRACE_MSGS', '-D__WINESRC__', '-D_WIN64',
         '-DWINE_UNIX_LIB', '-fshort-wchar', '-O1', '-g', '-Wall', '-Wno-unused-function',
         '-Wno-pragma-pack', '-Wno-attributes', '-Wno-macro-redefined', '-Wno-format',
         '-Wno-unused-variable', '-Wno-unused-but-set-variable', '-Wno-missing-braces',
         '-fsanitize=address,undefined', '-fno-sanitize-recover=all']


def source():
    """Wine's include/ and dlls/comdlg32/ from the pinned archive, once."""
    pristine = OUT / 'wine'
    stamp = pristine / '.archive'
    key = str(wu.ARCHIVE.resolve().stat().st_mtime_ns) if wu.ARCHIVE.exists() else ''
    if stamp.is_file() and stamp.read_text() == key:
        return pristine
    shutil.rmtree(pristine, ignore_errors=True)
    pristine.mkdir(parents=True)
    with tarfile.open(wu.ARCHIVE) as archive:
        members = [m for m in archive.getmembers()
                   if re.match(r'wine-10\.0/(include/|dlls/comdlg32/)', m.name)]
        for m in members:
            m.name = m.name.split('/', 1)[1]
        archive.extractall(pristine, members=members, filter='data')
    stamp.write_text(key)
    return pristine


def file_sections(patch, target):
    """The unified-diff sections of PATCH that change TARGET (a patch may
    touch other files the unit does not build)."""
    text = Path(patch).read_text()
    parts = re.split(r'(?m)^(?=--- a/)', text)
    return ''.join(p for p in parts[1:] if p.startswith('--- a/' + target + '\n'))


def build(name, patches, sanitizer='undefined'):
    """filedlg31.c with PATCHES applied in recipe order, as unit.c, linked
    with fd31_tree_test.c; returns the binary."""
    pristine = source()
    work = OUT / name
    shutil.rmtree(work, ignore_errors=True)
    (work / 'dlls/comdlg32').mkdir(parents=True)
    shutil.copy(pristine / TARGET, work / TARGET)
    for patch in patches:
        body = file_sections(ROOT / 'third_party/wine/patches' / patch, TARGET)
        if body:
            subprocess.run(['patch', '--batch', '--fuzz=0', '-p1'], input=body, text=True, cwd=work,
                           check=True, capture_output=True)
    unit = (work / TARGET).read_text()
    # Only the declarations the file uses; the full headers need widl output.
    unit = unit.replace('#include "shlwapi.h"\n', '#include "fd31_shlwapi.h"\n')
    unit = unit.replace('#include "cdlg.h"', '#include "fd31_cdlg.h"')
    (work / 'unit.c').write_text(unit)
    (work / 'fd31_shlwapi.h').write_text(
        'LPWSTR WINAPI PathFindFileNameW(LPCWSTR);LPSTR WINAPI PathFindFileNameA(LPCSTR);\n'
        'LPWSTR WINAPI PathFindExtensionW(LPCWSTR);LPSTR WINAPI PathFindExtensionA(LPCSTR);\n'
        'BOOL WINAPI PathIsDirectoryW(LPCWSTR);BOOL WINAPI PathRemoveFileSpecW(LPWSTR);\n')
    cdlg = (pristine / 'dlls/comdlg32/cdlg.h').read_text()
    cdlg = cdlg[:cdlg.index('#include "commctrl.h"')] + cdlg[cdlg.index('extern BOOL GetFileName31A'):]
    (work / 'fd31_cdlg.h').write_text(cdlg)
    binary = work / 'fd31'
    flags = [f for f in FLAGS if not f.startswith('-fsanitize=')]
    subprocess.run([*flags, '-fsanitize=' + sanitizer, '-I' + str(work), '-I' + str(pristine / 'include'),
                    '-I' + str(pristine / 'dlls/comdlg32'), '-include', str(HERE / 'fd31_prelude.h'),
                    str(HERE / 'fd31_tree_test.c'), '-o', str(binary)], check=True)
    return binary


# fx-dlgdir's 0039 (initial destination paths, uncreated paths, drive labels) was held out of the image
# recipe (58b59fd2c) and applied here on top of it; fx-sshchk round 6 restored it to wu.PATCHES and
# fx-winerecord re-recorded config/wine-upper.json and requalified comdlg32 with it, so the unit is built
# from the recipe itself (test_recipe_draws_the_windows_folder_tree asserts 0039 is part of it).
HELD = ('0039-comdlg32-destination-browse.patch',)
RECIPE = tuple(wu.PATCHES)


@unittest.skipUnless(wu.ARCHIVE.exists(), 'pinned Wine 10.0 archive absent: ' + str(wu.ARCHIVE))
class FolderTreeTests(unittest.TestCase):
    def test_recipe_draws_the_windows_folder_tree(self):
        self.assertIn('0023-comdlg32-fd31-folder-tree.patch', wu.PATCHES)
        recorded = json.loads(wu.RECORD.read_text())['recipe']['patches']
        for patch in HELD:   # part of the recorded recipe (config/wine-upper.json), not added by the test
            self.assertIn(patch, wu.PATCHES)
            self.assertIn(patch, recorded)
        result = subprocess.run([build('recipe', RECIPE)], capture_output=True, text=True, timeout=60)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn('PASS fd31 folder tree', result.stdout)
        self.assertIn('PASS fd31 destination:', result.stdout)

    def test_destination_address_and_leak_sanitizers(self):
        result = subprocess.run([build('recipe-asan', RECIPE, 'address,undefined')],
                                capture_output=True, text=True, timeout=60)
        self.assertIn('PASS fd31 destination:', result.stdout, result.stdout + result.stderr)
        self.assertNotIn('FD31 CHECK', result.stdout)
        if ('LeakSanitizer has encountered a fatal error' in result.stderr and
                'ERROR: AddressSanitizer' not in result.stderr and 'runtime error:' not in result.stderr):
            self.skipTest('UBSan/assertions passed; LeakSanitizer cannot inspect threads in this sandbox; leak detection remains enabled')
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_without_0023_the_list_is_flat_and_bracketed(self):
        """The regression: the recipe before 0023 (Wine's flat "[name]" list)."""
        before = [p for p in wu.PATCHES if p != '0023-comdlg32-fd31-folder-tree.patch']
        result = subprocess.run([build('before-0023', before)], capture_output=True, text=True, timeout=60)
        self.assertNotEqual(result.returncode, 0, result.stdout)
        self.assertIn('FD31 item 0: "[..]", expected "C:\\"', result.stdout)


if __name__ == '__main__':
    unittest.main()
