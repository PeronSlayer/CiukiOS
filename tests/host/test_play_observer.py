"""Production counters -> guest observer -> unchanged F5/play parsers. H0 only."""
import copy
import hashlib
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT))
sys.path.insert(0, str(ROOT / 'scripts/test'))
from win32_evidence import Parser
import win32_play
from scripts.win32 import fixtures
SANITIZERS = 'address,undefined'
if '--ubsan-only' in sys.argv:
    sys.argv.remove('--ubsan-only')
    SANITIZERS = 'undefined'  # supplemental run; the default still includes LSan


class ObserverTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        out = ROOT / 'build/host/play-observer'
        out.mkdir(parents=True, exist_ok=True)
        cls.binary = out / 'observer'
        subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                        '-ffunction-sections', '-fdata-sections', '-Wl,--gc-sections',
                        '-fsanitize=' + SANITIZERS, '-fno-sanitize-recover=all',
                        '-I', str(ROOT / 'src/kernel/include'),
                        str(ROOT / 'tests/host/play_observer_test.c'), str(ROOT / 'src/kernel/lib/fmt.c'), '-o', str(cls.binary)], check=True)
        cls.lifetime = out / 'lifetime'
        subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                        '-ffunction-sections', '-fdata-sections', '-Wl,--gc-sections',
                        '-fsanitize=' + SANITIZERS, '-fno-sanitize-recover=all',
                        '-I', str(ROOT / 'src/kernel/include'),
                        str(ROOT / 'tests/host/proc/play_lifetime_test.c'),
                        str(ROOT / 'tests/host/proc/signal_legacy.c'),
                        str(ROOT / 'tests/host/proc/desktop_legacy.c'),
                        str(ROOT / 'src/kernel/lib/fmt.c'), '-o', str(cls.lifetime)], check=True)
        cls.audio_start = out / 'audio-start'
        subprocess.run(['python3', '-B', str(ROOT / 'tests/host/vm_creation_model.py'),
                        str(out / 'vm_creation_model.inc')], check=True)
        audio_sources = ['tests/host/audio/play_start_test.c', 'tests/host/proc/signal_legacy.c',
                         'src/kernel/audio/registry_master.c', 'src/kernel/audio/midi.c',
                         'src/kernel/audio/opl3.c', 'src/kernel/lib/sha256.c',
                         'tests/host/proc/desktop_legacy.c', 'src/kernel/fs/fs_port.c',
                         'src/kernel/fs/blkreq.c', 'src/kernel/fs/cache.c', 'src/kernel/fs/path.c',
                         'src/kernel/fs/fat.c', 'src/kernel/fs/vfs.c', 'src/kernel/fs/fs_ro.c',
                         'src/kernel/fs/iso9660.c', 'tests/host/fs/fake.c',
                         'src/kernel/probes/f2_probes_files.c']
        # audio_test.c links the production audio drivers and their fixture seams;
        # take the same set tests/host/audio/run.sh links, built with these flags
        # (it also writes the AC97 oracle audioroute_ids.inc into objects/). The
        # objects live only for this link: a lasting copy of the audioroute port
        # under build/host would be a foreign definition for audioroute_symbols.py.
        with tempfile.TemporaryDirectory(prefix='play-observer-objects-', dir=out) as objects_tmp:
            objects_dir, objects_list = Path(objects_tmp) / 'objects', Path(objects_tmp) / 'objects.txt'
            subprocess.run(['bash', str(ROOT / 'tests/host/audio/run.sh'), '--objects', str(objects_dir),
                            str(objects_list), '-O1', '-ffunction-sections', '-fdata-sections',
                            '-fsanitize=' + SANITIZERS], check=True)
            subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                            '-ffunction-sections', '-fdata-sections', '-Wl,--gc-sections,--wrap=fs_lock_acquired',
                            '-fsanitize=' + SANITIZERS, '-fno-sanitize-recover=all',
                            '-DFS_HOST', '-D_POSIX_C_SOURCE=200809L', '-pthread',
                            '-I', str(out), '-I', str(objects_dir), '-I', str(ROOT / 'src/kernel/include'),
                            '-I', str(ROOT / 'src/kernel/fs'),
                            *(str(ROOT / p) for p in audio_sources), *objects_list.read_text().split(),
                            '-o', str(cls.audio_start)], check=True)

    def run_observer(self, mode='trace', *args):
        result = subprocess.run([self.binary, mode, *args], capture_output=True)
        self.assertEqual(result.returncode, 0, (result.stdout + result.stderr).decode(errors='replace'))
        return result.stdout

    def parser(self, mode='trace'):
        parser = Parser('1234abcd', 'win32-fixture', '0' * 64, '0' * 64, 'sample')
        for line in self.run_observer(mode).splitlines():
            parser.feed(line)
        return parser

    def test_actual_counters_and_end_to_end_parser(self):
        parser = self.parser()
        rows = {r.get('case'): r for r in parser.records if r.get('case') not in ('path', 'segment') and not (r.get('case') == 'commit' and r.get('segment') == 'exit')}
        self.assertEqual((rows['cpu']['busy_ms'], rows['cpu']['elapsed_ms']), ('90000', '180000'))
        self.assertEqual(rows['frames']['game_frames'], '9000')
        self.assertEqual(rows['fps']['avg_milli'], '50000')
        self.assertEqual(rows['fps']['median_milli'], '50000')
        self.assertEqual(rows['fps']['p95_us'], '20000')
        self.assertEqual((rows['timing']['p10_us'], rows['timing']['gap_count'], rows['timing']['gap_dropped']),
                         ('20000', '0', '0'))
        self.assertEqual(rows['audio']['consumed_frames'], str(9000 * 256))
        self.assertEqual(rows['audio']['non_silent_frames'], str(9000 * 256))
        self.assertEqual(rows['input']['latency_us'], '21000')
        self.assertEqual(rows['input']['latency_frames'], '1')
        self.assertEqual(rows['commit']['peak_bytes'], str(30 * 4096))
        self.assertEqual(next(r['peak_bytes'] for r in parser.records if r.get('case') == 'commit' and r['segment'] == 'exit'), str(35 * 4096))
        self.assertEqual({r['kind'] for r in parser.records if r.get('case') == 'path'},
                         win32_play.PATHS - {'2d'})
        self.assertLess(len(parser.records), 128)
        # Required independent checks are explicit synthetic host observations.
        host = {key: True for key in ('menu_screen', 'play_screen', 'game_progress',
                                     'audio_reference', 'desktop_screen', 'input_acknowledged')}
        host['input_ids'] = [1]
        parser.observe_line(b'[win32] start pid=7 exe=APP.EXE shims=none')
        parser.observe_line(b'[win32] exit pid=7 code=00000000 reason=normal peak_commit=143360')
        result = parser.verdict(host, tier='titles')
        self.assertEqual(result['outcome'], 'pass', result)
        # Exercise the complete sustained-play evaluator too. These authored
        # PE/provider and demand inputs are parser fixtures, never qualification.
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            (root / 'providers').mkdir()
            pe = fixtures.synthetic({'id': 'importer', 'features': ['import-name']})
            (root / 'app.exe').write_bytes(pe)
            (root / 'providers/provider.dll').write_bytes(fixtures.synthetic(
                {'id': 'provider', 'features': ['dll', 'exports']}))
            (root / 'provider-coverage.json').write_text(json.dumps({'exports': [
                {'name': 'FixtureValue', 'status': 'implemented', 'directive': 'f5-test'}]}))
            for line in (b'[win32] demand pid=7 op=begin version=1',
                         b'[win32] demand pid=7 op=library dll=provider.dll symbol=- ok=1',
                         b'[win32] demand pid=7 op=end count=1 dropped=0'):
                parser.observe_line(line)
            record = {'id': 'play-01', 'paths': sorted(win32_play.PATHS - {'2d'}), 'probe': parser.probe,
                      'scene': 'sample', 'payload_sha256': '0' * 64, 'requirements': [],
                      'binaries': [{'path': 'app.exe', 'sha256': hashlib.sha256(pe).hexdigest()}],
                      'providers': ['providers'], 'coverage': ['provider-coverage.json'],
                      'exit_codes': [0], 'hardware_policy': None}
            result = win32_play.evaluate(record, parser, host, win32_play.resolver_for(record, root), root)
            self.assertEqual(result['outcome'], 'pass', result)

    def test_unexercised_and_forced_exit_paths_are_absent(self):
        rows = self.parser('no-intro').records
        self.assertFalse(any(r.get('kind') == 'intro' for r in rows))
        rows = self.parser('forced').records
        self.assertFalse(any(r.get('kind') == 'exit' for r in rows))

    def test_off_budget_and_actual_mixed_retirement_negatives(self):
        self.assertEqual(self.run_observer('off'), b'')
        self.assertEqual(self.run_observer('budget'), b'')
        self.assertEqual(self.run_observer('audio'), b'')
        self.assertEqual(self.run_observer('input'), b'')
        self.assertEqual(self.run_observer('stop'), b'')
        self.assertEqual(self.run_observer('identity'), b'')
        self.assertEqual(self.run_observer('window'), b'')

    def test_resident_sampling_stops_before_teardown(self):
        self.assertEqual(self.run_observer('resident'), b'')

    def test_play_start_refreshes_actual_hardware_cursor(self):
        self.assertEqual(self.run_observer('audio-frontier'), b'')

    def test_play_start_defers_during_normal_audio_stop(self):
        result = subprocess.run([self.audio_start, 'stop'], capture_output=True, text=True)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn('play start defers during sleeping service turn', result.stdout)

    def test_play_start_baselines_pending_fifo_errors(self):
        result = subprocess.run([self.audio_start, 'fifo'], capture_output=True, text=True)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn('pending hardware/IRQ errors retire with zero play underruns', result.stdout)

    def test_paged_progress_exit_and_real_collection_before_resume(self):
        result = subprocess.run([self.lifetime], capture_output=True, text=True)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn('real title exit/collection before observer resumes', result.stdout)

    def test_private_parameter_validation_and_encoding(self):
        observer = {'exe': r'C:\Fixture\APP.EXE', 'renderer': 'gl', 'play_ms': 180000,
                    'progress_address': 0x401000, 'progress_start': 1, 'checkpoint': 'score',
                    'inputs': [{'id': 1, 'message': 0x100, 'key': 13}]}
        record = {'observer': observer, 'paths': ['3d', 'audio', 'input', 'intro', 'exit'], 'exit_codes': [0]}
        text = win32_play.observer_parameters(record)
        self.assertIn('progress_address=4198400\r\n', text)
        self.assertIn('input0_message=256\r\n', text)
        self.assertIn('renderer=2\r\n', text)
        from win32_fixtures import run_identity_text
        identity = run_identity_text({'id': 'fixture'}, {'probe': 'win32-fixture', 'tier': 'titles',
            'scene': 'sample', 'payload_sha256': '0' * 64, 'image_sha256': '0' * 64,
            'observer_parameters': text})
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / 'CIUKI-ID.TXT'
            path.write_bytes(identity)
            self.assertEqual(self.run_observer('parse', str(path)), b'')
            path.write_bytes(identity + b'input0_id=2\r\n')
            self.assertEqual(self.run_observer('parse-invalid', str(path)), b'')
        for key, value in [('play_ms', 179999), ('progress_address', 0), ('progress_address', 3),
                           ('checkpoint', 'a b'), ('inputs', []), ('exe', 'C:\nmalformed')]:
            bad = copy.deepcopy(record)
            bad['observer'][key] = value
            with self.subTest(key=key, value=value), self.assertRaises(ValueError):
                win32_play.observer_parameters(bad)


if __name__ == '__main__':
    unittest.main()
