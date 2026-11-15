"""fx-layout: the generated native policy table matches its normative input.

The detached generation bundle (CBND/CTBL/CALI/CAFR/CPOL/CPRJ records and
their readers) was retired with the migration executor (fx-layout-exec): the
sealed marker carries the views and OWNER carries the profile roots.
"""
import json
from pathlib import Path
import unittest

ROOT = Path(__file__).resolve().parents[2]


class NativeLayoutTables(unittest.TestCase):
    def test_generated_policy_table_matches_normative_input(self):
        rules = json.loads((ROOT / 'config/native-layout-policy.json').read_text())['rules']
        expected = '/* Generated from config/native-layout-policy.json; checked by the L1 host suite. */\n'
        expected += ''.join('{'+json.dumps(r['path'])+',POLICY_'+r['kind']+'},\n' for r in rules)
        self.assertEqual((ROOT / 'src/kernel/fs/native_policy.inc').read_text(), expected)

    def test_retired_bundle_sources_stay_retired(self):
        for name in ('native_layout_wire.c', 'native_layout_tables.c', 'native_views.c', 'native_folders.c',
                     'owner_layout.c', 'native_migration.c', 'native_layout_update.c', 'native_layout_measure.c'):
            self.assertFalse((ROOT / 'src/kernel/fs' / name).exists(), name)
        self.assertFalse((ROOT / 'apps/accounts/native_layout.c').exists())


if __name__ == '__main__':
    unittest.main()
