"""Unreadable foreign files must not weaken mandatory audio evidence."""
import os
import runpy
import subprocess
import sys
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

from tests.host.audio import symbol_namespace
from tests.host.audio.symbol_namespace import (defined_symbols, foreign_hits, foreign_objects,
                                               foreign_roots, own_object_filter)

ROOT = Path(__file__).resolve().parents[3]


def compile_object(path, *names):
    """A real ELF object whose strong globals are `names`."""
    source = ''.join(f'int {name}(void) {{ return 0; }}\n' for name in names)
    subprocess.run(['clang', '-x', 'c', '-c', '-o', str(path), '-'], input=source,
                   text=True, check=True)
    return path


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


class ForeignScanTests(unittest.TestCase):
    """fx-testfix: the bounded foreign scan used by every *_symbols.py."""

    def setUp(self):
        tmp = tempfile.TemporaryDirectory(prefix='ciuki-audio-foreign-')
        self.addCleanup(tmp.cleanup)
        self.tmp = Path(tmp.name)

    def test_batched_scan_reports_only_wanted_names_and_survives_unreadable_files(self):
        objects = [compile_object(self.tmp / f'o{i}.o', f'wanted_{i}', f'other_{i}') for i in range(5)]
        archive = self.tmp / 'lib.a'
        subprocess.run(['ar', 'rcs', str(archive), str(objects[0])], check=True)
        bad = self.tmp / 'bad.o'
        bad.write_bytes(b'not an object\n')
        with patch.object(symbol_namespace, 'BATCH_FILES', 3):
            hits, skipped = foreign_hits([*objects, archive, bad], {'wanted_0', 'wanted_4', 'absent'})
        self.assertEqual({k: sorted(v) for k, v in hits.items()},
                         {'wanted_0': sorted([str(objects[0]), str(archive)]), 'wanted_4': [str(objects[4])]})
        self.assertEqual(skipped, 1)

    def test_one_nm_call_per_batch(self):
        objects = [compile_object(self.tmp / f'o{i}.o', f'sym_{i}') for i in range(7)]
        real = subprocess.run
        calls = []

        def counting(command, *args, **kwargs):
            calls.append(command)
            return real(command, *args, **kwargs)
        with patch.object(symbol_namespace, 'BATCH_FILES', 4), \
             patch('tests.host.audio.symbol_namespace.subprocess.run', side_effect=counting):
            hits, skipped = foreign_hits(objects, {'sym_6'})
        self.assertEqual((dict(hits), skipped), ({'sym_6': [str(objects[6])]}, 0))
        self.assertEqual(len(calls), 2)  # 7 files, batches of 4: not one call per file

    def test_path_with_a_colon_is_still_scanned(self):
        odd = compile_object(self.tmp / 'a:b.o', 'colon_symbol')
        hits, skipped = foreign_hits([odd], {'colon_symbol'})
        self.assertEqual((dict(hits), skipped), ({'colon_symbol': [str(odd)]}, 0))

    def test_weak_and_undefined_do_not_collide(self):
        weak = self.tmp / 'weak.o'
        subprocess.run(['clang', '-x', 'c', '-c', '-o', str(weak), '-'], text=True, check=True,
                       input='__attribute__((weak)) int weak_name(void) { return 0; }\nint use(void);\n'
                             'int caller(void) { return use(); }\n')
        hits, skipped = foreign_hits([weak], {'weak_name', 'use'})
        self.assertEqual((dict(hits), skipped), ({}, 0))

    def test_own_filter_is_exact_not_a_prefix(self):
        is_own = own_object_filter('emu10k1', ['native', 'up_io'], extra_names=('emu10k1_test.o',))
        for name in ('emu10k1_native.o', 'emu10k1_native_i686.o', 'emu10k1_up_io.o', 'emu10k1_test.o'):
            self.assertTrue(is_own(self.tmp / 'x' / name), name)
        for name in ('emu10k1_intruder.o', 'emu10k1_native2.o', 'native.o', 'emu10k1_native.a'):
            self.assertFalse(is_own(self.tmp / name), name)

    def test_foreign_objects_skip_own_exclusions_and_dedupe_overlapping_roots(self):
        (self.tmp / 'host/sub').mkdir(parents=True)
        (self.tmp / 'host/mine').mkdir()
        keep = compile_object(self.tmp / 'host/sub/keep.o', 'keep')
        own = compile_object(self.tmp / 'host/sub/unit_native.o', 'own')
        compile_object(self.tmp / 'host/mine/scratch.o', 'scratch')
        found = foreign_objects([self.tmp / 'host', self.tmp / 'host/sub', self.tmp / 'missing'],
                                is_own=lambda path: path.name == own.name,
                                exclude_under=[self.tmp / 'host/mine'])
        self.assertEqual(found, [keep.resolve()])

    def test_roots_default_and_override(self):
        with patch.dict(os.environ):
            os.environ.pop(symbol_namespace.ROOTS_ENV, None)
            self.assertEqual(foreign_roots('/r', '/r/build/host/audioroute'),
                             [Path('/r/build/host/audioroute'), Path('/r/build/host'), Path('/r/build/f0/obj')])
            os.environ[symbol_namespace.ROOTS_ENV] = os.pathsep.join(['/a', '/b'])
            self.assertEqual(foreign_roots('/r', '/r/x'), [Path('/a'), Path('/b')])


SCRIPTS = {
    # script: (driver, own-object names, name of the own object, global prefix of an own symbol)
    'audioroute': ('audioroute', lambda out, stems: [out / f'{u}_i686.o' for u in
                   ('intel8x0', 'via82xx', 'services', 'codec', 'native')], 'audioroute_'),
    'emu10k1': ('emu10k1', None, 'emu10k1_'),
    'audiotrident': ('audiotrident', None, 'at_'),
    'crystal': ('crystal', None, 'crystal_'),
    'maestro3': ('maestro3', None, 'maestro3_'),
    'audiomore': ('audiomore', None, 'audiomore_'),
}


class ScriptCollisionTests(unittest.TestCase):
    """Each *_symbols.py passes with the canonical build's own objects around
    and fails when another unit defines one of its globals (the planted
    collision), without reading the real build tree (roots are overridden)."""

    def prepare(self, name):
        driver, fixed, symbol_prefix = SCRIPTS[name]
        recipe = runpy.run_path(str(ROOT / f'src/kernel/drivers/{driver}/build.py'))
        stems = [p.stem for p in recipe['sources']()] if 'sources' in recipe else list(recipe['UNITS'])
        tmp = tempfile.TemporaryDirectory(prefix=f'ciuki-{name}-sym-')
        self.addCleanup(tmp.cleanup)
        base = Path(tmp.name)
        out = base / 'out'
        out.mkdir()
        if fixed:
            own = fixed(out, stems)
        else:
            own = [out / f'{driver}_{stem}_i686.o' for stem in stems]
        symbols = []
        for index, path in enumerate(own):
            symbols.append(f'{symbol_prefix}stub_{index}')
            compile_object(path, symbols[-1])
        canonical = base / 'canonical'
        canonical.mkdir()
        # The canonical build's objects of the same units: same stems, same
        # symbols. They must not count as foreign.
        for stem, symbol in zip(stems if fixed is None else ['intel8x0', 'via82xx', 'services', 'codec', 'native'], symbols):
            compile_object(canonical / f'{driver}_{stem}.o', symbol)
        compile_object(canonical / 'unrelated.o', 'unrelated_kernel_symbol')
        return out, canonical, symbols

    def run_script(self, name, out, canonical):
        env = dict(os.environ, **{symbol_namespace.ROOTS_ENV: str(canonical)})
        return subprocess.run([sys.executable, '-B', str(ROOT / f'tests/host/audio/{name}_symbols.py'), str(out)],
                              env=env, text=True, capture_output=True, timeout=300, cwd=ROOT)

    def test_same_source_objects_are_not_foreign_and_a_planted_collision_fails(self):
        for name in SCRIPTS:
            with self.subTest(script=name):
                out, canonical, symbols = self.prepare(name)
                clean = self.run_script(name, out, canonical)
                self.assertEqual(clean.returncode, 0, clean.stdout + clean.stderr)
                self.assertIn('PASS', clean.stdout)
                # Another unit of the tree (not named like any of ours) defines one of our globals.
                compile_object(canonical / 'other_unit.o', symbols[0])
                planted = self.run_script(name, out, canonical)
                self.assertNotEqual(planted.returncode, 0, planted.stdout)
                self.assertIn(symbols[0], planted.stderr)
                self.assertIn('AssertionError', planted.stderr)
                (canonical / 'other_unit.o').unlink()
                # A lookalike name does not buy an exemption: the exclusion is exact.
                compile_object(canonical / f'{SCRIPTS[name][0]}_intruder.o', symbols[0])
                lookalike = self.run_script(name, out, canonical)
                self.assertNotEqual(lookalike.returncode, 0, lookalike.stdout)
                self.assertIn(symbols[0], lookalike.stderr)


if __name__ == '__main__':
    unittest.main()
