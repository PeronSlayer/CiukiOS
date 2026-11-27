"""fx-sshchk round 5: Windows programs' shell views, Open/Save As and Browse
For Folder follow Folder Options (third_party/wine/patches/0047).

0047 is the last patch of the upper recipe (scripts/win32/wine_upper.py
PATCHES, round 6; the lead re-records config/wine-upper.json and requalifies
shell32/comdlg32 when merging). The files it touches are extracted from the
pinned Wine 10.0 archive, every earlier text patch of the recipe that touches
them is applied in recipe order and then 0047, all with --fuzz=0, and the
result carries the Windows/ReactOS rules:
SHCONTF_INCLUDEHIDDEN from fShowAllObjects, SHCONTF_INCLUDESUPERHIDDEN from
fShowSuperHidden (ShowSuperHidden in Explorer\\Advanced), the enumerator's
hidden/hidden-system split, OFN_FORCESHOWHIDDEN through
ICommDlgBrowser2::GetViewFlags, and WM_SETTINGCHANGE "ShellState".

  nice -n 19 python3 -B -m unittest tests.host.win32.wine.test_folder_options_patch
"""
# SPDX-License-Identifier: LGPL-2.1-or-later
import shutil
import subprocess
import tarfile
import unittest

from scripts.win32 import wine_upper as wu

ROOT = wu.ROOT
OUT = ROOT / 'build/host/win32/folder-options'
PATCH = '0047-shell32-comdlg32-folder-options.patch'


def touched(name):
    files = []
    for line in (ROOT / 'third_party/wine/patches' / name).read_text(encoding='latin-1').splitlines():
        if line.startswith('+++ b/'):
            files.append(line[6:].split()[0])
    return files


@unittest.skipUnless(wu.ARCHIVE.exists(), 'pinned Wine 10.0 archive absent')
class FolderOptionsPatchTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        targets = set(touched(PATCH))
        recipe = [p for p in wu.PATCHES if p.endswith('.patch') and p != PATCH and targets & set(touched(p))]
        shutil.rmtree(OUT, ignore_errors=True)
        OUT.mkdir(parents=True)
        wanted = {'wine-10.0/' + t for t in targets}
        with tarfile.open(wu.ARCHIVE) as archive:
            members = [m for m in archive.getmembers() if m.name in wanted]
            archive.extractall(OUT, members=members, filter='data')
        cls.tree = OUT / 'wine-10.0'
        cls.recipe = recipe
        for name in recipe + [PATCH]:
            body = ''.join(section for section in sections(ROOT / 'third_party/wine/patches' / name, targets))
            subprocess.run(['patch', '--batch', '--fuzz=0', '-p1'], input=body, text=True, cwd=cls.tree,
                           check=True, capture_output=True)
        cls.text = {t: (cls.tree / t).read_text(encoding='latin-1') for t in targets}

    @classmethod
    def tearDownClass(cls):
        shutil.rmtree(OUT, ignore_errors=True)

    def test_recipe_order(self):
        # Appended: no earlier patch base moves. fx-redsw32: 0049-0053 were appended after it
        # since, so it is no longer the last entry; every earlier patch precedes it and every
        # later one follows it in the recipe.
        at = wu.PATCHES.index(PATCH)
        number = lambda name: int(name.split('-', 1)[0])
        self.assertTrue(all(number(p) < number(PATCH) for p in wu.PATCHES[:at]), wu.PATCHES[:at])
        self.assertTrue(all(number(p) > number(PATCH) for p in wu.PATCHES[at + 1:]), wu.PATCHES[at + 1:])
        self.assertIn('0039-comdlg32-destination-browse.patch', wu.PATCHES)
        self.assertEqual(self.recipe, ['0009-shell32-wine-private-calls.patch', '0017-comdlg32-mru-multiselect.patch'])

    def test_settings_reader(self):
        shlobj, shellord = self.text['include/shlobj.h'], self.text['dlls/shell32/shellord.c']
        self.assertIn('#define SSF_SHOWSUPERHIDDEN\t\t0x00040000', shlobj)
        self.assertIn('WINSHELLAPI VOID WINAPI SHGetSetSettings(LPSHELLSTATE lpss, DWORD dwMask, BOOL bSet);', shlobj)
        self.assertIn('L"ShowSuperHidden"', shellord)
        self.assertIn('KEY_QUERY_VALUE', shellord)
        self.assertIn('lpsfs->fShowExtensions  = ((dwData == 0) ?  1 : 0);', shellord)   # HideFileExt 1 hides them

    def test_view_and_enumerator(self):
        view, enum = self.text['dlls/shell32/shlview.c'], self.text['dlls/shell32/enumidlist.c']
        self.assertIn('IShellFolder_EnumObjects(This->pSFParent, This->hWnd, ShellView_EnumFlags(This), &pEnumIDList)', view)
        for rule in ('SHGetSetSettings(&state, SSF_SHOWALLOBJECTS | SSF_SHOWSUPERHIDDEN, FALSE);',
                     'if (state.fShowAllObjects || (view & CIUKI_CDB2GVF_SHOWALLFILES)) flags |= SHCONTF_INCLUDEHIDDEN;',
                     'if (state.fShowSuperHidden) flags |= SHCONTF_INCLUDESUPERHIDDEN;',
                     'ICommDlgBrowser2_GetViewFlags(browser2, &view)'):
            self.assertIn(rule, view)
        for rule in ('(hidden == FILE_ATTRIBUTE_HIDDEN && (dwFlags & SHCONTF_INCLUDEHIDDEN))',
                     '(hidden != FILE_ATTRIBUTE_HIDDEN && (dwFlags & SHCONTF_INCLUDESUPERHIDDEN))',
                     '!(hidden & FILE_ATTRIBUTE_HIDDEN)'):
            self.assertIn(rule, enum)
        self.assertIn('SHCONTF_INCLUDEHIDDEN | SHCONTF_INCLUDESUPERHIDDEN, &penum', self.text['dlls/shell32/shfldr_fs.c'])
        browse = self.text['dlls/shell32/brsfolder.c']
        self.assertIn('if (state.fShowAllObjects) flags |= SHCONTF_INCLUDEHIDDEN;', browse)
        self.assertIn('if (state.fShowSuperHidden) flags |= SHCONTF_INCLUDESUPERHIDDEN;', browse)

    def test_common_dialog(self):
        browser, dialog = self.text['dlls/comdlg32/filedlgbrowser.c'], self.text['dlls/comdlg32/filedlg.c']
        self.assertNotIn('(ulAttr & SFGAO_HIDDEN) ||', browser)        # the view's enumeration decides
        self.assertIn('*ppvObj = &This->ICommDlgBrowser2_iface;', browser)
        self.assertIn('(fodInfos->ofnInfos->Flags & OFN_FORCESHOWHIDDEN) ? CIUKI_CDB2GVF_SHOWALLFILES : 0', browser)
        self.assertEqual(browser.count('IShellBrowserImpl_ICommDlgBrowser2_GetViewFlags'), 2)
        self.assertIn('case WM_SETTINGCHANGE:', dialog)
        self.assertIn('!lstrcmpiW((LPCWSTR)lParam, L"ShellState")', dialog)
        self.assertIn('!strcmp((LPCSTR)lParam, "ShellState")', dialog)
        self.assertIn('IShellView_Refresh(fodInfos->Shell.FOIShellView);', dialog)


def sections(path, targets):
    """The file sections of a unified patch that change one of targets."""
    current, keep = [], False
    for line in path.read_text(encoding='latin-1').splitlines(keepends=True):
        if line.startswith('--- a/'):
            if keep:
                yield ''.join(current)
            current, keep = [line], False
            continue
        if line.startswith('+++ b/'):
            keep = line[6:].split()[0] in targets
        if current:
            current.append(line)
    if keep:
        yield ''.join(current)


if __name__ == '__main__':
    unittest.main()
