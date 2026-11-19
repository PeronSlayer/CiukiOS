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


if __name__ == '__main__':
    unittest.main()
