"""Actual Wine side of fx-d3dquery's private resource protocol (native host)."""
import os
from pathlib import Path
import subprocess
import unittest

from tests.host.win32.d3d9 import build


class ProviderTests(unittest.TestCase):
    def test_authored_and_wine_use_the_identical_private_protocol(self):
        root = Path(__file__).resolve().parents[4]
        expected = (root / 'sdk/win32/ddraw/provider.h').read_text().replace(
            '#define DD_PROVIDER_API W32API', '#define DD_PROVIDER_API WINAPI')
        source = (build.SOURCE / 'dlls/ddraw/ddraw_private.h').read_text()
        self.assertTrue(source.endswith(expected + '\n'))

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
