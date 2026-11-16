#!/usr/bin/env python3
"""Inspect one physical T23 Savage trial. A gate pass is not a playable verdict."""
import argparse
import hashlib
import json
import re
from pathlib import Path

LOG_LIMIT = 4 * 1024 * 1024
JSON_LIMIT = 16 * 1024 * 1024
MODES = ('640x480', '800x600', '1024x768')
FORMATS = ('D24S8', 'RGB565')
STEPS = ('save', 'power', 'upload', 'write_mask', 'clear_color', 'clear_depth',
         'state', 'draw', 'copy', 'restore_bci', 'restore_mmio')
IDENTITY_FIELDS = ('model', 'unit_identity', 'bios_version', 'cpuid',
                   'installed_ram', 'pci_ids', 'target_disk_identity', 'capture_settings')


def require(condition, message):
    if not condition:
        raise ValueError(message)


def digest(value):
    return isinstance(value, str) and re.fullmatch('[0-9a-f]{64}', value)


def number(record, key, base=10):
    value = record.get(key, '')
    require(isinstance(value, str) and re.fullmatch(
        '[0-9a-fA-F]{1,16}' if base == 16 else
        ('-?[0-9]{1,20}' if key == 'error' else '[0-9]{1,20}'), value),
        'missing/invalid number: ' + key)
    return int(value, base)


def fields(line):
    result = {}
    for token in line.split()[2:]:
        require('=' in token, 'malformed 3d record')
        key, value = token.split('=', 1)
        require(key != 'kind' and key not in result and value, 'duplicate/reserved/empty 3d field: ' + key)
        result[key] = value
    return result


def attempts(raw):
    """Preserve attempt boundaries; precision records inherit only their own mode."""
    require(len(raw) <= LOG_LIMIT, 'capture exceeds 4 MiB')
    banners = re.findall(rb'^Ciuki VMM F0 build ([0-9a-f]+) - CiukiOS\r?$', raw, re.M)
    require(len(banners) == 1, 'capture must contain exactly one boot/build banner')
    banner_offset = raw.index(b'Ciuki VMM F0 build ')
    require(b'[3d]' not in raw[:banner_offset] and raw.count(b'Ciuki VMM F0 build ') == 1,
            'mixed or damaged boot capture')
    found, current = [], None
    for raw_line in raw.splitlines():
        if not raw_line.startswith(b'[3d] '):
            continue
        require(len(raw_line) <= 2048, '3d line exceeds limit')
        line = raw_line.decode('ascii')
        words = line.split()
        require(len(words) >= 2, 'empty 3d record')
        kind = words[1]
        if kind not in ('probe', 'fullsize', 'precision', 'attachment'):
            continue
        record = fields(line)
        if kind == 'probe' and record.get('phase') == 'identity':
            require(current is None, 'new identity before previous attempt completed')
            current = {'identity': record, 'records': [], 'modes': {}, 'result': None}
            found.append(current)
        if current is None:
            # A standalone early blocked result is not a physical engine trial.
            continue
        current['records'].append({'kind': kind, **record})
        if kind == 'probe' and record.get('phase') == 'target_trusted':
            mode = str(number(record, 'width')) + 'x' + str(number(record, 'height'))
            require(mode in MODES and mode not in current['modes'], 'invalid/duplicate mode')
            current['modes'][mode] = {'trusted': record, 'attachments': {}}
        elif kind == 'fullsize':
            mode = str(number(record, 'width')) + 'x' + str(number(record, 'height'))
            require(mode in MODES and mode not in current['modes'], 'invalid/duplicate mode')
            current['active_mode'] = mode
            current['modes'][mode] = {'fullsize': record, 'attachments': {}}
        elif kind in ('precision', 'attachment'):
            require('active_mode' in current, 'gate before fullsize mode')
            mode = current['active_mode']
            target = current['modes'][mode]
            if kind == 'precision':
                require('precision' not in target, 'duplicate precision gate')
                target['precision'] = record
            else:
                require(record.get('format') in FORMATS, 'invalid attachment format')
                require(record['format'] not in target['attachments'], 'duplicate attachment gate')
                require(mode == str(number(record, 'width')) + 'x' + str(number(record, 'height')),
                        'attachment belongs to another mode')
                target['attachments'][record['format']] = record
        elif kind == 'probe' and 'result' in record and (
                'phase' not in record or record['phase'].isdigit()):
            current['result'] = record
            current = None
    return banners[0].decode(), found


def measurement_summary(data, image, capture, mode):
    """Operator observations, not a guest-emitted protocol or hardware proof.

    Required JSON fields: image_sha256, capture_sha256, payload_sha256, mode,
    operator_confirmed=true, source (observation description), frame_us (positive
    intervals covering this whole observation), hardware_draws (positive actual
    completed draws), cpu={total_ticks,idle_ticks} and
    audio={consumed_frames,underruns}. CPU/audio values are [before,after].
    """
    require(isinstance(data, dict), 'measurement must be an object')
    require(data.get('image_sha256') == image and data.get('capture_sha256') == capture
            and data.get('mode') == mode, 'measurement image/capture/mode mismatch')
    require(digest(data.get('payload_sha256')), 'missing measurement payload hash')
    require(data.get('operator_confirmed') is True and isinstance(data.get('source'), str)
            and data['source'].strip(), 'measurement needs operator/source confirmation')
    frames = data.get('frame_us')
    require(isinstance(frames, list) and 2 <= len(frames) <= 1000000 and
            all(type(n) is int and 0 < n < 2**32 for n in frames), 'invalid frame intervals')
    draws = data.get('hardware_draws')
    require(type(draws) is int and 0 < draws < 2**64, 'no actual hardware draw observation')

    def delta(group, name):
        obj = data.get(group)
        require(isinstance(obj, dict), 'missing measurement group: ' + group)
        pair = obj.get(name)
        require(isinstance(pair, list) and len(pair) == 2 and
                all(type(n) is int and 0 <= n < 2**64 for n in pair) and pair[1] >= pair[0],
                'invalid/reset measurement counter: ' + name)
        return pair[1] - pair[0]

    total, idle = delta('cpu', 'total_ticks'), delta('cpu', 'idle_ticks')
    consumed, underruns = delta('audio', 'consumed_frames'), delta('audio', 'underruns')
    require(total > 0 and idle <= total, 'invalid CPU observation interval')
    require(consumed > 0, 'no consumed audio during observation')
    duration = sum(frames)
    return {'kind': 'operator-observation', 'source': data['source'],
            'payload_sha256': data['payload_sha256'], 'frames': len(frames),
            'duration_us': duration, 'fps_milli': len(frames) * 1000000000 // duration,
            'frame_p95_us': sorted(frames)[(len(frames) * 95 + 99) // 100 - 1],
            'cpu_busy_permille': (total - idle) * 1000 // total,
            'audio_consumed_frames': consumed, 'audio_underruns': underruns,
            'hardware_draws': draws}


def inspect(raw, acquisition, image, mode, required_formats=(), attempt=0, measurements=None):
    require(digest(image), 'invalid image SHA-256')
    require(mode in MODES and set(required_formats) <= set(FORMATS), 'invalid trial target')
    require(isinstance(acquisition, dict), 'acquisition must be an object')
    for key in IDENTITY_FIELDS:
        value = acquisition.get(key)
        require(isinstance(value, str) and value.strip() and value.lower() != 'unknown',
                'missing physical identity: ' + key)
    require('t23' in acquisition['model'].lower() and acquisition.get('operator_confirmed') is True,
            'operator-confirmed physical T23 required')
    require(acquisition.get('write_sha256') == image == acquisition.get('readback_sha256'),
            'physical write/readback image mismatch')
    build, trials = attempts(raw)
    require(acquisition.get('build_id') == build, 'embedded build mismatch')
    require(type(attempt) is int and 0 <= attempt < len(trials), 'attempt not found')
    trial = trials[attempt]
    failures, missing, diagnostics = [], [], []

    def check(condition, reason):
        if not condition:
            failures.append(reason)

    identity = trial['identity']
    check(identity.get('pci', '').lower() == '5333:8c2e' and number(identity, 'revision') == 5,
          'exact_supersavage_revision')
    check(identity.get('active') == '1' and identity.get('quarantine') == '0', 'engine_preflight')
    records = trial['records']

    def one(phase):
        selected = [r for r in records if r['kind'] == 'probe' and r.get('phase') == phase
                    and (phase != 'minimum' or r.get('state') == 'end')]
        require(len(selected) <= 1, 'duplicate ' + phase + ' record')
        if not selected:
            missing.append(phase)
            return None
        return selected[0]

    minimum, power = one('minimum'), one('power')
    if minimum:
        check(number(minimum, 'error') == 0, 'minimum')
    if power:
        firmware = number(power, 'firmware', 16)
        check(firmware < 0xffffffff and firmware == number(power, 'restored', 16) and
              power.get('left') == '0' and power.get('job_done') == '1', 'power_restore')
    sequence = one('sequence')
    steps = [r for r in records if r['kind'] == 'probe' and r.get('phase') == 'step']
    if sequence:
        check(sequence.get('mm850c', '').startswith('none:') and
              sequence.get('wait') == 'bci-event:MM48C64', 'command_sequence')
        if len(steps) != number(sequence, 'steps') or not steps:
            missing.append('step_trace')
    if tuple(row.get('name') for row in steps) not in (STEPS, tuple(s for s in STEPS if s != 'upload')):
        missing.append('complete_minimum_trace')
    for index, row in enumerate(steps):
        require(number(row, 'index') == index, 'step indices out of order')
        check(number(row, 'error') == 0, 'step_' + row.get('name', 'unknown'))
    result = trial['result']
    if result is None:
        missing.append('final_result')
    else:
        check(result.get('result') == 'qualified' and result.get('hardware') == '1' and
              number(result, 'error') == 0, 'minimum_admission')
        if result.get('marker') != 'clear':
            diagnostics.append('marker_' + result.get('marker', 'unknown'))
        check(result.get('accel2d') == '1' and
              number(result, 'guard') == 0, 'final_integrity')
        check(all(number(result, key) >= 3 for key in ('packets', 'triangles', 'copies')), 'minimum_work')
    target = trial['modes'].get(mode)
    if target is None:
        missing.append('fullsize_' + mode)
    elif 'trusted' in target:
        trusted = target['trusted']
        check(trusted.get('full') == '1' and trusted.get('perspective') == '1', 'mode_admission')
        for fmt in sorted(set(required_formats)):
            check(trusted.get({'D24S8': 'd24s8', 'RGB565': 'rgb565'}[fmt]) == '1', fmt)
    else:
        full = target['fullsize']
        # Pixel/precision comparisons describe the raster, not a GPU fault.
        check(full.get('quarantined') == '0' and number(full, 'guard') == 0, 'fullsize_integrity')
        if (full.get('result') != 'qualified' or number(full, 'error') != 0 or
                number(full, 'channel_error') > 3 or number(full, 'depth_error') > 1):
            diagnostics.append('fullsize_oracle')
        precision = target.get('precision')
        if (precision is None or precision.get('result') != 'qualified' or
                number(precision, 'error') != 0 or number(precision, 'samples') == 0):
            diagnostics.append('precision_oracle')
        for fmt in sorted(set(required_formats)):
            attachment = target['attachments'].get(fmt)
            if attachment is None:
                diagnostics.append(fmt + '_unmeasured')
            else:
                check(attachment.get('quarantined') == '0', fmt)
                if (attachment.get('result') != 'qualified' or number(attachment, 'error') != 0 or
                        attachment.get('budget') != 'ok' or number(attachment, 'depth_error') > 1):
                    diagnostics.append(fmt + '_oracle')
    capture = hashlib.sha256(raw).hexdigest()
    metrics = measurement_summary(measurements, image, capture, mode) if measurements is not None else None
    gates = 'fail' if failures else 'incomplete' if missing else 'pass'
    return {'image_sha256': image, 'capture_sha256': capture, 'build_id': build, 'attempt': attempt,
            'mode': mode, 'required_formats': sorted(set(required_formats)),
            'gates': gates,
            'failures': sorted(set(failures)), 'missing': sorted(set(missing)),
            'diagnostics': sorted(set(diagnostics)),
            'measurements': metrics, 'playability': 'blocked_gates' if gates != 'pass' else
            'pending_lead_review' if metrics else 'unmeasured',
            'trial': trial}


def bounded(path, limit):
    with path.open('rb') as stream:
        raw = stream.read(limit + 1)
    require(len(raw) <= limit, 'input exceeds size bound: ' + str(path))
    return raw


def load_json(path):
    def unique(pairs):
        result = {}
        for key, value in pairs:
            require(key not in result, 'duplicate JSON field: ' + key)
            result[key] = value
        return result
    return json.loads(bounded(path, JSON_LIMIT), object_pairs_hook=unique)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--capture', type=Path, required=True)
    parser.add_argument('--acquisition', type=Path, required=True)
    parser.add_argument('--image-sha256', required=True)
    parser.add_argument('--mode', choices=MODES, required=True)
    parser.add_argument('--require-format', choices=FORMATS, action='append', default=[])
    parser.add_argument('--attempt', type=int, default=0)
    parser.add_argument('--measurements', type=Path)
    parser.add_argument('--output', type=Path, required=True)
    args = parser.parse_args()
    try:
        result = inspect(bounded(args.capture, LOG_LIMIT), load_json(args.acquisition), args.image_sha256,
                         args.mode, args.require_format, args.attempt,
                         load_json(args.measurements) if args.measurements else None)
        # Never overwrite the capture, acquisition, observations or prior evidence.
        with args.output.open('x') as stream:
            stream.write(json.dumps(result, indent=2) + '\n')
    except (OSError, ValueError) as error:
        parser.exit(2, str(error) + '\n')
    print('gates=' + result['gates'] + ' playability=' + result['playability'])
    return {'pass': 0, 'fail': 1, 'incomplete': 2}[result['gates']]


if __name__ == '__main__':
    raise SystemExit(main())
