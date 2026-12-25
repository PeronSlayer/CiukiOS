"""fx-cfgloss: host checks of the candidate restart suite, its fixture and its staging."""
from contextlib import contextmanager
import copy
import hashlib
import json
from pathlib import Path
import re
import sys
import tempfile
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'scripts/test'))
sys.path.insert(0, str(ROOT))
import acceptance
import cfgloss_fixture
import dos_games
from scripts.win32 import census


class CandidateTests(unittest.TestCase):
    def setUp(self):
        self.case = json.loads((ROOT / 'tests/suites/fx-cfgloss.json').read_text())['cases'][0]
        scratch = ROOT / 'build/host/cfgloss-acceptance'
        scratch.mkdir(parents=True, exist_ok=True)
        self.temp = tempfile.TemporaryDirectory(dir=scratch)
        self.addCleanup(self.temp.cleanup)
        self.directory = Path(self.temp.name)

    def test_candidate_validates_and_is_separate(self):
        acceptance.validate_case(self.case)
        ids = {c['id'] for c in json.loads((ROOT / 'tests/suites/acc-t23.json').read_text())['cases']}
        self.assertNotIn(self.case['id'], ids)
        for value in (False, 'yes'):
            bad = copy.deepcopy(self.case)
            bad['cfgloss'] = value
            with self.assertRaises(acceptance.res.Refusal):
                acceptance.validate_case(bad)
        bad = copy.deepcopy(self.case)
        bad['profile'] = 'qemu-e500'
        with self.assertRaises(acceptance.res.Refusal):
            acceptance.validate_case(bad)

    def test_three_boots_two_restart_paths(self):
        steps = acceptance.expand_steps(self.case['steps'])
        runs = [a['text'] for s in steps for a in s.get('actions', []) if 'text' in a and 'CFGLOSS' in a['text']]
        self.assertEqual(runs, ['C:\\CFGLOSS\\CFGLOSS.EXE W', 'C:\\CFGLOSS\\CFGLOSS.EXE V', 'C:\\CFGLOSS\\CFGLOSS.EXE F'])
        self.assertEqual([s['name'] for s in steps if s.get('arm') == 'reset'], ['r1-restart', 't-restart'])
        self.assertEqual(self.case['resets'], 2)
        restart = next(s for s in steps if s['name'] == 'r1-restart')
        self.assertEqual(restart['actions'][0]['keys'], ['esc', 'esc', 'ctrl+esc', 'u'])
        command = next(s for s in steps if s['name'] == 't-restart')
        self.assertEqual(command['actions'][0]['text'], 'SHUTDOWN /R /T 0')
        exits = [s for s in steps if s['name'].endswith('-exit')]
        self.assertEqual(len(exits), 3)
        # Round 2: W ends abnormally (TerminateProcess with c0000005, handles
        # open), as hl.exe did after its config write; V and F exit with 0.
        self.assertEqual(exits[0]['name'], 'w-exit')
        self.assertIn('code=c0000005 reason=killed', exits[0]['wait'])
        self.assertIn('code=(?!c0000005 reason=killed )', exits[0]['fail'][0])
        for step in exits[1:]:
            self.assertIn('code=00000000 reason=normal', step['wait'])

    def test_fixture_constants_and_disk_oracle(self):
        source = cfgloss_fixture.SOURCE.read_text()
        defines = dict(re.findall(r'#define (FIRST_SIZE|HL_LINES|HL_LINE|SECOND_SIZE) (\d+)u', source))
        self.assertEqual(defines, {'FIRST_SIZE': '1779', 'HL_LINES': '115', 'HL_LINE': '24', 'SECOND_SIZE': '1779'})
        self.assertIn('#define HL_SIZE (HL_LINES * HL_LINE)', source)
        self.assertIn("(unsigned char)(' ' + (i + seed) % 90u)", source)
        rows = {r['path']: r for r in self.case['disk']['files']}
        second = cfgloss_fixture.pattern(1779, 3)
        self.assertEqual(rows['C:\\CFGLOSS\\valve\\config.cfg'],
                         {'path': 'C:\\CFGLOSS\\valve\\config.cfg', 'size': 1779, 'sha256': hashlib.sha256(second).hexdigest()})
        for name in ('empty.cfg', 'trunc.cfg'):
            self.assertEqual(rows['C:\\CFGLOSS\\valve\\' + name]['sha256'], hashlib.sha256(b'').hexdigest())
        absent = re.compile(self.case['disk']['absent'][0], re.I)
        for path in ('C:\\CFGLOSS\\nul', 'C:\\CFGLOSS\\NUL', 'C:\\CFGLOSS\\valve\\nul.cfg', 'C:\\CFGLOSS\\lpt1.txt', 'C:\\CFGLOSS\\COM9'):
            self.assertTrue(absent.match(path), path)
        for path in ('C:\\CFGLOSS\\valve\\config.cfg', 'C:\\CFGLOSS\\null', 'C:\\CFGLOSS\\com0', 'C:\\CFGLOSS\\lpt10', 'C:\\CFGLOSS\\anul.txt'):
            self.assertFalse(absent.match(path), path)

    def test_staging_builds_the_program_and_uses_only_the_overlay(self):
        owner = self

        class Host:
            @contextmanager
            def export_writable(self, overlay, directory, offset, size):
                owner.assertEqual((overlay, directory, offset, size), ('overlay', owner.directory, 512, 4096))
                yield 'volume'
        with patch.object(dos_games, 'partition', return_value=(512, 4096)), \
             patch.object(dos_games, 'copy_files', return_value=[{'sha256': 'recorded'}]) as copied:
            result = cfgloss_fixture.stage(Host(), 'image', 'overlay', self.directory, ROOT)
        self.assertEqual(result['files'], [{'sha256': 'recorded'}])
        volume, files, directory = copied.call_args.args
        self.assertEqual((volume, directory), ('volume', self.directory))
        self.assertEqual(set(files), {'/CFGLOSS/CFGLOSS.EXE', '/CFGLOSS/valve/config.cfg',
                                      '/CFGLOSS/valve/empty.cfg', '/CFGLOSS/valve/trunc.cfg'})
        self.assertEqual(files['/CFGLOSS/valve/config.cfg'], cfgloss_fixture.pattern(1779, 1))
        self.assertEqual(files['/CFGLOSS/valve/empty.cfg'], b'')
        self.assertEqual(files['/CFGLOSS/valve/trunc.cfg'], b'')
        program = files['/CFGLOSS/CFGLOSS.EXE']
        self.assertEqual(program[:2], b'MZ')
        imports = census.inspect(program)['imports']
        self.assertEqual([row['dll'].lower() for row in imports], ['kernel32.dll'])
        self.assertEqual(set(imports[0]['symbols']),
                         {'CloseHandle', 'CreateFileA', 'ExitProcess', 'FindClose', 'FindFirstFileA', 'FindNextFileA',
                          'GetCommandLineA', 'GetCurrentProcess', 'GetFileType', 'GetLastError', 'ReadFile',
                          'TerminateProcess', 'WriteFile'})
        # Every import is a kernel32 export of this tree's built system DLL, when it is present.
        dll = ROOT / 'build/apps/win32/kernel32.dll'
        if dll.exists():
            exports = {n for row in census.inspect(dll.read_bytes())['exports'] for n in row['names']}
            self.assertFalse(set(imports[0]['symbols']) - exports)


if __name__ == '__main__':
    unittest.main()
