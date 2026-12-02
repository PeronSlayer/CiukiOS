"""Joined package destination queues on the real SYSTEM/FAT transaction.

Separate runner: expanded crash cuts retain the existing 300-second bound.
"""
import importlib.util
from pathlib import Path
import subprocess
import unittest

HERE = Path(__file__).resolve().parent
spec = importlib.util.spec_from_file_location('h16_companion', HERE/'test_system_services.py')
h16 = importlib.util.module_from_spec(spec)
spec.loader.exec_module(h16)
FAT = h16.OUT/'fat-ndis-companion'


class NdisCompanionTests(unittest.TestCase):
    def test_destination_queues(self):
        program, env = h16.build('system_services_companion', FAT)
        result = subprocess.run([str(program), str(FAT/'fat32.img'), str(FAT/'fat16.img'), 'ndis-companion'],
                                env=env, capture_output=True, text=True, timeout=300)
        self.assertEqual(result.returncode, 0, result.stdout+result.stderr)
        self.assertIn('fresh companion with destination files installed atomically', result.stdout)
        print(result.stdout, end='')
