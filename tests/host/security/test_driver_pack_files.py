"""H16 driver-pack destination files (fx-ndis rounds 11-12), split from
test_system_services.py so each runner stays under its 300 s limit (lead
decision 4, round 12). The same production SYSTEM service, call-99 adapter
and FAT/VFS program as H16, run in its "driver-pack-files" mode: CopyFiles/
DelFiles/DelService through the real transaction, every durable cut, every
interrupted rename of an install, update, removal and rollback, originals
kept by rename, Windows long destination names, and DelService STOPSERVICE.
"""
import importlib.util
from pathlib import Path
import subprocess
import unittest

HERE = Path(__file__).resolve().parent
_spec = importlib.util.spec_from_file_location('h16_system_services', HERE / 'test_system_services.py')
h16 = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(h16)
FAT = h16.OUT / 'fat-driver-pack-files'   # a private fixture set


class DriverPackFilesTests(unittest.TestCase):
    def test_driver_pack_files(self):
        program, env = h16.build('system_services_files', FAT)
        result = subprocess.run([str(program), str(FAT / 'fat32.img'), str(FAT / 'fat16.img'), 'driver-pack-files'],
                                env=env, capture_output=True, text=True, timeout=300)
        print(result.stdout, end='')
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn('fx-ndis round 11 H16 driver pack destination files:', result.stdout)
        self.assertIn('fx-ndis round 12 H16 driver pack files:', result.stdout)
        self.assertIn('fx-ndis round 18 H16 driver pack files outside the Windows folder:', result.stdout)
        self.assertIn('fx-ndis round 19 H16 driver pack files on another volume:', result.stdout)
        self.assertIn('fx-ndis round 21 H16 driver pack written configuration:', result.stdout)
        self.assertIn('fx-ndis round 22 H16 driver update keeps the written configuration:', result.stdout)
        self.assertIn('fx-ndis round 28 H16 driver pack class files:', result.stdout)
        self.assertIn('fx-ndis round 30 H16 driver pack RenFiles and INI edits:', result.stdout)
        self.assertIn('fx-ndis round 32 H16 driver pack exact removal:', result.stdout)
        # fx-ndis round 33 (lead decisions 2 and 7): a component leaves the running hosts before its files go.
        self.assertIn('fx-ndis round 33 H16 component release before file deletion:', result.stdout)
        self.assertIn('H16 driver pack destination files runner: checks=', result.stdout)


if __name__ == '__main__':
    unittest.main()
