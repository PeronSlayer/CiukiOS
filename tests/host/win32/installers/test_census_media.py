"""fx-inst-sysfacts: real installers of each family on the H1 host (local only).

The installers are lawful downloads kept outside the repository
(legacy/local/installers/<id>/ of the main checkout, see census.py); each
test skips when its installer is absent. They run unmodified as confined
PE code with the production DLLs of this tree.

  nice -n 19 python3 -B -m unittest tests.host.win32.installers.test_census_media
"""
# SPDX-License-Identifier: LGPL-2.1-or-later
import unittest

from . import census


def run(test, name, seconds):
    family, medium, entry, _ = census.FAMILIES[name]
    if not (medium / entry).is_file():
        test.skipTest('%s installer absent (%s)' % (family, medium))
    result = census.run_one(name, seconds)
    if result['stage'].startswith('skipped'):
        test.skipTest(result['stage'])
    test.assertNotEqual(result['stage'], 'harness-error', result)
    return result


class SystemSurfaceTests(unittest.TestCase):
    def assert_no_missing_surface(self, result):
        # A static import the loader cannot bind refuses the program (REFUSE).
        # GetProcAddress probes of names Windows 98 lacks too (uxtheme, the
        # XP-only kernel32/user32 additions) are optional lookups and stay
        # records only, as their misses on Windows 98.
        refused = [r for r in result.get('records', []) if r.startswith('REFUSE')]
        self.assertFalse(refused, result)
        self.assertFalse([r for r in result.get('records', []) if 'image-address-range' in r], result)

    def test_inno_setup_4_loads_and_shows_its_wizard(self):
        """Inno Setup 2.0-5.x import MPR WNetGetUniversalNameA statically;
        before fx-inst-sysfacts the setup program was refused at load."""
        result = run(self, 'inno-4', 60)
        self.assert_no_missing_surface(result)
        self.assertGreaterEqual(len(result['processes']), 2, result)   # the loader started setup.tmp
        self.assertIn(result['stage'], ('ui', 'copied', 'completed'), result)

    def test_inno_setup_5_loads_and_shows_its_wizard(self):
        result = run(self, 'inno-5', 60)
        self.assert_no_missing_surface(result)
        self.assertIn(result['stage'], ('ui', 'copied', 'completed'), result)

    def test_nsis_2_finds_shfolder(self):
        """NSIS 2.x loads SHFOLDER.DLL for SHGetFolderPathA."""
        result = run(self, 'nsis-2', 30)
        self.assertFalse([r for r in result.get('records', []) if 'SHFOLDER' in r and 'missing' in r], result)


class EngineCompletionTests(unittest.TestCase):
    """fx-inst-engines: families that reach `completed` in the census (files outside TEMP, exit code of the
    family, the Uninstall key of those that register one) and whose uninstaller then removes the key and the
    files. Each takes 30-150 s; absent installers skip."""

    def completed(self, name, seconds, uninstall=True, leftovers=0):
        result = run(self, name, seconds)
        self.assertEqual(result['stage'], 'completed', result)
        self.assertFalse([r for r in result.get('records', []) if r.startswith(('REFUSE', 'FAULT'))], result)
        if uninstall:
            u = result.get('uninstall', {})
            self.assertTrue(u.get('ran') and not u.get('timeout') and u.get('key_removed'), result)
            self.assertLessEqual(u['program_files_after'], leftovers, result)
        return result

    def test_inno_setup_4_installs_creates_shortcuts_and_uninstalls(self):
        """Needs: the window class table beyond 64 classes (Delphi), RegCreateKeyEx under a parent handle opened
        without KEY_CREATE_SUB_KEY, and IsBadWritePtr of a stack buffer (SHFOLDER's SHGetFolderPathA)."""
        result = self.completed('inno-4', 240, leftovers=1)
        self.assertGreaterEqual(result['written']['links'], 1, result)

    def test_inno_setup_5_installs_creates_shortcuts_and_uninstalls(self):
        result = self.completed('inno-5', 240)
        self.assertGreaterEqual(result['written']['links'], 1, result)

    def test_wise_32_installs_and_uninstalls(self):
        result = self.completed('wise-32', 300)
        self.assertGreaterEqual(result['written']['links'], 1, result)

    def test_winzip_se_unreal_setup_installs_and_uninstalls(self):
        self.completed('winzipse-ut', 300)

    def test_vise_installs_and_uninstalls(self):
        result = self.completed('vise-q3', 300)
        self.assertGreaterEqual(result['written']['links'], 1, result)

    def test_blizzard_starcraft_shareware_installs_and_uninstalls(self):
        self.completed('blizzard-sc', 300)

    def test_vendor_installers_complete(self):
        self.completed('vendor-ta', 240, uninstall=False)   # no uninstaller: three files, MFC exit value 13 (census.EXIT_OK)
        self.completed('vendor-jazz2', 240)                  # its uninstaller re-launches a CREATE_SUSPENDED copy

    def test_winzip_se_rollercoaster_setup_installs_and_uninstalls(self):
        """Needs SHFileOperationA with more than 64 FO_COPY pairs and missing destination folders created. The setup
        then starts the game, whose reused Wine DPLAYX maps its shared block with MapViewOfFileEx(FILE_MAP_WRITE) at
        0x50000000; H1 serves pagefile views read-only, so that DllMain fails (an H1 gap, recorded in the report)."""
        result = run(self, 'winzipse-rct', 300)
        self.assertEqual(result['stage'], 'completed', result)
        self.assertFalse([r for r in result.get('records', []) if r.startswith(('REFUSE', 'FAULT')) and 'DPLAYX' not in r],
                         result)
        u = result.get('uninstall', {})
        self.assertTrue(u.get('ran') and not u.get('timeout') and u.get('key_removed'), result)
        self.assertEqual(u['program_files_after'], 0, result)

    def test_blizzard_diablo_installs_and_uninstalls_from_its_start_menu_link(self):
        """The Storm setup opens the CD root as a probe (ERROR_ACCESS_DENIED without backup semantics); it registers
        no Uninstall key, so the uninstaller is the Start menu shortcut's target."""
        result = run(self, 'blizzard-diablo', 240)
        self.assertEqual(result['stage'], 'completed', result)
        self.assertTrue(result.get('start_menu_uninstaller'), result)
        u = result.get('uninstall', {})
        self.assertTrue(u.get('ran') and not u.get('timeout'), result)
        self.assertEqual(u['program_files_after'], 0, result)

    def test_gentee_installs_and_uninstalls_as_registered(self):
        """Its UninstallString is an unquoted path with spaces: CreateProcess's split search, the image quoted for
        the uninstaller (argv[0]), which re-launches a copy of itself with bInheritHandles."""
        result = run(self, 'gentee', 240)
        self.assertEqual(result['stage'], 'completed', result)
        u = result.get('uninstall', {})
        self.assertTrue(u.get('ran') and u.get('key_removed'), result)
        self.assertEqual(u['program_files_after'], 0, result)

    def test_setup_factory_5_installs_and_uninstalls(self):
        """Needs WideCharToMultiByte WC_COMPOSITECHECK (the static CRT's case tables; before, every session variable
        lost its first two characters) and a native program for the readme association. The product's Builder,
        started from the last page, needs OLEDLG (not yet qualified: config/wine-upper.json)."""
        result = run(self, 'setupfactory-5', 300)
        self.assertEqual(result['stage'], 'completed', result)
        self.assertFalse([r for r in result.get('records', []) if r.startswith(('REFUSE', 'FAULT')) and 'oledlg' not in r],
                         result)
        u = result.get('uninstall', {})
        self.assertTrue(u.get('ran') and not u.get('timeout') and u.get('key_removed'), result)
        self.assertEqual(u['program_files_after'], 0, result)

    def test_ghost_installer_installs(self):
        """Needs CRTDLL (its unpacker DLL), the private TEB block after the NT TEB (rpcrt4's thread data),
        USER32 LoadKeyboardLayoutA, IMAGEHLP and a failed load that keeps its bound builtins."""
        result = run(self, 'ghost-studio', 300)
        self.assertEqual(result['stage'], 'completed', result)
        self.assertGreaterEqual(result['written']['links'], 1, result)
        self.assertEqual(result['uninstall_keys'], 1, result)

    def test_iexpress_vb6_runtime_package_exits_zero(self):
        """wextract.exe treats a zero DoInfInstall result as failure; the real ADVPACK returns TRUE (see
        test_instengines.py for the loader convention)."""
        result = self.completed('vb6-runtime', 120, uninstall=False)
        self.assertGreaterEqual(result['written']['system_files'], 1, result)


if __name__ == '__main__':
    unittest.main()
