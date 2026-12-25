"""Host checks of the candidate recipe, staging and early-close detection."""
from contextlib import contextmanager
import copy
import json
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'scripts/test'))
import acceptance
import dos_batchpause
import dos_games


class CandidateTests(unittest.TestCase):
    def setUp(self):
        self.case = json.loads((ROOT / 'tests/suites/fx-batchpause.json').read_text())['cases'][0]
        self.scratch = ROOT / 'build/host/batchpause-acceptance'
        self.scratch.mkdir(parents=True, exist_ok=True)
        self.temp = tempfile.TemporaryDirectory(dir=self.scratch)
        self.addCleanup(self.temp.cleanup)
        self.directory = Path(self.temp.name)

    def test_candidate_validates_and_is_separate(self):
        acceptance.validate_case(self.case)
        ids = {c['id'] for c in json.loads((ROOT / 'tests/suites/acc-t23.json').read_text())['cases']}
        self.assertNotIn(self.case['id'], ids)
        for value in (False, 'yes'):
            bad = copy.deepcopy(self.case)
            bad['dos_batchpause'] = value
            with self.assertRaises(acceptance.res.Refusal):
                acceptance.validate_case(bad)

    def test_staging_uses_only_the_overlay_and_records_fixture_hashes(self):
        owner = self
        class Host:
            @contextmanager
            def export_writable(self, overlay, directory, offset, size):
                owner.assertEqual((overlay, directory, offset, size), ('overlay', owner.directory, 512, 4096))
                yield 'volume'
        with patch.object(dos_games, 'partition', return_value=(512, 4096)), \
             patch.object(dos_games, 'copy_files', return_value=[{'sha256': 'recorded'}]) as copied:
            result = dos_batchpause.stage(Host(), 'image', 'overlay', self.directory, ROOT)
        self.assertEqual(result['files'], [{'sha256': 'recorded'}])
        volume, files, directory = copied.call_args.args
        self.assertEqual(volume, 'volume')
        self.assertEqual(directory, self.directory)
        batch = files['/SYSTEM/MEDIA/BPAUSE/G20RUN.BAT']
        self.assertTrue(batch.endswith(b'BPSTEP.COM P\r\nPAUSE\r\nBPSTEP.COM C\r\n'))
        self.assertNotIn(b'COMMAND /C', batch)
        program = files['/SYSTEM/MEDIA/BPAUSE/BPSTEP.COM']
        for marker in (b'BPAUSE PASS', b'BPCHOICE PASS', b'BPANSWER PASS'):
            self.assertIn(marker, program)
        self.assertIn(b'/Programs/dosbox', files['/Windows/Start Menu/Programs/Games/Trial.lnk'])

    def evaluate(self, early=None, duplicate=False, answer=True, waited=None):
        session = acceptance.Session(self.case, '00000000', self.directory, ROOT)
        session.vars.update(bp_vm='1', bp_gen='2')
        rows = ['launch', 'pause', 'choice', 'invalid-key', 'choice-key']
        if answer:
            rows.append('[dosproof] vm=1 gen=2 fixture=BPANSWER result=pass')
        returned = '[console] dosbox: program returned vm=1 generation=2 early=0'
        cleaned = '[dosvm] lifecycle stage=cleanup vm=1 generation=2 result=0 data_loss=0 retained=0'
        rows += [returned, cleaned]
        if duplicate:
            rows.append(returned)
        def record(kind):
            return returned if kind == 'return' else \
                '[dosproof] vm=1 gen=2 fixture=BPANSWER result=pass' if kind == 'answer' else cleaned
        if early:
            rows.insert(2, record(early))
        if waited:
            # During the 5 s wait after the invalid key: inside invalid-key's window (acceptance._next).
            rows.insert(rows.index('invalid-key') + 1, record(waited))
        for row in rows:
            session.parser.feed((row + '\n').encode())
        for row in session.state:
            if row['name'] == 'launch':
                row.update(status='pass', first_line=0, last_line=1)
            elif row['name'] == 'invalid-key':
                boundary = rows.index('invalid-key') + 1 + (1 if waited else 0)
                row.update(status='pass', first_line=rows.index('invalid-key'), last_line=boundary)
            elif row['name'] == 'choice-key':
                # A step's window holds the lines received until it finished (acceptance._next), so the
                # answer to the key falls inside it (run f1feef01: BPANSWER line 999, last_line 1001).
                start = rows.index('choice-key')
                answered = [i for i, r in enumerate(rows) if 'BPANSWER' in r and i > start]
                row.update(status='pass', first_line=start, last_line=answered[0] + 1 if answered else start + 1)
            elif row['name'] == 'desktop':
                row.update(status='pass', first_line=len(rows), last_line=len(rows))
        return {r['name']: r['status'] for r in session.evaluate()['assertions']}

    def test_close_after_answer_passes(self):
        self.assertEqual(set(self.evaluate().values()), {'pass'})

    def test_early_return_or_cleanup_fails(self):
        self.assertEqual(self.evaluate('return')['no-early-return'], 'fail')
        self.assertEqual(self.evaluate('cleanup')['no-early-cleanup'], 'fail')
        self.assertEqual(self.evaluate('answer')['no-early-answer'], 'fail')

    def test_record_during_invalid_key_wait_fails(self):
        self.assertEqual(self.evaluate(waited='return')['no-early-return'], 'fail')
        self.assertEqual(self.evaluate(waited='cleanup')['no-early-cleanup'], 'fail')
        self.assertEqual(self.evaluate(waited='answer')['no-early-answer'], 'fail')

    def test_duplicate_return_or_missing_answer_fails(self):
        self.assertEqual(self.evaluate(duplicate=True)['one-return'], 'fail')
        self.assertEqual(self.evaluate(answer=False)['one-answer'], 'fail')


if __name__ == '__main__':
    unittest.main()
