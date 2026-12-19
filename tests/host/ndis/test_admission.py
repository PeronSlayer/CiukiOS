"""fx-ndis functional admission. No vendor payload or H1 execution."""
import os
from pathlib import Path
import subprocess
import unittest
ROOT = Path(__file__).resolve().parents[3]
OUT = ROOT / 'build/host/ndis/admission'

class AdmissionTests(unittest.TestCase):
    def test_installed_lifecycle(self):
        OUT.mkdir(parents=True, exist_ok=True)
        binary = OUT / 'installed'
        subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                        '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                        '-ffunction-sections', '-fdata-sections', '-Wl,--gc-sections',
                        '-I.', '-Isrc/kernel/include', 'tests/host/ndis/installed_test.c',
                        # fx-ndis round 14: the v8 builder for its variable-length record case
                        'src/kernel/ndis/package.c', 'src/kernel/lib/sha256.c', 'src/kernel/ndis/isa_cm.c',
                        'src/kernel/ndis/channel.c', 'src/kernel/ndis/packet_ring.c', 'src/kernel/ndis/probe.c',
                        'apps/control/driver_pack.c', 'apps/control/driver_pack_io.c',
                        '-o', str(binary)], cwd=ROOT, check=True)
        result = subprocess.run([binary], cwd=ROOT, capture_output=True, text=True, timeout=60)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn('PASS round 26 bus packages', result.stdout)
        self.assertIn('PASS round 32 children tree', result.stdout)   # fx-ndis round 32: recursive buses
        # fx-ndis round 30 (Intel ANS stage (b)): the protocol driver in its adapter's host.
        self.assertIn('PASS round 30 protocol in the adapter', result.stdout)
        self.assertIn('PASS round 31 protocols per host', result.stdout)
        # fx-ndis round 32 (hot binding).
        self.assertIn('PASS round 32 hot binding in the installed worker', result.stdout)
        # fx-ndis round 32 (teams, round 31 lead decision 1).
        self.assertIn('PASS round 32 teams in the installed worker', result.stdout)
        # fx-ndis round 33 (lead decisions 2 and 7): a component leaves before its files are deleted.
        self.assertIn('PASS round 33 component release before file deletion', result.stdout)
        self.assertIn('PASS round 33 devnode bus package replaced in place', result.stdout)   # agent B (decision 3c)
        self.assertIn('PASS round 33 network child restarted alone in the installed worker', result.stdout)   # agent B
        self.assertIn('PASS round 32 teams regrouped while running', result.stdout)   # agent H
        self.assertIn('PASS round 33 mixed-driver teams in the installed worker', result.stdout)   # round 33 (agent C)
        self.assertIn('PASS round 33 team prepare', result.stdout)   # round 33 (agent C, lead item 2)

    def model(self, sanitizer):
        OUT.mkdir(parents=True, exist_ok=True)
        binary = OUT / ('activation-' + sanitizer.replace(',', '-'))
        command = ['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                   '-fsanitize=' + sanitizer, '-fno-sanitize-recover=all', '-I.', '-Isrc/kernel/include',
                   'src/kernel/ndis/activation.c', 'src/kernel/ndis/package.c', 'src/kernel/ndis/probe.c',
                   'src/kernel/lib/sha256.c', 'tests/host/ndis/activation_test.c', '-o', str(binary)]
        subprocess.run(command, cwd=ROOT, check=True)
        env = dict(os.environ)
        env.setdefault('ASAN_OPTIONS', 'detect_leaks=1')
        result = subprocess.run([binary], cwd=ROOT, env=env, capture_output=True, text=True, timeout=30)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        print(result.stdout.strip())

    def test_runtime_hardware_description(self):
        OUT.mkdir(parents=True, exist_ok=True)
        binary = OUT/'hardware'
        subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                        '-fsanitize=undefined', '-fno-sanitize-recover=all', '-I.', '-Isrc/kernel/include',
                        'src/kernel/ndis/profiles.c', 'tests/host/ndis/hardware_test.c', '-o', str(binary)], cwd=ROOT, check=True)
        subprocess.run([binary], cwd=ROOT, check=True)

    def test_activation_undefined(self): self.model('undefined')
    def test_activation_sanitizers(self): self.model('address,undefined')

if __name__ == '__main__': unittest.main()
