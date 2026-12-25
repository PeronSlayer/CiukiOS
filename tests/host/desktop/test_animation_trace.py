"""AWL1 bounded capture, malformed input, and production host-model replay.
SPDX-License-Identifier: MIT
"""
import importlib.util
import os
from pathlib import Path
import struct
import subprocess
import tempfile
import unittest
from . import test_deskaccel as accel
from . import test_animhw2 as hardware

ROOT = accel.ROOT
spec = importlib.util.spec_from_file_location('animation_replay', ROOT / 'scripts/test/replay_animation_trace.py')
replay = importlib.util.module_from_spec(spec)
spec.loader.exec_module(replay)


class AnimationTraceTests(unittest.TestCase):
    def test_pixel_worker_deadline(self):
        (ROOT / 'build/host').mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(dir=ROOT / 'build/host', prefix='animation-pixels-') as name:
            binary = Path(name) / 'pixels'
            source = (ROOT / 'apps/desktop/client.c').read_text()
            (Path(name) / 'adopt.inc').write_text(source[source.index('static int adopt_surface('):source.index('static void release_surface(')])
            subprocess.run(['clang', '-std=c17', '-D_POSIX_C_SOURCE=200809L', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                            '-pthread', '-fsanitize=address,undefined', '-fno-sanitize-recover=undefined',
                            '-include', str(ROOT / 'tests/host/desktop/replay_base.h'),
                            '-I', str(ROOT / 'src/kernel/include'),
                            '-I', name, str(ROOT / 'tests/host/desktop/animation_trace_pixels_test.c'), '-o', str(binary)], check=True)
            result = subprocess.run([str(binary), name], capture_output=True, text=True, timeout=30)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            data = replay.read_trace(Path(name) / 'AnimationTrace-0.awl')
            self.assertEqual(data['pixel_rows'], 2048)
            self.assertEqual(data['pixel_samples'][0]['fields'][4:], [2048, 2048])
            # Round 7: a capture armed on a slow machine ends complete, with the
            # whole RAM frame (768 rows) and the motion image (512 rows).
            slow = replay.read_trace(Path(name) / 'AnimationTrace-3.awl')
            self.assertFalse(slow['incomplete'])
            self.assertEqual(slow['pixel_rows'], 768 + 512)
            self.assertEqual(sorted(s['fields'][0] if s['fields'][0] < 2**63 else s['fields'][0] - 2**64
                                    for s in slow['pixel_samples']), [-2, -1])
            for sample in slow['pixel_samples']:
                self.assertLessEqual(sample['fields'][2], sample['fields'][3])
            for sequence in (1, 2):
                path = Path(name) / f'AnimationTrace-{sequence}.awl'
                self.assertLessEqual(path.stat().st_size, replay.CAP)
                self.assertTrue(replay.read_trace(path, allow_incomplete=True)['incomplete'])
                with self.assertRaisesRegex(replay.TraceError, 'overflowed'):
                    replay.read_trace(path)
            print(result.stdout, end='')

    def test_receive_attribution(self):
        # Compile the unchanged production function, including its endpoint
        # ordering, with deterministic transport and recorder callbacks.
        source = (ROOT / 'apps/desktop/client.c').read_text()
        function = source[source.index('void desk_receive_turn('):source.index('\nint desk_receive_skip(')]
        (ROOT / 'build/host').mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(dir=ROOT / 'build/host', prefix='animation-receive-') as name:
            folder = Path(name)
            (folder / 'receive.inc').write_text(function)
            binary = folder / 'receive'
            subprocess.run(['clang', '-std=c17', '-D_POSIX_C_SOURCE=200809L', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                            '-fsanitize=address,undefined', '-fno-sanitize-recover=undefined',
                            '-include', str(ROOT / 'tests/host/desktop/replay_base.h'), '-I', str(folder),
                            '-I', str(ROOT / 'src/kernel/include'),
                            str(ROOT / 'tests/host/desktop/animation_receive_test.c'), '-o', str(binary)], check=True)
            result = subprocess.run([str(binary)], capture_output=True, text=True, timeout=30)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            print(result.stdout, end='')

    def test_call_attribution(self):
        (ROOT / 'build/host').mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(dir=ROOT / 'build/host', prefix='animation-call-') as name:
            binary = Path(name) / 'calls'
            subprocess.run(['clang', '-std=c17', '-D_POSIX_C_SOURCE=200809L', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                            '-fsanitize=address,undefined', '-fno-sanitize-recover=undefined',
                            '-ffunction-sections', '-fdata-sections', '-Wl,--gc-sections',
                            '-include', str(ROOT / 'tests/host/desktop/replay_base.h'),
                            '-I', str(ROOT / 'src/kernel/include'),
                            str(ROOT / 'tests/host/desktop/animation_call_test.c'),
                            str(ROOT / 'tests/host/desktop/animation_call_trace_test.c'), '-o', str(binary)], check=True)
            result = subprocess.run([str(binary)], capture_output=True, text=True, timeout=30)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertIn('PASS immediate calls', result.stdout)

    def test_persistence_serves_input(self):
        (ROOT / 'build/host').mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(dir=ROOT / 'build/host', prefix='animation-io-') as name:
            binary = Path(name) / 'io'
            subprocess.run(['clang', '-std=c17', '-D_POSIX_C_SOURCE=200809L', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                            '-pthread', '-fsanitize=address,undefined', '-fno-sanitize-recover=undefined',
                            '-include', str(ROOT / 'tests/host/desktop/replay_base.h'),
                            '-I', str(ROOT / 'src/kernel/include'),
                            str(ROOT / 'tests/host/desktop/animation_trace_io_test.c'), '-o', str(binary)], check=True)
            result = subprocess.run([str(binary)], capture_output=True, text=True, timeout=30)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertEqual(result.stdout.count('input_turns=100 cancellation=served'), 4)
            self.assertIn('threads_created=1 input_thread_creations=0 rotations=2 buffers_reused=1 input_thread_frees=0', result.stdout)
            print(result.stdout, end='')
            result = subprocess.run([str(binary), 'unavailable'], capture_output=True, text=True, timeout=30)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertIn('PASS unavailable writer', result.stdout)
            print(result.stdout, end='')

    def test_console_command(self):
        (ROOT / 'build/host').mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(dir=ROOT / 'build/host', prefix='animation-command-') as name:
            binary = Path(name) / 'command'
            subprocess.run(['clang', '-std=c17', '-D_POSIX_C_SOURCE=200809L', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                            '-fsanitize=address,undefined', '-fno-sanitize-recover=undefined',
                            # fx-hostfix: the fixture drives desktop_trace only; ciuki-update's other commands
                            # (fx-updatedist OTA client, BearSSL trust store) are dropped by section GC, and
                            # trust_store.h needs the BearSSL headers as build_desktop.py's upload flags give them.
                            '-ffunction-sections', '-fdata-sections', '-Wl,--gc-sections',
                            '-include', str(ROOT / 'tests/host/desktop/replay_base.h'),
                            '-I', str(ROOT / 'src/kernel/include'), '-I', str(ROOT / 'third_party/bearssl/inc'),
                            '-idirafter', str(ROOT / 'sdk/sysroot-overlay/include'),
                            str(ROOT / 'tests/host/desktop/animation_trace_command_test.c'), '-o', str(binary)], check=True)
            run = subprocess.run([str(binary)], capture_output=True, text=True, timeout=30)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn('PASS SSH desktop trace command', run.stdout)

    def test_recorder_and_parser(self):
        (ROOT / 'build/host').mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(dir=ROOT / 'build/host', prefix='animation-trace-') as name:
            folder = Path(name)
            binary = folder / 'recorder'
            subprocess.run(['clang', '-std=c17', '-D_POSIX_C_SOURCE=200809L', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                            '-fsanitize=address,undefined', '-fno-sanitize-recover=undefined',
                            '-include', str(ROOT / 'tests/host/desktop/replay_base.h'),
                            '-I', str(ROOT / 'src/kernel/include'),
                            str(ROOT / 'tests/host/desktop/animation_trace_test.c'), '-o', str(binary)], check=True)
            result = subprocess.run([str(binary), str(folder)], capture_output=True, text=True, timeout=30)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertIn('default-off clocks=0 arguments=0', result.stdout)
            files = sorted(folder.glob('*.awl'))
            self.assertEqual(len(files), 4)
            traces = []
            for path in files:
                self.assertLessEqual(path.stat().st_size, replay.CAP)
                data = replay.read_trace(path, allow_incomplete=True)
                traces.append(data)
                if data['incomplete']:
                    with self.assertRaisesRegex(replay.TraceError, 'overflowed'):
                        replay.read_trace(path)
                else:
                    self.assertEqual(data['state'][:3], [8, 4, 4])
                    self.assertEqual(data['first_paints'][0]['first_frame_ms'], 25)
                    self.assertEqual(data['checks'][0]['hash'], 1234)
                    self.assertGreaterEqual(data['pixel_rows'], 8)
                    self.assertEqual(replay.workload(data['frames'][0])[:2], [32, 128])
            self.assertEqual(sorted(t['sequence'] for t in traces), [3, 4, 5, 6])
            self.assertEqual(sum(t['incomplete'] for t in traces), 1)
            valid = next(p for p in files if replay.read_trace(p, True)['sequence'] == 5)
            original = valid.read_bytes()
            corrupt = folder / 'bad.awl'
            for data in (b'', original[:-1], original + b'x', b'BAD!' + original[4:],
                         original[:16] + struct.pack('<IIQ', 4, replay.CAP, 1)):
                corrupt.write_bytes(data)
                with self.assertRaises(replay.TraceError):
                    replay.read_trace(corrupt)
            # A malicious RLE row cannot allocate beyond its declared width.
            raw = bytearray(original)
            off = 16
            while struct.unpack_from('<I', raw, off)[0] != 4:
                off += 16 + struct.unpack_from('<I', raw, off + 4)[0]
            struct.pack_into('<I', raw, off + 16 + 32, 0xffffffff)
            corrupt.write_bytes(raw)
            with self.assertRaisesRegex(replay.TraceError, 'RLE extent'):
                replay.read_trace(corrupt)
            print('PASS AWL1 format, timestamps, RLE, rotation, cap, first-DAMAGE semantics and malformed input')

    def test_gpu_residency_and_warming(self):
        accel.DeskAccelTests.setUpClass()
        try:
            binary = accel.DeskAccelTests().build(None, 'deskaccel_test.c', ('-fno-builtin-memcmp', '-Wl,--wrap=memcmp'))
            with tempfile.TemporaryDirectory(dir=ROOT / 'build/host', prefix='animation-resident-') as name:
                for i in range(2):
                    (Path(name) / str(i)).mkdir()
                result = subprocess.run([str(binary)], capture_output=True, text=True, timeout=120,
                                        env={**os.environ, 'DESKACCEL_ONLY': 'trace-residency', 'ANIMHW2_TRACE_DIR': name})
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                print(result.stderr, end='')
                cold = replay.read_trace(Path(name) / '0/AnimationTrace-0.awl')
                warm = replay.read_trace(Path(name) / '1/AnimationTrace-0.awl')
                # Open/image/load from idle warming have origin=1; the
                # backend's duration ends before recording each operation.
                operations = {v['fields'][0] for v in cold['gpu'] if v['fields'][-1] == 1}
                self.assertTrue({0, 1, 5} <= operations, operations)
                states = warm.get('gpu_states', [])
                self.assertTrue(states, 'initial retained GPU state is missing')
                state = states[0]['fields']
                self.assertEqual(state[0:3], [1, 0, 1])  # owner, idle, open
                self.assertGreater(state[16], 0)  # resident window id
                self.assertGreater(state[22], 0)  # resident strips
                self.assertEqual(state[23], 0)  # no stale strips
                self.assertTrue(warm['gpu_hashes'])
                print('PASS initial GPU ownership, resident strips, fingerprints and idle warm open/image/load')
        finally:
            accel.DeskAccelTests.tearDownClass()

    def test_production_trace_and_model(self):
        accel.DeskAccelTests.setUpClass()
        try:
            builder = accel.DeskAccelTests()
            binary = builder.build(None, 'deskaccel_test.c', ('-fno-builtin-memcmp', '-Wl,--wrap=memcmp'))
            with tempfile.TemporaryDirectory(dir=ROOT / 'build/host', prefix='animation-trial-') as name:
                row, text = hardware.run_case(binary, (320, 240), False, ANIMHW2_TRACE_DIR=name)
                self.assertEqual(row['refresh'], 'pass', text)
                files = list(Path(name).glob('*.awl'))
                self.assertEqual(len(files), 1, text)
                data = replay.read_trace(files[0])
                self.assertEqual(data['state'][:3], [1024, 768, 4])
                self.assertGreaterEqual(len(data['frames']), 12)
                self.assertGreater(len(data['requests']), 0)
                self.assertGreater(len(data['caches']), 0)
                self.assertGreater(len(data['rates']), 0)
                self.assertEqual(data['first_paints'][0]['first_frame_ms'], 300)
                for frame in data['frames']:
                    self.assertLessEqual(frame['begin_ns'], frame['record_begin_ns'])
                    self.assertLessEqual(frame['end_ns'], frame['record_end_ns'])
                    self.assertEqual(frame['observed_ns'], frame['work'][24] - frame['input'][4])
                    if frame['input'][2] or frame['input'][3]:
                        for kind, values in frame['events']:
                            if kind == 10 and values[0] == 0x30000:
                                self.assertLessEqual(values[9] * values[10], 16384)
                replay.price_with_model([data], binary)
                self.assertTrue(all(f['model_work_ns'] >= 0 for f in data['frames']))
                self.assertTrue(any(f['model_work_ns'] > 0 for f in data['frames']))
                # The actual host model distinguishes WC cache uploads
                # from BCI host-data traffic. Row bands round per tile,
                # not by simply dividing the total bytes by one page.
                wc = dict(work=[0] * 25, reduced=0, observed_ns=0, offscreen_wc=True, screen_height=768,
                          events=[(10, [8, 1, 2]), (18, [7, 0, 0, 0, 800, 400, 5, 0, 1, 55, 0])])
                replay.price_with_model([dict(frames=[wc])], binary)
                self.assertEqual(wc['model_vector'][14:], [2000, 3])
                self.assertEqual(wc['model_work_ns'], 88040)
                partial = dict(work=[0] * 25, reduced=0, observed_ns=0,
                               events=[(19, [(1, 0, 128, 1, 0, 0, 0, 2, 3), (4, 0, 128, 1, 0, 0, 0, 10, 2)]),
                                       (23, [0, 2, 1, 1, 0, 2, 1])])
                partial['work'][4] = 80  # submitted, uncompleted WRITE
                vector = replay.workload(partial)
                self.assertEqual((vector[4], vector[8], vector[9], vector[12]), (0, 1, 6, 1))
                result = subprocess.run(['python3', '-B', str(ROOT / 'scripts/test/replay_animation_trace.py'),
                                         str(files[0]), '--model', str(binary), '--output', str(Path(name) / 'replay.json')],
                                        capture_output=True, text=True, timeout=30)
                self.assertEqual(result.returncode, 0, result.stderr)
                print(f"PASS production XRGB8888 trace and original host cost function: {len(data['frames'])} frames, {data['pixel_rows']} pixel rows")
        finally:
            accel.DeskAccelTests.tearDownClass()
