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
        # fx-hostred2c: tests.host.desktop.test_resize (646 s alone, 811 s in the 2026-12-23 sweep,
        # over the 600 s target).
        self.assertEqual(set(suite_groups.load()), {
            'tests.host.win32.gl.test_gl', 'tests.host.test_presenter_display', 'tests.host.test_hlmenu6',
            'tests.host.win32.test_kernel_loader', 'tests.host.desktop.test_window_model',
            'tests.host.desktop.test_desktop', 'tests.host.desktop.test_deskui',
            'tests.host.test_native_layout_executor', 'tests.host.desktop.test_resize'})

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

    def test_unknown_entry_is_an_error(self):
        with self.assertRaises(SystemExit):
            suite_groups.expand('m', ['Nope.test_x'], ['Real.test_a'])


if __name__ == '__main__':
    unittest.main()
