"""DOS VESA battery recipes and private configuration; no guest or game bytes."""
import copy
import json
from pathlib import Path
import sys
import unittest

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'scripts/test'))
import acceptance
import dos_games
import resources


class DosVesaTitles(unittest.TestCase):
    def test_original_config_only_changes_screen_values(self):
        original = (b'[Setup]\r\nSetupVersion = "1.3D"\r\n[Screen Setup]\r\n'
                    b'ScreenMode = 0\r\nScreenWidth = 320\r\nScreenHeight = 200\r\n'
                    b'Detail = 1\r\n[Sound Setup]\r\nFXDevice = 1\r\n')
        for mode in dos_games.SVGA_MODES:
            expected = original.replace(b'ScreenMode = 0', b'ScreenMode = 1').replace(
                b'ScreenWidth = 320', b'ScreenWidth = %d' % mode[0]).replace(
                b'ScreenHeight = 200', b'ScreenHeight = %d' % mode[1])
            self.assertEqual(dos_games.svga_config(original, mode), expected)
        for invalid in (b'', original.replace(b'ScreenMode', b'Unknown'),
                        original.replace(b'Detail = 1', b'ScreenWidth = 321')):
            with self.assertRaises(ValueError): dos_games.svga_config(invalid, (640, 480))

    def test_complete_title_recipes_require_physical_svga(self):
        suite = json.loads((ROOT / 'tests/suites/dos-vesa.json').read_text())
        self.assertEqual(suite['cases'], dos_games.svga_cases())
        for case, mode in zip(suite['cases'], dos_games.SVGA_MODES):
            acceptance.validate_case(case)
            self.assertEqual(case['dos_game']['video_mode'], list(mode))
            step = next(s for s in case['steps'] if s.get('name') == 'svga-mode')
            self.assertIn('width=%d height=%d bpp=8' % mode, step['wait'])
            self.assertIn('provider=firmware', step['wait'])
            changed = copy.deepcopy(case)
            changed['steps'].remove(next(s for s in changed['steps'] if s.get('name') == 'svga-mode'))
            with self.assertRaises(resources.Refusal): acceptance.validate_case(changed)
        self.assertEqual(len({c['id'] for c in suite['cases']}), 3)

    def test_only_reviewed_title_modes_are_admitted(self):
        for change in ({'title': 'quake'}, {'role': 'host'}, {'video_mode': [1920, 1080]},
                       {'video_mode': [640, True]}, {'extra': 1}):
            spec = {'title': 'duke3d', 'role': 'single', 'video_mode': [640, 480], **change}
            with self.assertRaises(ValueError): dos_games.video_mode(spec)


if __name__ == '__main__': unittest.main()
