"""fx-inst-sysfacts: real installers of each family on the H1 host (local only).

The installers are lawful downloads kept outside the repository
(legacy/local/installers/<id>/ of the main checkout, see census.py); each
test skips when its installer is absent. They run unmodified as confined
PE code with the production DLLs of this tree.

  nice -n 19 python3 -B -m unittest tests.host.win32.installers.test_census_media

fx-inst-acceptance: `CensusStageTests` runs every family of census.FAMILIES and
fails when it reaches a lower stage than its floor in census_stages.json
(started < ui < copied < completed): floors only move forward, a lane that
advances a family raises its floor in the same change. The wait ends on the stage
marker of the floor (census.wait_for: a dialog or GDI frame, a file outside
TEMP/WINDOWS, the exit 0 of the first process), on the exit of every process, on
a stall (no new record, file or CPU second for the family's seconds) or on the
cap of six times those seconds, so that a loaded host only lengthens a run. A family whose medium is
absent is skipped (the private installers are never tracked). With
CIUKI_CENSUS_JSONL=<file> each result is appended to <file> as one JSON line,
the input of `python3 -B -m tests.host.win32.installers.census_stages --merge
<file> --write` (the table of docs/validation/fx-instcensus.md).
"""
# SPDX-License-Identifier: LGPL-2.1-or-later
import json
import os
import unittest

from . import census, census_stages


def run(test, name, seconds, until=None):
    family, medium, entry, _ = census.FAMILIES[name]
    if not (medium / entry).is_file():
        test.skipTest('%s installer absent (%s)' % (family, medium))
    result = census.run_one(name, seconds, until=until)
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


class CensusStageTests(unittest.TestCase):
    """One test per census family: it reaches at least its floor (generated below)."""

    def check_family(self, name):
        family = census_stages.load()['families'][name]
        floor = census_stages.rank(family['floor'])
        # The wait ends on the stage marker of the floor (or on the exit, a stall or the cap), never
        # at a wall-clock limit: a loaded host cannot lower the stage a family reaches.
        result = run(self, name, None, until=family['floor'] if floor else None)
        if os.environ.get('CIUKI_CENSUS_JSONL'):
            with open(os.environ['CIUKI_CENSUS_JSONL'], 'a') as stream:
                stream.write(json.dumps(result) + '\n')
        if result['stage'].startswith('absent'):
            self.skipTest('%s medium absent' % name)
        self.assertGreaterEqual(census_stages.rank(result['stage']), floor,
                                '%s reached %s, below its floor %s (stages only move forward)' % (
                                    name, result['stage'], family['floor']))
        if floor >= census_stages.rank('ui'):
            # A family that shows its UI loads every static import: no refusal of the main
            # image; the optional GetProcAddress probes stay records (see SystemSurfaceTests).
            refused = [r for r in result.get('records', []) if r.startswith('REFUSE') and 'image-address-range' in r]
            self.assertEqual(refused, [], result)


def _make(name):
    def test(self):
        self.check_family(name)
    test.__doc__ = 'census family %s reaches its floor' % name
    return test


for _name in census.FAMILIES:
    setattr(CensusStageTests, 'test_%s' % _name.replace('-', '_'), _make(_name))
del _name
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
        result = self.completed('inno-4', None, leftovers=1)   # its last page starts the compiler: the census ends it (`product`)
        self.assertGreaterEqual(result['written']['links'], 1, result)

    def test_inno_setup_5_installs_creates_shortcuts_and_uninstalls(self):
        result = self.completed('inno-5', None)   # same: the finish page launches the installed program
        self.assertGreaterEqual(result['written']['links'], 1, result)

    def test_nsis_2_installs_through_its_wizard_and_uninstalls(self):
        """fx-gap61 G7 (W32-5): NSIS 2.x runs the sections in a thread that reports with cross-thread SendMessage and
        ends the wizard with WM_NOTIFY_INSTPROC_DONE (H1 answered every cross-thread send with error 1400, so the
        wizard sat on "Installing" for ever), and its InstallOptions Finish page is a DS_CONTROL child dialog whose
        own message loop needs IsDialogMessage to hand Enter to the wizard's Finish button (Wine 10.0
        DIALOG_FindMsgDestination). The Finish page starts the installed program ("Run NSIS"), which the census
        counts and ends once the setup exited 0 and nothing moves."""
        result = self.completed('nsis-2', None)
        self.assertEqual(result['written']['links'], 2, result)
        self.assertEqual(result['product'], {'running': 1}, result)
        self.assertEqual(result['processes'][0]['exit'], 0, result)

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
        then starts the game, whose reused Wine DPLAYX creates its shared block with CreateFileMappingA(PAGE_READWRITE
        | SEC_COMMIT) and maps it with MapViewOfFileEx(FILE_MAP_WRITE) at 0x50000000 (fx-inst-engines round 3: KERNEL32
        splits the SEC_* attributes off, H1 serves pagefile sections as the kernel does): its DllMain must attach."""
        result = run(self, 'winzipse-rct', 300)
        self.assertEqual(result['stage'], 'completed', result)
        self.assertFalse([r for r in result.get('records', []) if r.startswith(('REFUSE', 'FAULT'))], result)
        self.assertFalse([r for r in result.get('records', []) if 'dllmain-attach-failed' in r], result)
        self.assertTrue(result.get('product', {}).get('ran'), result)   # the game it starts runs (census.PRODUCTS)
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
        # fx-inst-engines round 3: its last window closes (the "Close" button; EnableWindow no longer leaves the
        # focus on the disabled "Delete All"). It then deletes itself through a .BAT, which CiukiOS runs in the
        # DOS agent and H1 cannot run: at most that one file stays, and only when the batch was started.
        self.assertTrue(u.get('ran') and u.get('key_removed') and not u.get('timeout'), result)
        self.assertLessEqual(u['program_files_after'], 1 if u.get('dos_launches') else 0, result)

    def test_setup_factory_5_installs_and_uninstalls(self):
        """Needs WideCharToMultiByte WC_COMPOSITECHECK (the static CRT's case tables; before, every session variable
        lost its first two characters) and a native program for the readme association. The product's Builder,
        started from the last page, needs OLEDLG (qualified in fx-inst-engines round 3) and its own VIC32.DLL, whose
        .bss has PointerToRawData 0 (zero-filled since round 3; it held the MZ header and its DllMain failed). The
        Builder runs and the census closes it as the user would (census.PRODUCTS)."""
        result = run(self, 'setupfactory-5', 300)
        self.assertEqual(result['stage'], 'completed', result)
        self.assertFalse([r for r in result.get('records', []) if r.startswith(('REFUSE', 'FAULT'))], result)
        self.assertTrue(result.get('product', {}).get('ran'), result)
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

    def test_iexpress_windows_installer_20_redistributable_completes(self):
        """fx-gap61 G7: instmsia.exe is an IExpress package (wextract) that extracts its cabinet and runs the Windows
        Installer 2.0 engine setup; wextract's worker thread reports with cross-thread SendMessage, which H1 refused
        (error 1400): the package stopped at its first box with exit 87. It completes: both processes exit 0 and the
        engine files land in the system folder."""
        result = self.completed('msi-20', 120, uninstall=False)
        self.assertGreaterEqual(result['written']['system_files'], 1, result)
        self.assertEqual([p['exit'] for p in result['processes']], [0, 0], result)


if __name__ == '__main__':
    unittest.main()
