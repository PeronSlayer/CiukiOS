"""fx-sshcmd 7.3: ciuki_deploy.py makes its upload folder with cmd's MD.

An SSH session runs the command prompt (docs/design/ssh-admin.md D2), whose MD
answers an existing folder with cmd.exe's text and ERRORLEVEL 1: the script
treats that as done. Against the old remote shell (no MD: exit 127) it falls
back to the former `mkdir -p`. No network connection is made.
"""
from pathlib import Path
import subprocess
import sys
import types
import unittest

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'scripts'))
import ciuki_deploy as deploy


def fake(answers):
    sent = []
    def ssh(command, timeout=120, check=True):
        sent.append(command)
        code, out = answers.get(command.split()[0], (127, ''))
        return subprocess.CompletedProcess(command, code, out, '')
    return sent, ssh


class DeployFolderTests(unittest.TestCase):
    def deployer(self, answers):
        d = deploy.Deploy.__new__(deploy.Deploy)
        d.args = types.SimpleNamespace(remote_dir='/Documents/Updates')
        sent, d.ssh = fake(answers)
        return d, sent

    def test_new_folder(self):
        d, sent = self.deployer({'MD': (0, '')})
        self.assertTrue(d.make_remote_dir('/Documents/Updates'))
        self.assertEqual(sent, ['MD "/Documents/Updates"'])

    def test_existing_folder_is_success(self):
        d, sent = self.deployer({'MD': (1, 'A subdirectory or file /Documents/Updates already exists.\r\n')})
        self.assertTrue(d.make_remote_dir('/Documents/Updates'))
        self.assertEqual(sent, ['MD "/Documents/Updates"'])

    def test_old_remote_shell(self):
        d, sent = self.deployer({})   # every command: 127, as the old ciuki-shell answered
        self.assertFalse(d.make_remote_dir('/Documents/Updates'))
        self.assertEqual(sent, ['MD "/Documents/Updates"', 'mkdir -p /Documents/Updates'])

    def test_other_failure_does_not_fall_back(self):
        d, sent = self.deployer({'MD': (126, 'MD: Permission denied (error 13)\r\n')})
        self.assertFalse(d.make_remote_dir('/Documents/Updates'))
        self.assertEqual(sent, ['MD "/Documents/Updates"'])


if __name__ == '__main__':
    unittest.main()
