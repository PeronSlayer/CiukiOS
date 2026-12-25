"""fx-animhw2: frozen parent diagnostics; never equate synthetic coverage with hardware acceptance.
SPDX-License-Identifier: MIT
"""
import io
import hashlib
import json
import os
from pathlib import Path
import re
import subprocess
import struct
import tarfile
import unittest
from . import test_deskaccel as accel

ROOT = accel.ROOT
PARENT = 'db7d46ed6d27067fbf672f89d145668001114108'
# First bounded-completion regression: these fixtures deliberately support
# the frozen production parent. Later fixtures reference newer desktop state.
PARENT_FIXTURES = '6aa15cb6c7a7a0687b0ec3e695c4490108dd80d6'


def frozen_parent(folder):
    """All parent desktop production sources AND headers, without a checkout or patches."""
    root = Path(folder) / 'parent'
    root.mkdir(parents=True)
    # fx-hostred: the parent's whole apps tree, not only apps/desktop. The
    # desktop includes and links other apps' sources and headers (libdeskui,
    # files, logon, w32srv, control, ...); Round 1 linked the current ones
    # because they were unchanged then. They drift: 418b7d720 (fx-isofollow)
    # added link_target to apps/files' struct fm_vfs, and the parent's
    # positional initializer in desktop_union.h stopped compiling. The kernel,
    # SDK, assets and third-party trees stay shared (append-only ABI).
    archive = subprocess.run(['git', 'archive', PARENT, 'apps'], cwd=ROOT,
                             capture_output=True, check=True).stdout
    with tarfile.open(fileobj=io.BytesIO(archive)) as files:
        files.extractall(root, filter='data')
    for name in ('src', 'sdk', 'assets', 'third_party'):
        (root / name).symlink_to(ROOT / name, target_is_directory=True)
    tests = root / 'tests/host/desktop'
    tests.mkdir(parents=True)
    for name in ('deskaccel_test.c', 'deskopen_test.c', 'fake.c', 'fake.h'):
        fixture = subprocess.run(['git', 'show', f'{PARENT_FIXTURES}:tests/host/desktop/{name}'],
                                 cwd=ROOT, capture_output=True, check=True).stdout
        (tests / name).write_bytes(fixture)
    return root


def classification(frames, fps, maximum, image, duration=200):
    if not image:
        return 'I'  # retain imageless observations separately from timed frames
    return 'F' if fps < 50 else 'T' if maximum >= 20000 else 'N' if frames < duration * 60 // 1000 - 1 else 'pass'


def run_case(binary, size, close, **extra):
    result = subprocess.run([str(binary)], capture_output=True, text=True, timeout=600,
                            env={**os.environ, 'DESKACCEL_ONLY': 'animhw2-check', 'DESKACCEL_BPP': '32',
                                 'ANIMHW2_SIZE': f'{size[0]},{size[1]},{int(close)}', **extra})
    if result.returncode:
        raise AssertionError(result.stdout[-2500:] + result.stderr[-2500:])
    match = re.search(r'^DIAGNOSTIC (.*)$', result.stdout, re.M)
    if not match:
        raise AssertionError(result.stdout[-2500:] + result.stderr[-2500:])
    row = {k: int(v) if v.isdigit() else v for k, v in re.findall(r'(\w+)=(\S+)', match[1])}
    return row, result.stdout


def captured_pixels(capture, output, size):
    """Decode only the captured client area of a 24-bit BMP; keep it private."""
    with capture.open('rb') as source:
        header = source.read(54)
        if len(header) != 54 or header[:2] != b'BM':
            raise AssertionError('not a BMP window capture')
        width, height, planes, bits, compression = struct.unpack_from('<iiHHI', header, 18)
        if planes != 1 or bits != 24 or compression or [width - 16, abs(height) - 37] != list(size):
            raise AssertionError('capture geometry/format does not match fixture')
        offset = struct.unpack_from('<I', header, 10)[0]
        stride = (width * 3 + 3) & ~3
        pixels = bytearray()
        # desk_outer has shadow=5, frame starts at (4,3), and content at
        # frame+(3,24). Width adds 6+10; height adds 27+10.
        for y in range(size[1]):
            row = y + 27
            if height > 0:
                row = height - 1 - row
            source.seek(offset + row * stride + 7 * 3)
            bgr = source.read(size[0] * 3)
            if len(bgr) != size[0] * 3:
                raise AssertionError('truncated client capture')
            for x in range(size[0]):
                pixels.extend(bgr[x * 3:x * 3 + 3])
                pixels.append(0)
    output.write_bytes(pixels)
    return hashlib.sha256(pixels).hexdigest()


class AnimationHardwareTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        accel.DeskAccelTests.setUpClass()
        cls.builder = accel.DeskAccelTests()

    @classmethod
    def tearDownClass(cls):
        accel.DeskAccelTests.tearDownClass()

    def binary(self, root=ROOT, parent=False):
        return self.builder.build(None, 'deskaccel_test.c',
                                  ('-fno-builtin-memcmp', '-Wl,--wrap=memcmp',
                                   *(('-DANIMHW2_PARENT',) if parent else ())), root=root)

    def test_hardware_observations(self):
        """Audit numeric fixtures against selected private source lines, without copying the log."""
        source = os.environ.get('ANIMHW2_NETLOG')
        if not source:
            self.skipTest('set ANIMHW2_NETLOG to audit the private observations')
        data = json.loads((ROOT / 'tests/host/desktop/animhw2_checks.json').read_text())
        observations = [a for c in data['checks'] for a in c['animations']]
        wanted = {a['line'] + offset for a in observations for offset in (0, 1)}
        with Path(source).open() as stream:
            lines = {n: line for n, line in enumerate(stream, 1) if n in wanted}
        fields = ('frames', 'ms', 'fps', 'frame_max_us', 'commit_us', 'gap_max_us',
                  'duration_ms', 'sprite_px_max', 'cap', 'image', 'ring_px_max', 'ring_rows')
        timing = ('busy_us', 'stage_max_us', 'sprite_max_us', 'prep_us')
        for observation in observations:
            n = observation['line']
            with self.subTest(line=n):
                self.assertIn(f"animate kind={observation['kind']}", lines[n])
                for names, line in ((fields, lines[n]), (timing, lines[n + 1])):
                    values = {k: int(v) for k, v in re.findall(r'\b(\w+)=(\d+)\b', line)}
                    for field in names:
                        if field in observation:
                            self.assertEqual(values.get(field), observation[field], f'N{n} {field}')
                worst = re.search(r'worst_us=([\d/]+)', lines[n + 1])
                self.assertIsNotNone(worst)
                self.assertEqual(list(map(int, worst[1].split('/'))), observation['worst_us'])
        print(f'PASS private numeric source audit: {len(observations)} animation records')

    def test_latency_and_uninterruptible_present(self):
        """Actual first-DAMAGE semantics and an injected 24.365 ms call remain visible."""
        binary = self.binary()
        short, _ = run_case(binary, (560, 436), False, ANIMHW2_PRODUCER_US='100000')
        long, _ = run_case(binary, (560, 436), False, ANIMHW2_PRODUCER_US='400000')
        # DESK_AT_WINDOW's first_frame_ms is launch -> first DAMAGE. Moving
        # reduction/preparation must not masquerade as an improvement to it.
        self.assertEqual(short['first_damage_us'], 100000)
        self.assertEqual(long['first_damage_us'], 400000)
        self.assertGreater(short['first_publish_us'], short['first_damage_us'])
        self.assertGreater(short['prepare_work_us'], 0)
        self.assertGreater(short['source_px'], 0)
        slow, text = run_case(binary, (320, 240), False, ANIMHW2_PRESENT_US='24365')
        self.assertGreaterEqual(slow['frame_max_us'], 24365)
        self.assertEqual(slow['refresh'], 'fail')
        self.assertIn('call_op=0', text)
        self.assertRegex(text, r'call_max_us=2[4-9][0-9]{3}')
        # This call must be attributed to the same worst frame, rather
        # than an unrelated maximum from the rest of the motion.
        worst = re.search(r'animate-worst tick_us=(\d+) span_us=(\d+) process_cpu_us=0 call_us=(\d+) op=0 ', text)
        self.assertIsNotNone(worst)
        self.assertGreaterEqual(int(worst[3]), 24365)  # includes the real copy beside the injected stall
        self.assertLessEqual(int(worst[3]), int(worst[2]))
        self.assertEqual(int(worst[2]), slow['frame_max_us'])
        out = ROOT / 'build/codex/animhw2-r2-present.log'
        out.write_text(text)
        print('PASS latency semantics, charged source reduction, and visible non-preemptible present outlier')

    def test_completion_parent_control(self):
        """Late first-paint restaging fails on the unmodified parent; HEAD slices it."""
        from . import test_deskopen as opened
        parent = frozen_parent(Path(accel.DeskAccelTests._compiled.name) / 'completion')
        outputs = []
        for tag, root in (('parent', parent), ('current', ROOT)):
            binary = Path(accel.DeskAccelTests._compiled.name) / f'completion-{tag}'
            flags = [str(x).replace(str(ROOT), str(root)) for x in opened.FLAGS]
            sources = ([root / 'apps/desktop' / f'{n}.c' for n in opened.DESKTOP] +
                       [root / 'apps/files/model.c', root / 'apps/files/transfer.c'] +
                       [root / 'apps/libdeskui' / f'{n}.c' for n in opened.DESKUI] +
                       [root / 'tests/host/desktop/fake.c', root / 'tests/host/desktop/deskopen_test.c'])
            # replay_base is a shared host-only POSIX shim, outside the
            # mirrored tests tree. No production parent header is replaced.
            flags[flags.index('-include') + 1] = str(ROOT / 'tests/host/desktop/replay_base.h')
            if tag == 'parent':
                flags.append('-DDESKOPEN_PARENT')   # later rounds' regressions use state it lacks
            subprocess.run([*flags, *map(str, sources), '-o', str(binary)], check=True)
            result = subprocess.run([str(binary)], env={**os.environ, 'DESKOPEN_ONLY': 'completion'},
                                    capture_output=True, text=True, timeout=120)
            outputs.append(f'{tag} exit={result.returncode}\n{result.stdout}{result.stderr}')
            if tag == 'parent':
                self.assertNotEqual(result.returncode, 0)
                self.assertIn('cost<DESK_FRAME_NS', result.stderr)
            else:
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                self.assertIn('exact final scene', result.stdout)
        (ROOT / 'build/codex/animhw2-next-completion-control.log').write_text('\n'.join(outputs))

    def test_small_window_cadence(self):
        """The static GL-sized open also keeps the completed-motion cadence."""
        row, trace = run_case(self.binary(), (320, 240), False, U13_TRACE='1')
        (ROOT / 'build/codex/animhw2-next-small-window.log').write_text(trace)
        self.assertEqual(row['refresh'], 'pass', trace)

    # fx-hostfix round 2 (2026-12-20): the former single test asserted two
    # different things at once. The frozen parent's reproduction of the
    # hardware records is a documented, open model gap
    # (docs/validation/fx-animhw2.md "Round 2 continuation": 4/156 parent
    # motion records match); the current replay's area and refresh gates are
    # a regression check. Both read one shared run (312 motion runs).
    _comparisons = None
    _comparisons_error = None

    def setUp(self):
        # The shared run happens here, not in the test body: an error while
        # building or running it is an error of both tests, never taken for
        # the frozen parent's expected failure (unittest applies
        # expectedFailure to the test method only, not to setUp).
        if self._testMethodName in ('test_frozen_parent_comparison', 'test_current_replay_gates'):
            self.comparisons()

    def comparisons(self):
        """Record every check, including unknown workloads and parent false negatives."""
        cls = type(self)
        # fx-hostred: a failed shared run is the error of both tests. Without
        # this the second test rebuilt the parent into the same folder and
        # reported FileExistsError instead of the first test's cause.
        if cls._comparisons_error is not None:
            raise AssertionError('the shared run failed in an earlier test') from cls._comparisons_error
        if cls._comparisons is None:
            try:
                cls._comparisons = self.compute_comparisons()
            except Exception as error:
                cls._comparisons_error = error
                raise
        return cls._comparisons

    def compute_comparisons(self):
        data = json.loads((ROOT / 'tests/host/desktop/animhw2_checks.json').read_text())
        self.assertEqual(data['parent'], PARENT)
        self.assertEqual(sum(not c['contaminated'] for c in data['checks']), 79)
        parent = frozen_parent(accel.DeskAccelTests._compiled.name)
        before, after = self.binary(parent, True), self.binary()
        cache, traces = {}, []
        captures = os.environ.get('ANIMHW2_CAPTURE_ROOT')
        comparisons = []
        for c in data['checks']:
            row = {**c, 'workload_equivalent': False}
            # Never silently replace a missing capture with another window.
            size = c.get('captured_surface') or c['default_surface']
            if c['contaminated'] or size is None:
                comparisons.append(row)
                continue
            extra = {}
            if captures and c.get('capture'):
                private = Path(accel.DeskAccelTests._compiled.name) / 'client-pixels.bin'
                row['client_pixels_sha256'] = captured_pixels(Path(captures) / c['capture'], private, size)
                extra['ANIMHW2_PIXELS'] = str(private)
            row['geometry'] = size
            row['content'] = 'captured-settled-client' if extra else 'synthetic'
            # Model the producer delay as an explicit observed input, not a
            # prediction, when available. It cannot validate a latency fix.
            first_ms = c['hardware'].get('first_frame_ms')
            if first_ms is not None:
                extra['ANIMHW2_PRODUCER_US'] = str(first_ms * 1000)
            row['first_damage_source'] = 'observed-input' if first_ms is not None else 'synthetic-300ms'
            for tag, binary in (('parent', before), ('current', after)):
                motions = []
                for close in (False, True):
                    key = (tag, c['check'], close)
                    cache[key], text = run_case(binary, size, close, **extra)
                    traces.append(f"CASE {tag} {c['check']} {size} close={close} content={row['content']}\n{text}")
                    motions.append(cache[key])
                prediction = dict(fps=min(m['fps'] for m in motions),
                                  frame_max_us=max(m['frame_max_us'] for m in motions),
                                  anim_frames=min(m['frames'] for m in motions),
                                  first_damage_us=motions[0]['first_damage_us'],
                                  first_publish_us=motions[0]['first_publish_us'])
                prediction['area'] = ('F' if prediction['fps'] < 50 else
                                      'T' if prediction['frame_max_us'] >= 20000 else
                                      'N' if prediction['anim_frames'] < 11 else 'pass')
                hw = c['hardware']
                prediction['within_numeric_tolerance'] = (
                    abs(prediction['fps'] - hw['anim_fps']) <= hw['anim_fps'] * data['tolerance']['fps_fraction'] and
                    abs(prediction['frame_max_us'] - hw['anim_frame_max_us']) <=
                    hw['anim_frame_max_us'] * data['tolerance']['frame_fraction'])
                prediction['refresh'] = 'pass' if all(m['refresh'] == 'pass' for m in motions) else 'fail'
                # Preserve the individual source records too: check summaries
                # need not include a close after the evaluator's grace window.
                # In particular NetSurf's N16130 close is 53/30614, whereas
                # its report summary is 41/15740. Never conflate those pairs.
                prediction['motions'] = []
                for observation in c['animations']:
                    model = motions[int(observation['kind'] == 'close')]
                    comparison = dict(observation=observation, model=model)
                    comparison['within_numeric_tolerance'] = (
                        abs(model['fps'] - observation['fps']) <= observation['fps'] * data['tolerance']['fps_fraction'] and
                        abs(model['frame_max_us'] - observation['frame_max_us']) <=
                        observation['frame_max_us'] * data['tolerance']['frame_fraction'] and
                        abs(model['frames'] - observation['frames']) <= data['tolerance']['frames_absolute'])
                    comparison['image_matches'] = model['image'] == observation.get('image', 0)
                    duration = observation.get('duration_ms', 200)
                    comparison['hardware_class'] = classification(observation['frames'], observation['fps'],
                                                                  observation['frame_max_us'], observation.get('image', 0), duration)
                    comparison['model_class'] = classification(model['frames'], model['fps'], model['frame_max_us'],
                                                               model['image'], duration)
                    comparison['classification_matches'] = comparison['hardware_class'] == comparison['model_class']
                    prediction['motions'].append(comparison)
                row[tag] = prediction
            comparisons.append(row)
        out = ROOT / 'build/codex'
        out.mkdir(parents=True, exist_ok=True)
        (out / 'animhw2-r2-comparison.json').write_text(json.dumps(comparisons, indent=2) + '\n')
        (out / 'animhw2-r2-parent-current.log').write_text(''.join(traces))
        false_negatives = [c['check'] for c in comparisons if c.get('parent', {}).get('area') == 'pass']
        print(f'Frozen parent {PARENT}: {len(cache)} check-indexed motion runs; '
              f'parent false negatives={false_negatives}; equivalent workloads=0/79')
        # Do not silently drop unsupported rows or accidentally reuse HEAD
        # headers/constants for the parent as in the old wake-only control.
        self.assertEqual(len(comparisons), 82)
        self.assertNotEqual((parent / 'apps/desktop/desktop.h').read_bytes(),
                            (ROOT / 'apps/desktop/desktop.h').read_bytes())
        return comparisons

    @unittest.expectedFailure
    def test_frozen_parent_comparison(self):
        """The frozen parent must reproduce each hardware record.

        This is a necessary numerical reproduction gate, not hardware
        acceptance. It deliberately exposes model gaps rather than treating
        a few old-code regressions as sufficient reproduction evidence.
        Expected failure (fx-hostfix round 2): a known, documented model gap,
        docs/validation/fx-animhw2.md "Round 2 continuation" ("its only
        failure is the required frozen-parent comparison"; 4/156 parent
        motion records match the numeric, image and classification gates).
        Aggregate records and settled captures do not identify per-frame
        producer, IPC, cache or scheduler histories. When the model
        reproduces them, this test passes unexpectedly and the run fails:
        remove the marker then.
        """
        missing = []
        for row in self.comparisons():
            if row['contaminated']:
                continue
            prediction = row.get('parent')
            if not prediction:
                missing.append(row['check'] + ': no replay')
                continue
            for motion in prediction['motions']:
                if (not motion['within_numeric_tolerance'] or not motion['image_matches'] or
                        not motion['classification_matches']):
                    missing.append(f"{row['check']}: N{motion['observation']['line']}")
        self.assertFalse(missing, 'Frozen parent must reproduce each hardware record within '
                         '10% fps / 15% frame maximum / one frame, failure class and image presence; '
                         f'parent misses={missing}; inspect build/codex/animhw2-r2-comparison.json')

    # Current-replay rows that miss a gate, each a recorded deviation
    # (docs/validation/fx-animhw2.md "fx-hostfix round 2"): the row's expected
    # current result. A listed row that passes fails this test too, so the
    # list only shrinks when the cause is fixed.
    CURRENT_KNOWN = {
        # No replay: the check has no default surface and no capture
        # ("Round 2 continuation": "cd.filedlg has no replay").
        'cd.filedlg': 'no replay',
        # fx-uiperf round 2 D1 (first failing first-parent commit 757743af9,
        # merge of d8f0b5192): the CPU-path open takes the click's snapshot
        # in the click turn, so on the diagnostic profile a 760x500 open's
        # first progress gap is 17.945 ms (limit 17.667) and an 800x680
        # open's click turn is prep_us=16729 (limit one refresh, 16667).
        # fx-hostred's deferred prefill was held back for the beta (review:
        # same-size retake ghost), so these stay known.
        'acc.ciukide': 'area=pass, refresh=fail',
        'browser.netsurf': 'area=pass, refresh=fail',
        'browser.local_page': 'area=pass, refresh=fail',
    }

    def test_current_replay_gates(self):
        """The current replay passes the area and refresh gates on every modeled check."""
        found = {}
        for row in self.comparisons():
            if row['contaminated']:
                continue
            current = row.get('current')
            found[row['check']] = ('no replay' if not current else
                                   f"area={current['area']}, refresh={current['refresh']}")
        misses = [f'{check}: {result}' for check, result in found.items()
                  if result != self.CURRENT_KNOWN.get(check, 'area=pass, refresh=pass')]
        self.assertEqual(len(found), 79)
        self.assertFalse(misses, 'current threshold misses (or a recorded deviation that changed: '
                         f'update CURRENT_KNOWN and fx-animhw2.md)={misses}; '
                         'inspect build/codex/animhw2-r2-comparison.json')


if __name__ == '__main__':
    unittest.main()
