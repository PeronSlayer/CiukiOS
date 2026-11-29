"""Synthetic upper edge, no owner pack input or runtime qualification."""
import os
from pathlib import Path
import subprocess
import unittest

ROOT = Path(__file__).resolve().parents[3]
OUT = ROOT / 'build/host/ndis/miniport'

class MiniportTests(unittest.TestCase):
    def run_model(self, sanitizers):
        OUT.mkdir(parents=True, exist_ok=True)
        binary = OUT / ('model-' + sanitizers.replace(',', '-'))
        sources = ['userhost', 'ntimage', 'nt_runtime', 'nt_services', 'exports',
                   'miniport', 'ndis_services', 'binding', 'upper', 'channel', 'packet_ring', 'activation', 'bus', 'pnp_resources',
                   'control_device']   # fx-ndis round 31: call 108's request sequence
        subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                        '-DCIUKI_NDIS_HOST_MODEL', '-fsanitize=' + sanitizers,
                        '-fno-sanitize-recover=all', '-ffunction-sections', '-fdata-sections',
                        '-Wl,--gc-sections', '-I.', '-Isrc/kernel/include',
                        *['src/kernel/ndis/' + s + '.c' for s in sources],
                        'tests/host/ndis/miniport_test.c', '-o', str(binary)], cwd=ROOT, check=True)
        result = subprocess.run([binary], cwd=ROOT, capture_output=True, text=True,
                                timeout=30, env=dict(os.environ, ASAN_OPTIONS='detect_leaks=1'))
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn('PASS synthetic NDIS', result.stdout)
        self.assertIn('PASS NT round 26 bus-driver host', result.stdout)
        # fx-ndis round 30 (ANS stage (a)): the upper edge and its containment.
        self.assertIn('PASS NDIS round 30 upper edge', result.stdout)
        self.assertIn('PASS NDIS round 30 upper-edge containment', result.stdout)
        # Round 30 (ANS stage (b)): a protocol package's own configuration views and wrapper.
        self.assertIn('PASS NDIS round 30 component views', result.stdout)
        self.assertIn('PASS NDIS round 31 component configuration', result.stdout)
        # fx-ndis round 31 (lead decision 4): NdisMRegisterDevice and call 108's requests.
        self.assertIn('PASS NDIS round 31 NdisMRegisterDevice', result.stdout)
        self.assertIn('PASS NDIS round 31 control-device containment', result.stdout)

    def test_undefined(self): self.run_model('undefined')
    def test_sanitizers(self): self.run_model('address,undefined')

    # fx-ndis round 26 (lead decision 2): the PnP manager's resource assignment.
    def pnp_resources(self, sanitizers):
        OUT.mkdir(parents=True, exist_ok=True)
        binary = OUT / ('pnp-resources-' + sanitizers.replace(',', '-'))
        subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                        '-fsanitize=' + sanitizers, '-fno-sanitize-recover=all', '-I.', '-Isrc/kernel/include',
                        'src/kernel/ndis/pnp_resources.c', 'tests/host/ndis/pnp_resources_test.c',
                        '-o', str(binary)], cwd=ROOT, check=True)
        result = subprocess.run([binary], cwd=ROOT, capture_output=True, text=True, timeout=30)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn('PASS round 26 PnP resource assignment', result.stdout)

    def test_pnp_resources_undefined(self): self.pnp_resources('undefined')
    def test_pnp_resources_sanitizers(self): self.pnp_resources('address,undefined')

    # fx-ndis round 29 (lead decision 1): the protocol / intermediate-driver binding engine.
    def binding(self, sanitizers):
        OUT.mkdir(parents=True, exist_ok=True)
        binary = OUT / ('binding-' + sanitizers.replace(',', '-'))
        subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                        '-fsanitize=' + sanitizers, '-fno-sanitize-recover=all', '-I.', '-Isrc/kernel/include',
                        'src/kernel/ndis/binding.c', 'tests/host/ndis/binding_test.c',
                        '-o', str(binary)], cwd=ROOT, check=True)
        result = subprocess.run([binary], cwd=ROOT, capture_output=True, text=True, timeout=60,
                                env=dict(os.environ, ASAN_OPTIONS='detect_leaks=1'))
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        for line in ('PASS round 29 binding engine core', 'PASS round 29 pended binds',
                     'PASS round 29 binding containment'):
            self.assertIn(line, result.stdout)

    def test_binding_undefined(self): self.binding('undefined')
    def test_binding_sanitizers(self): self.binding('address,undefined')

if __name__ == '__main__': unittest.main()
