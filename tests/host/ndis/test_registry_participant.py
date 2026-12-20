"""SYSTEM broker participant against production registry slots; no H1 or drivers."""
import os
from pathlib import Path
import subprocess
import unittest

ROOT = Path(__file__).resolve().parents[3]
OUT = ROOT / 'build/host/ndis/registry-participant'


class RegistryParticipantTests(unittest.TestCase):
    def test_live_hives_and_ownership(self):
        OUT.mkdir(parents=True, exist_ok=True)
        sources = ['tests/host/ndis/registry_participant_test.c', 'apps/registry/driver_pack.c',
                   'apps/registry/driver_pack_checkpoint.c', 'apps/registry/driver_pack_capture.c',
                   'apps/control/driver_pack.c',
                   'apps/registry/broker.c', 'apps/w32srv/registry.c', 'apps/w32srv/storage.c',
                   'apps/w32srv/defaults.c', 'apps/w32srv/directory.c', 'sdk/libreg/registry.c',
                   'sdk/libreg/transport.c', 'src/kernel/ndis/reg_effects.c',
                   'src/kernel/ndis/package.c', 'src/kernel/lib/sha256.c']
        command = ['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                   '-ffunction-sections', '-fdata-sections', '-Wl,--gc-sections',
                   '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                   '-I.', '-Isrc/kernel/include', '-Isdk/win32/include',
                   *['-Wl,--wrap='+s for s in ('malloc', 'calloc', 'realloc', 'free', 'strdup')],
                   *sources, '-o', str(OUT/'participant')]
        subprocess.run(command, cwd=ROOT, check=True)
        result = subprocess.run([OUT/'participant'], cwd=ROOT, env=dict(os.environ),
                                capture_output=True, text=True, timeout=300)
        print(result.stdout, end='')
        self.assertEqual(result.returncode, 0, result.stdout+result.stderr)
        self.assertIn('PASS SYSTEM registry participant', result.stdout)
        self.assertIn('PASS fx-ndis round 31 notify-object capture', result.stdout)
        # fx-ndis round 32: the reconfiguration capture (Properties, a virtual adapter's removal).
        self.assertIn('PASS fx-ndis round 32 reconfiguration capture', result.stdout)
        self.assertIn('PASS fx-ndis round 33 settings recorded under their owner', result.stdout)
        self.assertIn('PASS fx-ndis round 34 non-PCI helper identity', result.stdout)


if __name__ == '__main__':
    unittest.main()
