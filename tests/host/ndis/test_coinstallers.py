"""fx-ndis round 13: device co-installers. SetupAPI's DIF sequence (apps/ndhelper/dif.c),
ndhelper.exe's command line, and Device Manager's capture/helper/END run with its aborts."""
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]
OUT = ROOT / 'build/host/ndis/coinstallers'
FLAGS = ['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
         '-fsanitize=address,undefined', '-fno-sanitize-recover=all', '-I.', '-Isrc/kernel/include']


class CoinstallerTests(unittest.TestCase):
    def run_binary(self, binary, *args):
        result = subprocess.run([binary, *args], cwd=ROOT, capture_output=True, text=True, timeout=120,
                                env=dict(os.environ, ASAN_OPTIONS='detect_leaks=1'))
        self.assertEqual(result.returncode, 0, result.stdout[-4000:] + result.stderr[-4000:])
        print(result.stdout.strip())
        return result.stdout

    def test_dif_sequence(self):
        OUT.mkdir(parents=True, exist_ok=True)
        binary = OUT / 'dif'
        subprocess.run([*FLAGS, 'apps/ndhelper/dif.c', 'tests/host/ndis/dif_test.c', '-o', str(binary)],
                       cwd=ROOT, check=True)
        self.assertIn('PASS fx-ndis round 13 DIF sequence', self.run_binary(binary))

    def test_netcfg_notify(self):
        # fx-ndis round 31: the INetCfg object model, the notify object's run,
        # the component list and the notify command lines.
        OUT.mkdir(parents=True, exist_ok=True)
        binary = OUT / 'netcfg'
        subprocess.run([*FLAGS, 'apps/ndhelper/netcfg.c', 'apps/ndhelper/netcfg_list.c', 'apps/ndhelper/command.c',
                        'tests/host/ndis/netcfg_test.c', '-o', str(binary)], cwd=ROOT, check=True)
        output = self.run_binary(binary)
        self.assertIn('PASS fx-ndis round 31 netcfg notify object', output)
        # fx-ndis round 32: RaisePropertyUi / Properties, SelectAndInstall, a virtual adapter's removal.
        self.assertIn('PASS fx-ndis round 32 property UI, SelectAndInstall and component removal', output)
        # fx-ndis round 32 (agent I): RaisePropertyUi on another component's own notify object, list v2.
        self.assertIn("PASS fx-ndis round 32 RaisePropertyUi on another component's notify object, component list v2", output)
        # fx-ndis round 33 (agent D): the settings' owner and SelectAndInstall's Have Disk.
        self.assertIn("PASS fx-ndis round 33 settings owner around another component's notify object, Have Disk request and answer", output)

    def test_device_manager_run(self):
        OUT.mkdir(parents=True, exist_ok=True)
        binary = OUT / 'run'
        subprocess.run([*FLAGS, 'apps/control/driver_pack.c', 'apps/control/driver_pack_io.c',
                        'apps/control/driver_pack_coinst.c', 'apps/control/registry_bytes.c',
                        'apps/ndhelper/command.c', 'apps/ndhelper/netcfg.c', 'apps/ndhelper/netcfg_list.c', 'src/kernel/ndis/package.c', 'src/kernel/lib/sha256.c',
                        'tests/host/ndis/coinstall_run_test.c', '-o', str(binary)], cwd=ROOT, check=True)
        with tempfile.TemporaryDirectory(dir=OUT) as temp:
            output = self.run_binary(binary, temp)
            self.assertIn('PASS fx-ndis round 13 co-installer run', output)
            self.assertIn('PASS fx-ndis round 31 notify object run', output)
            # fx-ndis round 32: reconfiguration (Properties, a virtual adapter's removal).
            self.assertIn('PASS fx-ndis round 32 reconfiguration run', output)
            # fx-ndis round 32 (agent I): other components' notify objects (N lines), the paged binding choice.
            self.assertIn("PASS fx-ndis round 32 another component's notify object listed", output)
            self.assertIn("PASS fx-ndis round 33 network component choices in list boxes", output)
            self.assertIn("PASS fx-ndis round 33 Have Disk inside SelectAndInstall", output)


if __name__ == '__main__':
    unittest.main()
