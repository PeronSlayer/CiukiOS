"""Actual Wine side of fx-d3dquery's private resource protocol (native host)."""
import os
import re
from pathlib import Path
import subprocess
import unittest

from tests.host.win32.d3d9 import build


class ProviderTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        build.ensure_source()

    def test_authored_and_wine_use_the_identical_private_protocol(self):
        root = Path(__file__).resolve().parents[4]
        expected = (root / 'sdk/win32/ddraw/provider.h').read_text().replace(
            '#define DD_PROVIDER_API W32API', '#define DD_PROVIDER_API WINAPI')
        source = (build.SOURCE / 'dlls/ddraw/ddraw_private.h').read_text()
        self.assertTrue(source.endswith(expected + '\n'))

    def test_every_direct3d_slot_has_a_typed_bridge(self):
        root = Path(__file__).resolve().parents[4]
        header = (build.SOURCE / 'include/d3d.h').read_text()
        groups = re.findall(r'DECLARE_INTERFACE_\((\w+),\w+\)\s*\{(.*?)\n\};', header, re.S)
        generated = (root / 'sdk/win32/ddraw/d3dslots.inc').read_text()
        expected = set()
        for index, (_, body) in enumerate(groups):
            for slot, method in enumerate(re.findall(r'STDMETHOD\((\w+)\)', body), 3):
                name = f'b{index}_{method}'
                expected.add(name)
                match = re.search(r'static DDRESULT API ' + name + r'\([^\n]*\) \{(.*?)\n\}', generated, re.S)
                self.assertIsNotNone(match, name)
                if name == 'b16_GetTexture':
                    self.assertIn('bound_texture(call.private,3,stage', match[1])
                elif name != 'b0_Initialize' and method not in ('GetBackgroundDepth', 'GetBackgroundDepth2'):
                    self.assertIn(f'SLOT(call.private,{slot})', match[1], name)
        self.assertEqual(len(groups), 20)
        self.assertEqual(len(expected), 247)
        self.assertEqual(set(re.findall(r'static DDRESULT API (b\d+_\w+)\(', generated)), expected)

    def run_public(self, sanitize):
        binary = build.build_runner(sanitize=sanitize, driver='savage')
        result = subprocess.run([str(binary), '7', '--public-bridge'],
                                env=dict(os.environ), text=True, capture_output=True, timeout=120)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn('PASS public Wine bridge:', result.stdout)

    def test_actual_wine_public_identities_and_stateblocks(self):
        self.run_public('undefined')

    def test_public_no_hal_provider_falls_back_without_enumerating_devices(self):
        for sanitizer in ('undefined', True):
            with self.subTest(sanitizer=sanitizer):
                binary = build.build_runner(sanitize=sanitizer, driver='savage')
                run = subprocess.run([str(binary), '7', '--public-no-hal'], env=dict(os.environ),
                                     text=True, capture_output=True, timeout=120)
                self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
                self.assertIn('PASS public no-HAL Wine provider:', run.stdout)
                # fx-triwin32 round 2: the refusal is remembered per display snapshot.
                self.assertIn('2 provider opens and 2 resident readbacks over 6 Direct3D calls', run.stdout)

    def test_actual_wine_public_bridge_under_address_sanitizer(self):
        self.run_public(True)

    def run_presentation(self, sanitize):
        for color in (32, 16):
            binary = build.build_runner(sanitize=sanitize, driver='savage', color=color)
            for options in ([], ['--windowed'], ['--mode=640x480']):
                with self.subTest(color=color, options=options):
                    run = subprocess.run([str(binary), '7', '--public-present', *options],
                                         env=dict(os.environ), text=True, capture_output=True, timeout=120)
                    self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
                    self.assertIn('PASS public Wine presentation:', run.stdout)

    def test_actual_public_presentation_and_costs(self):
        self.run_presentation('undefined')

    def test_actual_public_presentation_under_address_sanitizer(self):
        self.run_presentation(True)

    def run_resources(self, sanitize):
        binary = build.build_runner(sanitize=sanitize, driver='savage')
        run = subprocess.run([str(binary), '7', '--provider-resources'],
                             env=dict(os.environ), text=True, capture_output=True, timeout=120)
        self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
        self.assertIn('PASS Wine private provider:', run.stdout)

    def test_actual_wine_resources_and_borrowed_display(self):
        self.run_resources('undefined')

    def test_actual_wine_resources_under_address_sanitizer(self):
        self.run_resources(True)
