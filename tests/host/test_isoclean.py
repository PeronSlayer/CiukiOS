"""Public ISO helper visibility: staging maps, shortcuts, SFC and probe paths."""
import ast
import importlib.util
import json
import sys
from pathlib import Path
import unittest

ROOT = Path(__file__).resolve().parents[2]
HELPERS = ('demo', 'gfxdemo', 'libc_smoke', 'sectest')
REMOVED = ('hello',)


def load(name):
    spec = importlib.util.spec_from_file_location('isoclean_' + name, ROOT / 'scripts' / (name + '.py'))
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


class IsoCleanTests(unittest.TestCase):
    def test_installed_maps_and_menu(self):
        image = ast.parse((ROOT / 'scripts/build_image.py').read_text())
        keys = {k.value for node in ast.walk(image) if isinstance(node, ast.Dict)
                for k in node.keys if isinstance(k, ast.Constant) and isinstance(k.value, str)}
        shell = (ROOT / 'apps/desktop/shell.c').read_text()
        for name in HELPERS:
            self.assertIn('/System/tests/' + name, keys)
            self.assertNotIn('/Programs/' + name, keys)
            row = next(line for line in shell.splitlines() if '{"' + name + '",' in line)
            self.assertRegex(row, r'"hidden", NULL, NULL\}')
        for name in REMOVED:
            self.assertFalse(any(k.casefold().endswith('/' + name) for k in keys))
            self.assertNotIn('{"' + name + '",', shell)
        apps = (ROOT / 'apps/build_apps.py').read_text()
        for name in REMOVED:
            self.assertNotIn('"' + name + '"', apps)
        cd = (ROOT / 'config/cd-components.json').read_text()
        for name in HELPERS + REMOVED:
            self.assertNotIn('"/Programs/' + name + '"', cd)

    def test_edited_suites_pass_runner_validation(self):
        sys.path.insert(0, str(ROOT / 'scripts/test'))
        try:
            import run as runner
            for suite in ('f1-usb', 'f2-desktop'):
                cases = runner.load_suite(suite)['cases']
                self.assertTrue(cases)
                for case in cases:
                    with self.subTest(suite=suite, case=case['id']):
                        runner.Actions(case.get('actions', []))
        finally:
            sys.path.remove(str(ROOT / 'scripts/test'))

    def test_area_graphics_checks_use_installed_helpers(self):
        sys.path.insert(0, str(ROOT / 'scripts/test'))
        try:
            import area_selftest
            manifest = area_selftest.parse_manifest(area_selftest.MANIFEST.read_text())
            for name in ('gfx.gl_fullscreen', 'gfx.gl_window'):
                self.assertEqual(manifest.checks[name].program, 'gfxdemo')
                self.assertIn(manifest.checks[name].program, HELPERS)
        finally:
            sys.path.remove(str(ROOT / 'scripts/test'))

    def test_hidden_demo_input_keeps_the_probe_completion_contract(self):
        expected = {'desktop-shell-qemu-t23', 'desktop-shell-qemu-e500',
                    'usb-input-uhci', 'usb-input-ohci', 'usb-wheel-uhci'}
        seen = set()
        for suite in ('f2-desktop', 'f1-usb'):
            for case in json.loads((ROOT / 'tests/suites' / (suite + '.json')).read_text())['cases']:
                if case['id'] not in expected:
                    continue
                seen.add(case['id'])
                events = [e for batch in case['actions'][0]['batches'] for e in batch['events']]
                keys = [e['data']['key']['data'] for e in events
                        if e['type'] == 'key' and e['data']['down']]
                self.assertEqual(keys, ['f12', 'meta_l', 'r', 'd', 'e', 'm', 'o', 'ret', 'a'])
                buttons = [e for e in events if e['type'] == 'btn' and e['data']['button'] == 'left']
                self.assertEqual(len(buttons), 12, case['id'])
        self.assertEqual(seen, expected)

    def test_sfc_update_and_layout(self):
        import tempfile
        image, update, layout = (load(n) for n in ('build_image', 'make_update', 'native_layout_payloads'))
        (ROOT / 'build/host').mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(dir=ROOT / 'build/host') as temporary:
            folder = Path(temporary)
            binary = folder / 'helper'; binary.write_bytes(b'helper fixture')
            sources = {'/System/tests/' + name: binary for name in HELPERS}
            self.assertEqual(image.stage_sfc(folder / 'sfc', sources.copy()), len(HELPERS))
            records = image.payload_records(sources)
            self.assertEqual(set(update.manifest_files({'payloads': records})), set(sources))
            for path in sources:
                self.assertEqual(layout.destination(path)[0], layout.destination('/System/other')[0])
            text = (folder / 'sfc/SFC.LST').read_text()
            for name in HELPERS:
                self.assertIn('/System/tests/' + name, text)

    def test_probes_follow_installed_helpers(self):
        probe = (ROOT / 'src/kernel/probes/f2_probes_desktop.c').read_text()
        self.assertIn('supervisor_spawn("/System/tests/libc_smoke"', probe)
        self.assertIn('clients=/System/tests/demo', probe)
        desktop = (ROOT / 'apps/desktop/desktop.c').read_text()
        self.assertIn('ciuki_spawn("/System/tests/demo"', desktop)
        self.assertIn('fopen(desk_test_program_path(helpers[k]),"rb")', desktop)


if __name__ == '__main__':
    unittest.main()
