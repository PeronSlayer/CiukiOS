#!/usr/bin/env python3
"""Replay AWL1 animation workloads through the desktop host cost model.

No QEMU, image build or private capture is installed. Recorded time and model
time are separate columns. A cost replay preserves the captured operations;
it does not predict how changed compositor code would generate new operations.
SPDX-License-Identifier: MIT
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import struct
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
CAP = 8 * 1024 * 1024
NAMES = ('state animation window pixels cache request first_paint frame_begin frame_end '
         'call wait result end repaint reduce native label accel batch rates check gpu batch_result allocation gpu_state gpu_hash pixel_sample').split()
WORDS = {1: 11, 2: 10, 3: 25, 5: 12, 7: 5, 8: 5, 9: 25, 11: 4,
         13: 3, 14: 4, 15: 1, 16: 15, 18: 11, 20: 7, 21: 2, 23: 7, 24: 5, 25: 45, 26: 3, 27: 6}


class TraceError(ValueError):
    pass


def signed(n):
    return n - (1 << 64) if n >> 63 else n


def words(data):
    if len(data) % 8:
        raise TraceError('unaligned integer payload')
    return list(struct.unpack(f'<{len(data) // 8}Q', data))


def read_trace(path, allow_incomplete=False):
    path = Path(path)
    if path.stat().st_size > CAP:
        raise TraceError('file exceeds the AWL1 cap')
    raw = path.read_bytes()
    if len(raw) < 16 or raw[:4] != b'AWL1':
        raise TraceError('missing AWL1 header')
    version, cap, sequence = struct.unpack_from('<III', raw, 4)
    if version != 1 or cap != CAP:
        raise TraceError('unsupported version or cap')
    result = dict(file=path.name, sequence=sequence, sha256=hashlib.sha256(raw).hexdigest(),
                  frames=[], animations=[], first_paints=[], requests=[], waits=[], calls=[],
                  results=[], checks=[], windows=[], caches=[], rates=[], gpu=[], native=[], repaints=[], allocations=[], gpu_states=[], gpu_hashes=[], pixel_samples=[],
                  pixel_rows=0, pixel_sha256=hashlib.sha256(), event_counts={},
                  incomplete=False, overhead_ns=0)
    offset, previous, frame, pending_request, pending_label = 16, 0, None, None, False
    operations, capabilities = [], 0
    decoded, ended = 0, False
    for_record = 0
    while offset < len(raw):
        if ended or len(raw) - offset < 16:
            raise TraceError('trailing or truncated record header')
        kind, length, ns = struct.unpack_from('<IIQ', raw, offset)
        offset += 16
        if kind < 1 or kind > len(NAMES) or length > len(raw) - offset or ns < previous:
            raise TraceError('invalid type, length or timestamp order')
        previous = ns
        data = raw[offset:offset + length]
        offset += length
        name = NAMES[kind - 1]
        result['event_counts'][name] = result['event_counts'].get(name, 0) + 1
        for_record += 1
        if kind in WORDS and len(data) != WORDS[kind] * 8:
            raise TraceError(f'{name}: incorrect field count')
        if pending_request is not None and kind not in (6, 13):
            raise TraceError('missing request packet')
        if pending_label and kind not in (17, 13):
            raise TraceError('missing application label')
        v = words(data) if kind not in (4, 6, 12, 17, 19) else []
        if kind == 1:
            if result.get('state') or not v[0] or not v[1] or v[0] > 8192 or v[1] > 8192 or v[2] not in (2, 4):
                raise TraceError('invalid/duplicate display state')
            result['state'] = v
            capabilities = v[7]
        elif kind == 2:
            result['animations'].append(dict(ns=ns, fields=v, check=result['checks'][-1] if result['checks'] else None))
        elif kind == 3:
            result['windows'].append(dict(ns=ns, fields=v))
        elif kind == 4:
            if len(data) < 40 or (len(data) - 32) % 8:
                raise TraceError('invalid RLE row')
            slot, y, width, height = struct.unpack_from('<qQQQ', data)
            if not width or width > 8192 or not height or height > 8192 or y >= height or not -19 <= slot < 1024:
                raise TraceError('invalid pixel geometry')
            x = 0
            row = bytearray()
            for count, pixel in struct.iter_unpack('<II', data[32:]):
                if not count or count > width - x:
                    raise TraceError('invalid RLE extent')
                x += count
                row.extend(struct.pack('<I', pixel) * count)
            if x != width:
                raise TraceError('incomplete RLE row')
            decoded += len(row)
            if decoded > 128 * 1024 * 1024:
                raise TraceError('decoded pixel budget exceeded')
            result['pixel_sha256'].update(data[:32])
            result['pixel_sha256'].update(row)
            result['pixel_rows'] += 1
        elif kind == 5:
            result['caches'].append(dict(ns=ns, fields=v))
        elif kind == 6:
            if pending_request is None:
                v = words(data)
                if len(v) != 3 or v[1] > 256 or v[2] > 16:
                    raise TraceError('invalid request metadata')
                pending_request = dict(ns=ns, slot=v[0], length=v[1], attachments=v[2])
            else:
                if len(data) != pending_request['length']:
                    raise TraceError('request length mismatch')
                pending_request['packet_hex'] = data.hex()
                result['requests'].append(pending_request)
                pending_request = None
        elif kind == 7:
            result['first_paints'].append(dict(ns=ns, slot=v[0], window=v[1], launched_ns=v[2], damage_ns=v[3],
                                                first_frame_ms=(v[3] - v[2]) // 1000000 if v[2] and v[3] >= v[2] else None))
        elif kind == 8:
            if frame is not None:
                raise TraceError('nested frame')
            frame = dict(begin_ns=v[4], record_begin_ns=ns, input=v, events=[], reduced=0,
                         offscreen_wc=bool(capabilities & 8), screen_height=result['state'][1])
        elif kind == 9:
            if frame is None:
                raise TraceError('frame end without begin')
            if v[24] < frame['begin_ns']:
                raise TraceError('invalid measured frame interval')
            frame.update(end_ns=v[24], record_end_ns=ns, observed_ns=v[24] - frame['begin_ns'], work=v)
            result['frames'].append(frame)
            frame = None
        elif kind == 10:
            if len(v) not in (3, 6, 11) or v[2] < v[1]:
                raise TraceError('invalid call interval')
            call = dict(ns=ns, fields=v, duration_ns=v[2] - v[1])
            result['calls'].append(call)
            if frame is not None:
                frame['events'].append((kind, v))
            operations.append((ns, kind, v))
        elif kind == 11:
            if v[1] < v[0]:
                raise TraceError('invalid wait interval')
            result['waits'].append(dict(ns=ns, begin_ns=v[0], end_ns=v[1], requested_ns=v[2], ready=signed(v[3])))
        elif kind == 12:
            try:
                line = data.decode('ascii')
            except UnicodeDecodeError as e:
                raise TraceError('invalid animation result') from e
            metrics = {k: int(n) for k, n in re.findall(r'\b(\w+)=(\d+)\b', line)}
            result['results'].append(dict(ns=ns, record=line.strip(), metrics=metrics))
        elif kind == 13:
            result.update(incomplete=bool(v[0]), motions=v[1], overhead_ns=v[2])
            if result['incomplete']:
                frame, pending_request, pending_label = None, None, False
            ended = True
        elif kind == 14:
            result['repaints'].append(dict(ns=ns, fields=v))
        elif kind == 15 and frame is not None:
            frame['reduced'] += v[0]
        elif kind == 17:
            if pending_label:
                if len(data) > 256:
                    raise TraceError('oversized application label')
                data.decode('utf-8', errors='strict')
                pending_label = False
            else:
                if len(data) != 8:
                    raise TraceError('invalid label slot')
                pending_label = True
        elif kind == 16:
            result['native'].append(dict(ns=ns, fields=v))
        elif kind == 18:
            if v[0] == 0 and signed(v[10]) >= 0:
                capabilities = v[10]
            operations.append((ns, kind, v))
        elif kind == 19:
            if len(data) < 64 or len(data) > 1048576:
                raise TraceError('invalid command batch')
            total, count, records = struct.unpack_from('<III', data, 8)
            if total != len(data) or count > 64 or records > len(data) or count * 128 > len(data) - records:
                raise TraceError('invalid command batch extent')
            operations.append((ns, kind, [struct.unpack_from('<HH7I', data, records + i * 128) for i in range(count)]))
        elif kind == 20:
            result['rates'].append(dict(ns=ns, fields=v))
        elif kind == 21:
            result['checks'].append(dict(ns=ns, hash=v[0], phase=v[1]))
        elif kind == 22:
            if len(v) not in (4, 5, 6, 7, 8, 10) or (len(v)>2 and v[2]<v[1]):
                raise TraceError('invalid GPU event')
            result['gpu'].append(dict(ns=ns, fields=v))
        elif kind == 23:
            operations.append((ns, kind, v))
        elif kind == 24:
            result['allocations'].append(dict(ns=ns, fields=v))
        elif kind == 25:
            result['gpu_states'].append(dict(ns=ns, fields=v))
        elif kind == 26:
            if v[0] > 1 or v[1] >= 64:
                raise TraceError('invalid GPU fingerprint')
            result['gpu_hashes'].append(dict(ns=ns, fields=v))
        elif kind == 27:
            if v[3] < v[2] or not 0 < v[4] <= 8192 or not 0 < v[5] <= 8192:
                raise TraceError('invalid pixel sampling interval')
            result['pixel_samples'].append(dict(ns=ns, fields=v))
    if not ended or frame is not None or pending_request is not None or pending_label:
        raise TraceError('unfinished trace')
    if result['incomplete'] and not allow_incomplete:
        raise TraceError('capture overflowed; reduce the workload/capture count')
    if not result.get('state') or not result['animations']:
        raise TraceError('missing state or animation')
    result['pixel_sha256'] = result['pixel_sha256'].hexdigest()
    # The renderer's measured interval starts before trace append/cache
    # traversal. Include operations in that interval, not just records
    # appearing after FRAME_BEGIN's append timestamp.
    for frame in result['frames']:
        frame['events'] = [(kind, values) for ns, kind, values in operations
                           if frame['begin_ns'] <= ns <= frame['end_ns']]
    result['records'] = for_record
    return result


def workload(frame):
    """The exact vector consumed by deskaccel_test.c trace-workload.

    No synthetic wallpaper/window/producer delay is supplied. Queue waits,
    scheduler interference and GPU times remain separately observed inputs.
    """
    f = frame['work']
    entries = engine_ops = engine_px = writes = bands = records = wc_px = wc_bands = replay_bytes = 0
    wc = frame.get('offscreen_wc', False)
    batch = None
    for kind, v in frame['events']:
        if kind == 10:
            op = v[0]
            if op < 0x20000:
                entries += 1
        elif kind == 18:
            op, _, _, _, _, w, h, _, _, _, error = v
            if op == 0 and signed(error) >= 0:
                wc = bool(error & 8)
            if signed(error) == 0 and op in (1, 2, 3, 7, 18):
                band_count = sum((h + 1024 // min(1024, w - x) - 1) // (1024 // min(1024, w - x))
                                 for x in range(0, w, 1024)) if op == 7 else 0
                if op == 7 and wc and signed(v[4]) >= frame.get('screen_height', 768):
                    wc_px += w * h
                    wc_bands += band_count
                    continue
                engine_ops += 1
                # Marked copies execute concurrently; marker waits are
                # observed separately, as in the original host model.
                if op != 18:
                    engine_px += w * h
                if op == 7:
                    writes += w * h
                    bands += band_count
        elif kind == 19:
            batch = v
        elif kind == 23:
            if batch is None or v[2] > len(batch):
                raise TraceError('batch reply does not match submission')
            count = v[2]
            records += count
            engine_ops += count
            # FILL/COPY/MONO are the T23 native command set. WRITE traffic
            # already appears in replay_bytes; do not charge it twice.
            for opcode, _, _, _, _, _, _, w, h in batch[:count]:
                if opcode in (1, 2, 5):
                    engine_px += w * h
                else:
                    replay_bytes += w * h * 4
            batch = None
    return [*f[:4], replay_bytes, f[12], frame['reduced'], entries, engine_ops, engine_px,
            writes, bands, records, int(bool(f[21]) and f[17] >= 256), wc_px, wc_bands]


def summarize(trace):
    names = {}
    manifest = ROOT / 'config/area-selftest.lst'
    for line in manifest.read_text().splitlines():
        match = re.match(r'^check\s+(\S+)', line)
        if match:
            value = 2166136261
            for byte in match[1].encode():
                value = ((value ^ byte) * 16777619) & 0xffffffff
            names[value] = match[1]
    comparisons = []
    animations = trace['animations']
    for i, animation in enumerate(animations):
        start = animation['ns']
        end = animations[i + 1]['ns'] if i + 1 < len(animations) else 1 << 64
        frames = [f for f in trace['frames'] if start <= f['begin_ns'] < end]
        results = [r for r in trace['results'] if start <= r['ns'] < end]
        check = animation['check']
        metrics = results[-1]['metrics'] if results else None
        classification = None
        if metrics and all(k in metrics for k in ('frames', 'fps', 'frame_max_us', 'image', 'duration_ms')):
            classification = ('image_missing' if not metrics['image'] else
                              'anim_fps_low' if metrics['fps'] < 50 else
                              'anim_frame_slow' if metrics['frame_max_us'] >= 20000 else
                              'anim_frames_low' if metrics['frames'] < metrics['duration_ms'] * 60 // 1000 - 1 else 'pass')
        comparisons.append(dict(check=names.get(check['hash']) if check else None,
                                check_hash=check['hash'] if check else None,
                                animation=animation['fields'], observed_result=metrics,
                                observed_area_classification=classification,
                                observed_frame_max_ns=max((f['observed_ns'] for f in frames), default=None),
                                model_work_max_ns=max((f['model_work_ns'] for f in frames if 'model_work_ns' in f), default=None),
                                first_paints=[p for p in trace['first_paints'] if p['ns'] <= start and
                                              p['slot'] == animation['fields'][1]][-1:]))
    trace['comparison'] = comparisons


def price_with_model(traces, binary):
    frames = [f for t in traces for f in t['frames']]
    vectors = [workload(f) for f in frames]
    run = subprocess.run([str(binary)], input=''.join(' '.join(map(str, v)) + '\n' for v in vectors),
                         text=True, capture_output=True, timeout=120,
                         env={**os.environ, 'DESKACCEL_ONLY': 'trace-workload'})
    if run.returncode:
        raise TraceError(f'host model failed: {run.stderr[-2000:]}')
    try:
        prices = [int(x) for x in run.stdout.splitlines()]
    except ValueError as e:
        raise TraceError('invalid host model output') from e
    if len(prices) != len(frames):
        raise TraceError('host model omitted frames')
    for frame, vector, price in zip(frames, vectors, prices):
        frame['model_vector'] = vector
        frame['model_work_ns'] = price
        frame['observed_minus_model_ns'] = frame['observed_ns'] - price


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('traces', nargs='+', type=Path)
    parser.add_argument('--model', type=Path, help='existing deskaccel_test executable')
    parser.add_argument('--production-model', action='store_true', help='compile the current host model once')
    parser.add_argument('--output', type=Path)
    parser.add_argument('--inspect-incomplete', action='store_true', help='inspect only; exits 1 on overflow')
    args = parser.parse_args(argv)
    if args.model and args.production_model:
        parser.error('choose --model or --production-model')
    try:
        traces = [read_trace(p, args.inspect_incomplete) for p in args.traces]
        if any(t['incomplete'] for t in traces) and (args.model or args.production_model):
            raise TraceError('incomplete input cannot drive the model')
        if args.production_model:
            sys.path.insert(0, str(ROOT / 'tests/host'))
            from desktop import test_deskaccel as accel
            accel.DeskAccelTests.setUpClass()
            try:
                builder = accel.DeskAccelTests()
                binary = builder.build(None, 'deskaccel_test.c', ('-fno-builtin-memcmp', '-Wl,--wrap=memcmp'))
                price_with_model(traces, binary)
            finally:
                accel.DeskAccelTests.tearDownClass()
        elif args.model:
            price_with_model(traces, args.model.resolve())
        for trace in traces:
            summarize(trace)
        report = dict(schema='awl-replay-1', replay='captured-operation-costs',
                      counterfactual_prediction=False, traces=traces)
        text = json.dumps(report, indent=2) + '\n'
        if args.output:
            args.output.write_text(text)
        else:
            sys.stdout.write(text)
        return int(any(t['incomplete'] for t in traces))
    except (OSError, TraceError, UnicodeError) as e:
        print(f'animation replay refused: {e}', file=sys.stderr)
        return 1


if __name__ == '__main__':
    raise SystemExit(main())
