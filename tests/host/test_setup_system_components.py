"""fx-isofix1: mandatory Setup dependencies are CD metadata, in either layout."""
# SPDX-License-Identifier: GPL-2.0-only
import copy
import importlib.util
import json
from pathlib import Path
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
spec = importlib.util.spec_from_file_location('setup_cd', ROOT / 'scripts/build_cd.py')
cd = importlib.util.module_from_spec(spec)
spec.loader.exec_module(cd)


class SystemComponents(unittest.TestCase):
    def setUp(self):
        self.config = json.loads((ROOT / 'config/cd-components.json').read_text())

    def test_metadata_survives_both_layouts(self):
        paths = {'/system/licenses/jitterentropy-LICENSE.txt': 'jitterentropy',
                 '/system/licenses/lwip-LICENSE.txt': 'lwip',
                 '/System/firmware/R100_cp.bin': 'radeon-firmware',
                 '/system/dos/FREEDOS.IMG': 'dos-reference',
                 '/system/VMM.ELF': 'system'}
        system = {c['id'] for c in self.config['components'] if c.get('system_component', False)}
        self.assertTrue({'system', 'jitterentropy', 'lwip', 'radeon-firmware'} <= system)
        self.assertNotIn('dos-reference', system)
        assignment, _, _ = cd.eligibility(self.config, paths, [])
        self.assertEqual(assignment, paths)
        with tempfile.TemporaryDirectory() as temp:
            work = Path(temp)
            files = {}
            for i, path in enumerate(paths):
                files[path] = work / str(i)
                files[path].write_bytes(path.encode())
            for layout in (0, 1):
                staged = dict(files)
                dirs, placement = ['/System', '/system/licenses', '/System/firmware', '/system/dos'], {}
                if layout:
                    dirs, placement = cd.native_boot_payloads(staged, dirs, work, 1234567890)
                assigned, _, _ = cd.eligibility(self.config, staged, [])
                records, folders = cd.boot_manifest_records(staged, dirs, {}, assigned, placement,
                                                            system_components=system)
                for record in records:
                    self.assertIs(record['system_component'], record['component'] != 'dos-reference')
                    if layout:
                        self.assertEqual(record['physical_path'], placement[record['path']])
                self.assertTrue(next(r['system_component'] for r in folders if r['path'] == '/System'))

    def test_flag_is_not_inferred_from_component_name(self):
        config = copy.deepcopy(self.config)
        row = next(c for c in config['components'] if c['id'] == 'radeon-firmware')
        row['id'] = 'future-system'
        assigned, _, _ = cd.eligibility(config, ['/System/firmware/new.bin'], [])
        self.assertEqual(assigned['/System/firmware/new.bin'], 'future-system')
        self.assertTrue(row['system_component'])

    def test_non_boolean_metadata_is_rejected(self):
        for value in (0, 1, None, 'true', [], {}):
            with self.subTest(value=value):
                config = copy.deepcopy(self.config)
                config['components'][0]['system_component'] = value
                with self.assertRaisesRegex(ValueError, 'system_component must be boolean'):
                    cd.eligibility(config, [], [])


if __name__ == '__main__':
    unittest.main()
