"""fx-inst-shellreboot: the census reads the audited shell/restart/system calls from an H1 trace.

  nice -n 19 python3 -B -m unittest tests.host.win32.installers.test_census_shell
"""
# SPDX-License-Identifier: LGPL-2.1-or-later
from pathlib import Path
import re
import unittest

from . import census

ROOT = Path(__file__).resolve().parents[4]


def file_reply(action, path='', status=0):
    return ('reply', 7, 'kind=1 size=80 cap=80 op=0x109 action=%d' % action, status, 0,
            ' path=%r' % path if path else '')


def registry_reply(op, path='', name='', status=0):
    return ('reply', 7, 'kind=2 size=60 cap=64 registry_op=%d' % op, status, 0,
            ' key=0x80000002 path=%r name=%r' % (path, name))


class ShellFactsTests(unittest.TestCase):
    def test_constants_follow_the_kernel_and_server_headers(self):
        core = (ROOT / 'src/kernel/include/ciuki/w32_core.h').read_text()
        names = re.search(r'enum w32_file_action \{(.*?)\};', core, re.S).group(1)
        order = [n.strip().split('=')[0].strip() for n in re.sub(r'/\*.*?\*/', '', names, flags=re.S).split(',') if n.strip()]
        self.assertEqual(order.index('W32_F_OPEN') + 1, census.FILE_OPEN)
        self.assertEqual(order.index('W32_F_MOVE') + 1, census.FILE_MOVE)
        self.assertEqual(order.index('W32_F_MKDIR') + 1, census.FILE_MKDIR)
        self.assertEqual(order.index('W32_F_DISK') + 1, census.FILE_DISK)
        server = (ROOT / 'sdk/win32/include/w32/server.h').read_text()
        self.assertIn('W32R_PROGMAN_EXECUTE = 0x%x' % census.PROGMAN_EXECUTE, server)
        self.assertIn('W32R_PROGMAN_REQUEST', server)
        self.assertIn('W32R_PROGMAN_OPEN', server)
        enum = re.search(r'enum w32r_op \{(.*?)W32R_PROFILE_ACQUIRE', server, re.S).group(1)
        ops = [n.strip() for n in enum.split(',') if n.strip()]
        self.assertEqual(ops.index('W32R_SHUTDOWN') + 1 if 'W32R_OPEN = 1' in ops[0] else -1, census.SHUTDOWN_REQUEST)

    def test_counts_every_audited_call_once(self):
        key = 'Software\\Microsoft\\Windows\\CurrentVersion\\'
        trace = [
            file_reply(census.FILE_DISK, 'C:\\'), file_reply(census.FILE_DISK, 'D:\\'),
            file_reply(census.FILE_OPEN, 'C:\\WINDOWS\\WININIT.INI'),
            file_reply(census.FILE_OPEN, 'D:\\AUTORUN.INF'),
            file_reply(census.FILE_MKDIR, 'C:\\WINDOWS\\Start Menu\\Programs\\Game'),
            file_reply(census.FILE_OPEN, 'C:\\WINDOWS\\Start Menu\\Programs\\Game\\Play.lnk'),
            file_reply(census.FILE_OPEN, 'C:\\WINDOWS\\Start Menu\\Programs\\Game\\Play.lnk'),   # one link
            registry_reply(census.PROGMAN_OPEN), registry_reply(census.PROGMAN_EXECUTE),
            registry_reply(census.PROGMAN_EXECUTE), registry_reply(census.PROGMAN_REQUEST),
            registry_reply(census.REGISTRY_CREATE, key + 'Uninstall\\Game'),
            registry_reply(census.REGISTRY_SET, '', 'DisplayName'),
            registry_reply(census.REGISTRY_SET, '', 'UninstallString'),
            registry_reply(census.REGISTRY_SET, '', 'Other'),
            registry_reply(census.REGISTRY_OPEN, key + 'SharedDLLs', 'C:\\WINDOWS\\SYSTEM\\X.DLL'),
            registry_reply(census.REGISTRY_CREATE, key + 'RunOnce'),
            registry_reply(census.REGISTRY_CREATE, key + 'RunOnceEx\\0001', ''),
            registry_reply(census.REGISTRY_OPEN, key + 'Fonts'),
            registry_reply(census.SHUTDOWN_REQUEST),
        ]
        facts = census.shell_facts(trace)
        self.assertEqual(facts['disk_queries'], 2)
        self.assertEqual(facts['wininit_ini_requests'], 1)
        self.assertEqual(facts['autorun_inf_requests'], 1)
        self.assertEqual(facts['links'], 1)
        self.assertEqual(facts['start_menu_dirs'], 1)
        self.assertEqual(facts['progman'], {'open': 1, 'execute': 2, 'request': 1})
        self.assertEqual(facts['shutdown_requests'], 1)
        self.assertEqual(facts['uninstall_values'], ['displayname', 'uninstallstring'])
        self.assertEqual(facts['registry_keys'],
                         {'uninstall': 1, 'shared_dlls': 1, 'run_once': 1, 'run_once_ex': 1, 'fonts': 1})

    def test_refused_requests_and_foreign_events_are_not_counted(self):
        trace = [file_reply(census.FILE_DISK, 'C:\\', status=-5), ('spawn', 'x', 1), ('open', 'C:\\a', 3),
                 registry_reply(census.PROGMAN_EXECUTE, status=-22)]
        facts = census.shell_facts(trace)
        self.assertEqual((facts['disk_queries'], facts['progman']['execute']), (0, 0))

    def test_every_result_row_reports_the_facts(self):
        self.assertIn("result['shell'] = shell_facts(", (ROOT / 'tests/host/win32/installers/census.py').read_text())


if __name__ == '__main__':
    unittest.main()
