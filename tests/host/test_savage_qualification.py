"""Synthetic records test the inspector, never qualify SuperSavage silicon."""
import hashlib
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'scripts/test'))
import savage_qualification as sq

IMAGE = '1' * 64
BUILD = 'abcdef012345'


def acquisition():
    return {**{key: 'recorded' for key in sq.IDENTITY_FIELDS},
            'model': 'IBM ThinkPad T23', 'unit_identity': 'host-fixture-only',
            'operator_confirmed': True, 'write_sha256': IMAGE,
            'readback_sha256': IMAGE, 'build_id': BUILD}


def trial(mode='640x480'):
    width, height = mode.split('x')
    return [
        '[3d] probe phase=identity pci=5333:8c2e revision=5 active=1 quarantine=0',
        '[3d] probe phase=minimum index=0 state=begin error=0',
        '[3d] probe phase=power firmware=00003f00 restored=00003f00 left=0 job_done=1',
        '[3d] probe phase=sequence mm850c=none:xorg wait=bci-event:MM48C64 steps=11',
        '[3d] probe phase=step index=0 name=save error=0',
        '[3d] probe phase=step index=1 name=power error=0',
        '[3d] probe phase=step index=2 name=upload error=0',
        '[3d] probe phase=step index=3 name=write_mask error=0',
        '[3d] probe phase=step index=4 name=clear_color error=0',
        '[3d] probe phase=step index=5 name=clear_depth error=0',
        '[3d] probe phase=step index=6 name=state error=0',
        '[3d] probe phase=step index=7 name=draw error=0',
        '[3d] probe phase=step index=8 name=copy error=0',
        '[3d] probe phase=step index=9 name=restore_bci error=0',
        '[3d] probe phase=step index=10 name=restore_mmio error=0',
        '[3d] probe phase=minimum index=0 state=end error=0',
        f'[3d] fullsize result=qualified error=0 width={width} height={height} samples=100 '
        'reference=11111111 hardware=22222222 channel_error=2 depth_error=1 guard=0 quarantined=0',
        '[3d] precision result=qualified error=0 samples=32',
        *[f'[3d] attachment format={fmt} result=qualified error=0 width={width} height={height} '
          'depth_error=1 quarantined=0 budget=ok' for fmt in sq.FORMATS],
        '[3d] probe result=qualified reason=pixel_depth_copy_guards_restore error=0 hardware=1 '
        'phase=0 guard=0 packets=20 triangles=3 copies=3 marker=clear contained=0 accel2d=1',
    ]


def capture(rows=None):
    return ('Ciuki VMM F0 build ' + BUILD + ' - CiukiOS\n' +
            '\n'.join(trial() if rows is None else rows) + '\n').encode()


def measurements(raw):
    return {'image_sha256': IMAGE, 'capture_sha256': hashlib.sha256(raw).hexdigest(),
            'payload_sha256': '2' * 64, 'mode': '640x480', 'operator_confirmed': True,
            'source': 'synthetic host test, not measured hardware', 'frame_us': [10000] * 19 + [30000],
            'hardware_draws': 50, 'cpu': {'total_ticks': [100, 320], 'idle_ticks': [10, 54]},
            'audio': {'consumed_frames': [1000, 10702], 'underruns': [4, 5]}}


class QualificationTests(unittest.TestCase):
    def inspect(self, rows=None, **kwargs):
        return sq.inspect(capture(rows), acquisition(), IMAGE, '640x480', sq.FORMATS, **kwargs)

    def test_gates_are_separate_from_playability(self):
        result = self.inspect()
        self.assertEqual(result['gates'], 'pass')
        self.assertEqual(result['playability'], 'unmeasured')
        self.assertIsNone(result['measurements'])
        # Colour checksum inequality is valid under the established tolerance.
        self.assertNotEqual(result['trial']['modes']['640x480']['fullsize']['reference'],
                            result['trial']['modes']['640x480']['fullsize']['hardware'])

    def test_approved_three_level_boundary(self):
        for delta in (0, 1, 2, 3, 4):
            with self.subTest(delta=delta):
                rows = [line.replace('channel_error=2', f'channel_error={delta}') for line in trial()]
                result = self.inspect(rows)
                self.assertEqual(result['gates'], 'pass')
                self.assertEqual('fullsize_oracle' in result['diagnostics'], delta > 3)
                self.assertNotIn('fullsize_integrity', result['failures'])

    def test_independent_gate_failures(self):
        for index, old, new, reason in (
            (0, 'revision=5', 'revision=4', 'exact_supersavage_revision'),
            (0, 'active=1', 'active=0', 'engine_preflight'),
            (2, 'restored=00003f00', 'restored=ffffffff', 'power_restore'),
            (2, '00003f00', 'ffffffff', 'power_restore'),
            (2, 'left=0', 'left=1', 'power_restore'),
            (3, 'mm850c=none:xorg', 'mm850c=write', 'command_sequence'),
            (11, 'error=0', 'error=-5', 'step_draw'),
            (15, 'error=0', 'error=-5', 'minimum'),
            (16, 'guard=0', 'guard=4096', 'fullsize_integrity'),
            (19, 'quarantined=0', 'quarantined=1', 'RGB565'),
            (20, 'hardware=1', 'hardware=0', 'minimum_admission'),
            (20, 'copies=3', 'copies=0', 'minimum_work'),
        ):
            with self.subTest(reason=reason, new=new):
                rows = trial()
                rows[index] = rows[index].replace(old, new)
                result = self.inspect(rows)
                self.assertEqual(result['gates'], 'fail')
                self.assertIn(reason, result['failures'])

    def test_oracles_and_markers_are_diagnostic(self):
        rows = trial()
        rows[16] = rows[16].replace('channel_error=2', 'channel_error=24')
        rows[17] = rows[17].replace('result=qualified', 'result=refused')
        rows[18] = rows[18].replace('depth_error=1', 'depth_error=24')
        rows[20] = rows[20].replace('marker=clear', 'marker=retained')
        result = self.inspect(rows)
        self.assertEqual(result['gates'], 'pass')
        self.assertIn('marker_retained', result['diagnostics'])
        self.assertIn('fullsize_oracle', result['diagnostics'])
        self.assertIn('precision_oracle', result['diagnostics'])
        trusted = rows[:16] + ['[3d] probe phase=target_trusted width=640 height=480 '
                               'full=1 perspective=1 d24s8=1 rgb565=1 oracle=off', rows[20]]
        self.assertEqual(self.inspect(trusted)['gates'], 'pass')

    def test_missing_records_never_pass(self):
        for index in (2, 3, 4, 14, 15, 16, 20):
            with self.subTest(index=index):
                rows = trial()
                del rows[index]
                # Removing a parent gate or middle indexed step is malformed;
                # removing a terminal leaf is incomplete.
                try:
                    result = self.inspect(rows)
                except ValueError:
                    continue
                self.assertEqual(result['gates'], 'incomplete')

    def test_mode_and_attempts_do_not_supply_each_others_evidence(self):
        rows = trial('800x600')
        self.assertEqual(self.inspect(rows)['gates'], 'incomplete')
        # Two attempts from one boot: explicitly selecting the failed first
        # attempt cannot inherit the second attempt's successful gates.
        first = trial()
        first[20] = first[20].replace('hardware=1', 'hardware=0')
        self.assertEqual(self.inspect(first + trial(), attempt=0)['gates'], 'fail')
        self.assertEqual(self.inspect(first + trial(), attempt=1)['gates'], 'pass')
        with self.assertRaisesRegex(ValueError, 'attempt not found'):
            self.inspect(attempt=1)

    def test_optional_refusal_preserves_other_targets_and_d16(self):
        # Owner retains per-target admission. Its final failed_phase may
        # describe a different optional gate; it is not a minimum failure.
        large = trial('1024x768')[16:20]
        large[2] = large[2].replace('result=qualified error=0', 'result=refused error=-12')
        rows = trial()[:20] + large + [trial()[20].replace('phase=0', 'phase=3')]
        self.assertEqual(self.inspect(rows)['gates'], 'pass')
        self.assertEqual(sq.inspect(capture(rows), acquisition(), IMAGE, '1024x768',
                                    ['RGB565'])['gates'], 'pass')
        self.assertEqual(sq.inspect(capture(rows), acquisition(), IMAGE, '1024x768',
                                    ['D24S8'])['gates'], 'pass')

    def test_img13_failure_replay(self):
        # Public register facts from fx-savage3d2, not a copied private log.
        rows = trial()
        rows[2] = '[3d] probe phase=power firmware=00003f00 restored=ffffffff job_done=1'
        rows[15] = rows[15].replace('error=0', 'error=-5')
        rows[20] = ('[3d] probe result=failed error=-5 hardware=0 phase=2 guard=0 '
                    'packets=0 triangles=0 copies=0 marker=retained')
        del rows[16:20]
        result = self.inspect(rows)
        self.assertEqual(result['gates'], 'fail')
        self.assertIn('power_restore', result['failures'])
        self.assertIn('fullsize_640x480', result['missing'])

    def test_attachment_mode_mismatch_duplicates_and_malformed_values(self):
        for old, new in (('width=640 height=480 depth_error', 'width=800 height=600 depth_error'),
                         ('phase=step index=1', 'phase=step index=0'),
                         ('channel_error=2', 'channel_error=-1'),
                         ('samples=32', 'samples=32 samples=33')):
            with self.subTest(new=new), self.assertRaises(ValueError):
                self.inspect([line.replace(old, new) for line in trial()])
        with self.assertRaisesRegex(ValueError, 'duplicate precision'):
            self.inspect(trial()[:18] + [trial()[17]] + trial()[18:])

    def test_capture_boundaries(self):
        for raw in (capture() + capture(), b'[3d] probe phase=queued\n' + capture(),
                    capture().replace(b'Ciuki VMM F0 build', b'bad banner'),
                    b'x' * (sq.LOG_LIMIT + 1),
                    capture().replace(b'[3d] precision', b'[3d] \xffprecision')):
            with self.subTest(size=len(raw)), self.assertRaises(ValueError):
                sq.inspect(raw, acquisition(), IMAGE, '640x480')

    def test_acquisition_binding(self):
        for key, value in (('build_id', 'wrong'), ('operator_confirmed', False),
                           ('model', 'QEMU'), ('unit_identity', 'unknown'),
                           ('write_sha256', '3' * 64), ('readback_sha256', '3' * 64)):
            meta = acquisition()
            meta[key] = value
            with self.subTest(key=key), self.assertRaises(ValueError):
                sq.inspect(capture(), meta, IMAGE, '640x480')

    def test_measurement_arithmetic_and_no_playable_verdict(self):
        result = self.inspect(measurements=measurements(capture()))
        metrics = result['measurements']
        self.assertEqual((metrics['duration_us'], metrics['fps_milli'], metrics['frame_p95_us']),
                         (220000, 90909, 10000))
        self.assertEqual((metrics['cpu_busy_permille'], metrics['audio_underruns'],
                          metrics['audio_consumed_frames']), (800, 1, 9702))
        self.assertEqual(result['playability'], 'pending_lead_review')

    def test_measurement_rejection(self):
        for key, value in (('image_sha256', '3' * 64), ('capture_sha256', '3' * 64),
                           ('payload_sha256', None), ('mode', '800x600'),
                           ('operator_confirmed', False), ('source', ''), ('frame_us', [0, 1]),
                           ('frame_us', [True, 10]), ('hardware_draws', 0),
                           ('cpu', {'total_ticks': [100, 99], 'idle_ticks': [0, 0]}),
                           ('cpu', {'total_ticks': [0, 10], 'idle_ticks': [0, 11]}),
                           ('audio', {'consumed_frames': [1, 1], 'underruns': [0, 0]}),
                           ('audio', {'consumed_frames': [1, 10], 'underruns': [10, 0]})):
            data = measurements(capture())
            data[key] = value
            with self.subTest(key=key, value=value), self.assertRaises(ValueError):
                self.inspect(measurements=data)

    def test_cli_and_no_overwrite(self):
        with tempfile.TemporaryDirectory() as folder:
            folder = Path(folder)
            log, meta, output = folder/'f0.log', folder/'acquisition.json', folder/'result.json'
            log.write_bytes(capture())
            meta.write_text(json.dumps(acquisition()))
            command = [sys.executable, '-B', str(ROOT/'scripts/test/savage_qualification.py'),
                       '--capture', str(log), '--acquisition', str(meta), '--image-sha256', IMAGE,
                       '--mode', '640x480', '--require-format', 'D24S8', '--output', str(output)]
            result = subprocess.run(command, capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertIn('playability=unmeasured', result.stdout)
            saved = output.read_bytes()
            result = subprocess.run(command, capture_output=True, text=True)
            self.assertEqual(result.returncode, 2)
            self.assertEqual(output.read_bytes(), saved)
            for name, rows, status in (
                    ('failed', [line.replace('hardware=1', 'hardware=0') for line in trial()], 1),
                    ('incomplete', trial()[:-1], 2)):
                log.write_bytes(capture(rows))
                result = subprocess.run(command[:-1] + [str(folder/(name + '.json'))],
                                        capture_output=True, text=True)
                self.assertEqual(result.returncode, status, result.stderr)
            meta.write_text('{"model":"T23","model":"QEMU"}')
            result = subprocess.run(command, capture_output=True, text=True)
            self.assertEqual(result.returncode, 2)
            self.assertIn('duplicate JSON', result.stderr)


if __name__ == '__main__':
    unittest.main()
