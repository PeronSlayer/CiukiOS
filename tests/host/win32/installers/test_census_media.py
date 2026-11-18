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


if __name__ == '__main__':
    unittest.main()
