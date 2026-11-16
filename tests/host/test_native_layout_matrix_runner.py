"""Saved-run controls, without running the expensive FAT cut matrices."""
import contextlib
import importlib.util
import io
import json
import os
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[2]
spec = importlib.util.spec_from_file_location('layout_matrices', ROOT / 'scripts/test/native_layout_matrices.py')
runner = importlib.util.module_from_spec(spec)
spec.loader.exec_module(runner)


class MatrixRunnerTests(unittest.TestCase):
    def setUp(self):
        (ROOT / 'build/host').mkdir(parents=True, exist_ok=True)
        self.temp = tempfile.TemporaryDirectory(dir=ROOT / 'build/host')
        self.addCleanup(self.temp.cleanup)
        self.work = Path(self.temp.name)
        self.program = self.work / 'fake-matrix'
        self.program.write_text('''#!/usr/bin/env python3
import os, pathlib, sys
assert os.environ['NLX_SAMPLE'] == '1'
assert not any(k in os.environ for k in ('NLX_COUNT', 'NLX_ONLY', 'NLX_CUT', 'NLX_KEEP'))
point = pathlib.Path(os.environ['NLX_CHECKPOINT'])
first = int(os.environ['NLX_FROM'])
if 'NLX_LIMIT' in os.environ:
    assert first == 1
    point.write_text('10\\n')
    print('PAUSED\\tverified=1\\tevent=10')
    sys.exit(75)
assert first == 11
print('MATRIX\\tevents=20\\tcuts=5\\trecuts=1\\tresult=1')
''')
        self.program.chmod(0o700)
        image = self.work / 'pristine'
        image.write_bytes(b'unchanged fixture')
        accounts = self.work / 'accounts'
        accounts.write_text('test')
        files = dict(program=str(self.program), accounts=str(accounts), forward=str(image), rollback=str(image))
        self.state = dict(version=1, sources=runner.sources(), files=files,
                          hashes={k: runner.digest(Path(v)) for k, v in files.items()}, done=[], wall_seconds={})
        runner.save(self.work / 'state.json', self.state)

    def run_saved(self, *args):
        argv = ['native_layout_matrices.py', '--work', str(self.work), '--phase', 'forward', *args]
        with patch('sys.argv', argv), contextlib.redirect_stdout(io.StringIO()):
            return runner.main()

    def test_verified_cut_resumes_without_marking_partial_run_complete(self):
        with patch.dict(os.environ, NLX_ONLY='999', NLX_SAMPLE='50', NLX_COUNT='1', NLX_CUT='5', NLX_KEEP='/invalid'):
            self.assertEqual(self.run_saved('--stop-after', '1'), 75)
            partial = json.loads((self.work / 'state.json').read_text())
            self.assertEqual(partial['done'], [])
            self.assertEqual((self.work / 'forward.checkpoint').read_text(), '10\n')
            self.assertEqual(self.run_saved(), 0)
        complete = json.loads((self.work / 'state.json').read_text())
        self.assertEqual(complete['done'], ['forward'])
        self.assertIn('MATRIX\t', complete['results']['forward'])
        self.assertFalse((self.work / 'running.img').exists())

    def test_changed_sources_cannot_reuse_evidence(self):
        with patch.object(runner, 'sources', return_value={}):
            with self.assertRaisesRegex(RuntimeError, 'Sources changed'):
                self.run_saved()

    def test_changed_fixture_cannot_reuse_evidence(self):
        Path(self.state['files']['forward']).write_bytes(b'changed')
        with self.assertRaisesRegex(RuntimeError, 'fixture or harness changed'):
            self.run_saved()

    def test_success_without_matrix_record_is_not_completion(self):
        self.program.write_text('#!/usr/bin/env python3\n')
        self.state['hashes']['program'] = runner.digest(self.program)
        runner.save(self.work / 'state.json', self.state)
        self.assertEqual(self.run_saved(), 1)
        self.assertEqual(json.loads((self.work / 'state.json').read_text())['done'], [])


if __name__ == '__main__':
    unittest.main()
