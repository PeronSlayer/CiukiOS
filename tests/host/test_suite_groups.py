"""fx-testfix: the group manifest covers every test of the split suites exactly once."""
import json
import unittest
from unittest.mock import patch

from tests.host import suite_groups


class SuiteGroupsTests(unittest.TestCase):
    def test_every_test_is_in_exactly_one_group(self):
        self.assertEqual(suite_groups.check(), [])

    def test_manifest_names_the_long_suites(self):
        # fx-hostred2: tests.host.win32.test_kernel_loader joined the three of
        # fx-testfix (1031 s whole on 2026-12-23). fx-hostred2a: four more modules over the
        # 900 s bound of the parallel sweep (build/codex/hostpar-report.md, 2026-12-23).
        # fx-hostred2b: the modules measured over the 900 s bound alone on 2026-12-23/24 joined them
        # (docs/validation/fx-hostred2b.md).
        # fx-hostred2c: tests.host.desktop.test_resize (646 s alone, 811 s in the 2026-12-23 sweep,
        # over the 600 s target).
        # 1.0.0-beta.1 sweep (2026-12-24): tests.host.win32.installers.test_census_media (52 real
        # installers on H1, 3,092 s alone in docs/validation/fx-winerecord.md) timed out at 900 s;
        # test_dialogs (890 s) and test_provider (823 s, 385 s alone) ran near that bound.
        self.assertEqual(set(suite_groups.load()), {
            'tests.host.win32.gl.test_gl', 'tests.host.test_presenter_display', 'tests.host.test_hlmenu6',
            'tests.host.win32.test_kernel_loader', 'tests.host.desktop.test_window_model',
            'tests.host.desktop.test_desktop', 'tests.host.desktop.test_deskui',
            'tests.host.test_native_layout_executor',
            'tests.host.test_render3d', 'tests.host.test_radeon3d', 'tests.host.test_intel_ddx',
            'tests.host.test_modeseam', 'tests.host.test_hlmenu5', 'tests.host.test_hlmenu9',
            'tests.host.win32.test_hlreturn', 'tests.host.test_ntfs_rw', 'tests.host.win16.test_inst16',
            'tests.host.win32.d3d9.test_d3dsav',
            'tests.host.desktop.test_resize', 'tests.host.win32.installers.test_census_media',
            'tests.host.win32.dialogs.test_dialogs', 'tests.host.win32.d3d9.test_provider'})

    def test_discovery_keeps_a_module_to_its_own_tests(self):
        # fx-hostred2a: test_desktop's load_tests adds three sibling modules only to a load without
        # the discovery pattern; the groups hold the tests discovery runs as test_desktop's own.
        names = suite_groups.discovered('tests.host.desktop.test_desktop')
        self.assertTrue(names)
        self.assertEqual({name.split('.')[0] for name in names}, {'DesktopTests', 'AppCaseReplayTests'})

    def test_every_group_has_a_measured_time_under_the_bound(self):
        for module, spec in suite_groups.load().items():
            for group, seconds in spec['measured_seconds'].items():
                with self.subTest(module=module, group=group):
                    self.assertIn(group, spec['groups'])
                    self.assertLess(seconds, 900, 'a group must finish within 15 minutes')
            self.assertEqual(set(spec['measured_seconds']), set(spec['groups']))

    def test_a_test_missing_from_every_group_is_reported(self):
        suites = json.loads(json.dumps(suite_groups.load()))
        module = 'tests.host.test_hlmenu6'
        group = next(iter(suites[module]['groups']))
        dropped = suites[module]['groups'][group].pop()
        with patch.object(suite_groups, 'discovered', wraps=suite_groups.discovered):
            problems = suite_groups.check(suites)
        self.assertTrue(any('in no group' in p for p in problems), (dropped, problems))

    def test_a_test_in_two_groups_is_reported(self):
        suites = json.loads(json.dumps(suite_groups.load()))
        module = 'tests.host.test_hlmenu6'
        groups = list(suites[module]['groups'].values())
        groups[1].append(groups[0][0])
        problems = suite_groups.check(suites)
        self.assertTrue(any('is in groups' in p for p in problems), problems)

    # fx-hostred2b: tests.host.test_render3d's groups are its own parts (PARTS, check_parts, run_part).
    def test_a_part_missing_from_every_group_is_reported(self):
        suites = json.loads(json.dumps(suite_groups.load()))
        module = 'tests.host.test_render3d'
        dropped = suites[module]['groups'].popitem()
        problems = suite_groups.check({module: suites[module]})
        self.assertTrue(any('is in no group' in p for p in problems), (dropped, problems))

    def test_a_part_in_two_groups_is_reported(self):
        suites = json.loads(json.dumps(suite_groups.load()))
        module = 'tests.host.test_render3d'
        groups = list(suites[module]['groups'].values())
        groups[1].append(groups[0][0])
        problems = suite_groups.check({module: suites[module]})
        self.assertTrue(any('is in groups' in p for p in problems), problems)

    def test_a_part_entry_must_name_a_part(self):
        suites = json.loads(json.dumps(suite_groups.load()))
        module = 'tests.host.test_render3d'
        group = next(iter(suites[module]['groups']))
        suites[module]['groups'][group] = ['RenderTests.test_registry']
        problems = suite_groups.check({module: suites[module]})
        self.assertTrue(any('is not {"part": n}' in p for p in problems), problems)
        self.assertTrue(any('is in no group' in p for p in problems), problems)

    # fx-hostred2b: the Intel DDX GTT sweep is partitioned by chip.
    def test_a_partition_value_missing_from_every_group_is_reported(self):
        suites = json.loads(json.dumps(suite_groups.load()))
        module = 'tests.host.test_intel_ddx'
        del suites[module]['groups']['intel-ddx-gtt-1132']
        problems = suite_groups.check({module: suites[module]})
        self.assertTrue(any("partition misses ['1132']" in p for p in problems), problems)

    def test_a_partition_value_in_two_groups_is_reported(self):
        suites = json.loads(json.dumps(suite_groups.load()))
        module = 'tests.host.test_intel_ddx'
        suites[module]['groups']['intel-ddx-gtt-1132'][0]['env']['CIUKI_INTEL_GTT_CHIPS'] = '7121,1132'
        problems = suite_groups.check({module: suites[module]})
        self.assertTrue(any('[7121] is in groups' in p for p in problems), problems)

    def test_unknown_entry_is_an_error(self):
        with self.assertRaises(SystemExit):
            suite_groups.expand('m', ['Nope.test_x'], ['Real.test_a'])


if __name__ == '__main__':
    unittest.main()
