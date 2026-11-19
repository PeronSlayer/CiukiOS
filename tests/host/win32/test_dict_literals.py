"""fx-gap61 G7: no dict literal of the Win32 build scripts or installer tests repeats a key.

A repeated constant key in one dict literal is silently resolved to the last value. The merge of two lanes
left `MEDIA_STUBS` of scripts/win32/upper_dlls.py with two 'urlmon.dll' entries: the first (the IE4 security and
zone manager factories Ghost Installer's GIShell.exe imports) vanished and the Ghost installer stopped at its first
window. This scans the scripts and the installer tests for the whole class.

  nice -n 19 python3 -B -m unittest tests.host.win32.test_dict_literals
"""
# SPDX-License-Identifier: LGPL-2.1-or-later
import ast
from pathlib import Path
import unittest

ROOT = Path(__file__).resolve().parents[3]
FOLDERS = ('scripts/win32', 'scripts/test', 'tests/host/win32/installers')


def duplicates(path):
    tree = ast.parse(path.read_text(), str(path))
    found = []
    for node in ast.walk(tree):
        if not isinstance(node, ast.Dict):
            continue
        seen = {}
        for key in node.keys:
            if isinstance(key, ast.Constant):
                if key.value in seen:
                    found.append('%s:%d duplicate key %r (first at line %d)' % (
                        path.relative_to(ROOT), key.lineno, key.value, seen[key.value]))
                seen[key.value] = key.lineno
    return found


class DictLiteralTests(unittest.TestCase):
    def test_no_dict_literal_repeats_a_constant_key(self):
        found = []
        for folder in FOLDERS:
            for path in sorted((ROOT / folder).glob('*.py')):
                found += duplicates(path)
        self.assertEqual(found, [], '\n'.join(found))

    def test_the_urlmon_stub_keeps_the_entries_of_every_lane(self):
        import sys
        sys.path.insert(0, str(ROOT))
        from scripts.win32 import upper_dlls
        self.assertGreaterEqual(set(upper_dlls.MEDIA_STUBS['urlmon.dll']),
                                {'CoInternetCreateSecurityManager', 'CoInternetCreateZoneManager',
                                 'HlinkSimpleNavigateToMoniker', 'RegisterBindStatusCallback'})


if __name__ == '__main__':
    unittest.main()
