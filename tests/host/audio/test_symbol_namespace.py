"""Unreadable foreign files must not weaken mandatory audio evidence."""
import subprocess
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

from tests.host.audio.symbol_namespace import defined_symbols


class SymbolNamespaceTests(unittest.TestCase):
    def result(self, status=0, text=''):
        return subprocess.CompletedProcess(['nm'], status, text, 'unreadable')

    def test_own_failure_is_fatal_even_with_partial_output(self):
        with patch('tests.host.audio.symbol_namespace.subprocess.run',
                   return_value=self.result(1, '0000 T partial\n')):
            with self.assertRaises(subprocess.CalledProcessError):
                defined_symbols(['own.o'])

    def test_foreign_failure_counted_and_partial_output_discarded(self):
        with patch('tests.host.audio.symbol_namespace.subprocess.run', side_effect=[
                self.result(1, '0000 T partial\n'),
                self.result(0, '0000 T exported\n')]):
            symbols, skipped = defined_symbols(['scratch.o', 'other.o'], foreign=True)
        self.assertEqual(dict(symbols), {'exported': ['other.o']})
        self.assertEqual(skipped, 1)

    def test_strong_duplicates_kept_weak_and_undefined_excluded(self):
        text = '0000 T duplicate\n0000 W weak\n0000 V weak_object\n U missing\n'
        with patch('tests.host.audio.symbol_namespace.subprocess.run',
                   return_value=self.result(0, text)) as run:
            symbols, skipped = defined_symbols(['first.o', 'second.a'])
        self.assertEqual(dict(symbols), {'duplicate': ['first.o', 'second.a']})
        self.assertEqual(skipped, 0)
        self.assertEqual(run.call_args.args[0], ['nm', '-g', '--defined-only', 'second.a'])

    def test_real_object_archive_and_unreadable_scratch_files(self):
        with tempfile.TemporaryDirectory(prefix='ciuki-audio-nm-') as tmp:
            root = Path(tmp)
            obj, archive = root/'valid.o', root/'valid.a'
            subprocess.run(['clang', '-x', 'c', '-c', '-o', str(obj), '-'],
                           input='int audio_namespace_export(void) { return 0; }\n',
                           text=True, check=True)
            subprocess.run(['ar', 'rcs', str(archive), str(obj)], check=True)
            empty, corrupt = root/'empty.o', root/'unsupported.o'
            empty.touch()
            corrupt.write_bytes(b'not a supported object format\n')
            symbols, skipped = defined_symbols([obj, archive, empty, corrupt], foreign=True)
            self.assertEqual(dict(symbols), {'audio_namespace_export': [str(obj), str(archive)]})
            self.assertEqual(skipped, 2)
            for path in (empty, corrupt, root/'missing.o'):
                with self.subTest(path=path), self.assertRaises(subprocess.CalledProcessError):
                    defined_symbols([path])


if __name__ == '__main__':
    unittest.main()
