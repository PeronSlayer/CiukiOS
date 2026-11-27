#!/usr/bin/env python3
"""Private generic sustained-play plans and static/runtime demand verification.

This module never executes a PE, downloads media, builds an image or starts
QEMU. The existing title runner owns collection; missing evidence stays open.
"""
import argparse
import hashlib
import json
from pathlib import Path
import re
import sys

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT))
sys.path.insert(0, str(Path(__file__).resolve().parent))
from scripts.win32 import acceptance_census as ac, census
from evidence import EvidenceError

PATHS = {'2d', '3d', 'network', 'audio', 'input', 'intro', 'exit'}
# fx-bc-q3gate: a path a record may declare not applicable, with a reason.
# Only the intro/media path qualifies: a title that decodes its intro inside
# its own renderer (no VCM/AVI/MCI decode) exercises no system media path.
NOT_APPLICABLE = {'intro'}
RECORD_FIELDS = {'id', 'probe', 'scene', 'paths', 'binaries', 'requirements', 'exit_codes', 'providers',
                 'coverage', 'hardware_policy', 'payload_sha256'}
OPTIONAL_FIELDS = {'observer', 'not_applicable', 'capture', 'application_local'}
BUILD_MANIFEST = 'build/f0/build-manifest.json'
PRIVATE = 'legacy/local/win32-play'
TOKEN = r'[A-Za-z0-9_.@?$:#-]+'
DIGEST = r'[0-9a-f]{64}'


def require(ok, reason):
    if not ok:
        raise ValueError(reason)


def local_file(name, root=ROOT, prefix=None):
    require(isinstance(name, str) and name and not Path(name).is_absolute(), 'relative input path required')
    path = Path(root) / name
    require('..' not in Path(name).parts, 'parent traversal in input path')
    require(path.resolve().is_relative_to(Path(root).resolve()), 'input escapes worktree')
    if prefix:
        require(path.resolve().is_relative_to((Path(root) / prefix).resolve()), 'private plan location required')
    for part in [path, *path.parents]:
        if part == Path(root):
            break
        require(not part.is_symlink(), 'symlink in play input')
    return path


def validate(data):
    require(isinstance(data, dict) and set(data) == {'schema_version', 'records'} and
            data['schema_version'] == 1, 'play plan schema')
    rows = data['records']
    require(isinstance(rows, list) and 1 <= len(rows) <= 64, '1..64 private records required')
    seen, paths = set(), set()
    for r in rows:
        require(isinstance(r, dict) and set(r) - OPTIONAL_FIELDS == RECORD_FIELDS, 'play record fields')
        require(isinstance(r['id'], str) and re.fullmatch(r'play-[0-9]{2}', r['id']) and
                r['id'] not in seen, 'unique generic play-NN id required')
        seen.add(r['id'])
        require(isinstance(r['probe'], str) and re.fullmatch(r'win32-[a-z0-9-]+', r['probe']), 'play probe')
        require(isinstance(r['scene'], str) and re.fullmatch(r'[a-z0-9-]+', r['scene']), 'play scene')
        require(isinstance(r['payload_sha256'], str) and re.fullmatch(DIGEST, r['payload_sha256']), 'play payload identity')
        excused = not_applicable(r)
        require(isinstance(r['paths'], list) and all(isinstance(p, str) for p in r['paths']) and
                len(r['paths']) == len(set(r['paths'])) and
                set(r['paths']) <= PATHS and {'audio', 'input', 'intro', 'exit'} - set(excused) <= set(r['paths']) and
                not set(excused) & set(r['paths']) and
                bool({'2d', '3d'} & set(r['paths'])), 'play path categories')
        # Only observed paths cover the plan; an excused path covers nothing.
        paths.update(r['paths'])
        if 'capture' in r:
            validate_capture(r['capture'])
        if 'observer' in r:
            validate_observer(r['observer'])
        require(isinstance(r['exit_codes'], list) and r['exit_codes'] and
                all(type(c) is int for c in r['exit_codes']), 'documented natural exit codes')
        require(isinstance(r['binaries'], list) and r['binaries'], 'hash-pinned PE inputs required')
        names = set()
        for b in r['binaries']:
            require(isinstance(b, dict) and set(b) == {'path', 'sha256'} and
                    isinstance(b['sha256'], str) and re.fullmatch(DIGEST, b['sha256']), 'PE identity')
            require(isinstance(b['path'], str) and b['path'] not in names, 'unique PE input path')
            names.add(b['path'])
        require(isinstance(r['requirements'], list), 'demand rules list')
        rules = set()
        for rule in r['requirements']:
            require(isinstance(rule, dict) and set(rule) == {'dll', 'symbol', 'required', 'reason'}, 'demand rule fields')
            require(isinstance(rule['dll'], str) and re.fullmatch(TOKEN, rule['dll']) and
                    rule['dll'] == rule['dll'].lower() and isinstance(rule['symbol'], str) and
                    re.fullmatch(TOKEN, rule['symbol']), 'DLL/export rule tokens')
            key = rule['dll'], rule['symbol']
            require(key not in rules and type(rule['required']) is bool and
                    isinstance(rule['reason'], str) and bool(rule['reason'].strip()), 'unique reasoned demand disposition')
            rules.add(key)
        for field in ('providers', 'coverage'):
            require(isinstance(r[field], list) and r[field] and
                    all(isinstance(p, str) and p for p in r[field]), 'provider/coverage inputs required')
        if 'application_local' in r:
            validate_application_local(r)
        if r['hardware_policy'] is not None:
            validate_hardware_policy(r['hardware_policy'])
    require(paths == PATHS, 'plan must cover 2D/3D/network/audio/input/intro/natural exit')
    return data



def not_applicable(record):
    """{path: reason} of the record's explicit not-applicable declarations.

    A declared path still needs its own observation (missing is not_run); a
    path is excused only by a reasoned per-record entry, never by default.
    """
    rows = record.get('not_applicable', [])
    require(isinstance(rows, list) and len(rows) <= len(NOT_APPLICABLE), 'not-applicable list')
    result = {}
    for row in rows:
        require(isinstance(row, dict) and set(row) == {'path', 'reason'} and row['path'] in NOT_APPLICABLE and
                row['path'] not in result and isinstance(row['reason'], str) and len(row['reason'].strip()) >= 16,
                'reasoned not-applicable path')
        result[row['path']] = row['reason']
    return result


CAPTURE_FIELDS = {'script', 'screens', 'checkpoints', 'progress', 'edition'}


def validate_capture(value):
    """Shape of the private capture block: the title-specific input script,
    screen checks, checkpoints and progress of the generic `f5:win32-play`
    case. win32_runner validates the merged case completely."""
    require(isinstance(value, dict) and {'script', 'screens', 'checkpoints'} <= set(value) <= CAPTURE_FIELDS,
            'capture fields')
    require(isinstance(value['script'], str) and Path(value['script']).parts[:3] == tuple(PRIVATE.split('/')) and
            value['script'].endswith('.json'), 'private capture script')
    require(isinstance(value['screens'], dict) and isinstance(value['checkpoints'], list), 'capture screens/checkpoints')
    require(value.get('edition') is None or isinstance(value['edition'], str), 'capture edition')
    return value


# Private run-disk parameters for the guest observer. No title/media knowledge.
PATH_ORDER = ('2d', '3d', 'audio', 'input', 'intro', 'network', 'exit')


def validate_observer(value):
    require(isinstance(value, dict) and set(value) == {'exe', 'renderer', 'play_ms',
        'progress_address', 'progress_start', 'checkpoint', 'inputs'}, 'observer fields')
    require(isinstance(value['exe'], str) and re.fullmatch(r'[A-Za-z]:\\[A-Za-z0-9_. \\-]{1,255}', value['exe']), 'observer DOS image path')
    require(value['renderer'] in ('ddraw', 'gdi', 'gl'), 'observer presentation source')
    require(type(value['play_ms']) is int and 180000 <= value['play_ms'] <= 480000, 'observer play interval')
    require(type(value['progress_address']) is int and 0 < value['progress_address'] <= 0x7ffffffb and
            value['progress_address'] % 4 == 0, 'observer aligned workload counter')
    require(type(value['progress_start']) is int and 0 <= value['progress_start'] <= 0xffffffff, 'observer start counter')
    require(isinstance(value['checkpoint'], str) and re.fullmatch('[a-z0-9-]{1,31}', value['checkpoint']), 'observer checkpoint token')
    require(isinstance(value['inputs'], list) and 1 <= len(value['inputs']) <= 32, 'observer input budget')
    ids = set()
    for item in value['inputs']:
        require(isinstance(item, dict) and set(item) == {'id', 'message', 'key'} and
                all(type(v) is int and 0 <= v <= 0xffffffff for v in item.values()) and
                item['id'] > 0 and item['id'] not in ids and
                (0x100 <= item['message'] <= 0x109 or 0x200 <= item['message'] <= 0x20e or 0x10000 <= item['message'] <= 0x10005), 'observer input receipt')
        ids.add(item['id'])
    return value


def observer_parameters(record):
    value = validate_observer(record.get('observer'))
    require(len(record['exit_codes']) == 1 and -0x80000000 <= record['exit_codes'][0] <= 0xffffffff,
            'observer needs one documented exit code')
    rows = {'observe_exe': value['exe'], 'renderer': ('ddraw', 'gdi', 'gl').index(value['renderer']),
            'play_ms': value['play_ms'], 'progress_address': value['progress_address'],
            'progress_start': value['progress_start'], 'checkpoint': value['checkpoint'],
            'paths': sum(1 << i for i, path in enumerate(PATH_ORDER) if path in record['paths']),
            'exit_code': record['exit_codes'][0] & 0xffffffff, 'exit_signed': int(record['exit_codes'][0] < 0), 'input_count': len(value['inputs'])}
    for i, item in enumerate(value['inputs']):
        rows.update({f'input{i}_{key}': val for key, val in item.items()})
    text = ''.join(f'{key}={val}\r\n' for key, val in rows.items())
    require(len(text) <= 3000, 'observer parameter budget')
    return text


def load(spec, root=ROOT):
    require(isinstance(spec, dict) and set(spec) == {'manifest', 'record'}, 'play gate reference')
    path = local_file(spec['manifest'], root, PRIVATE)
    require(path.is_file(), 'private sustained-play workload missing in this checkout: ' + spec['manifest'])
    require(path.stat().st_size <= 1024*1024, 'private plan size cap')
    data = validate(json.loads(path.read_text()))
    rows = [r for r in data['records'] if r['id'] == spec['record']]
    require(len(rows) == 1, 'private play record absent')
    return rows[0]


def validate_application_local(record):
    value = record['application_local']
    require(isinstance(value, dict) and set(value) == {'directory', 'dlls'}, 'application-local fields')
    prefix = PRIVATE + '/' + record['id'] + '/installed'
    directory = value['directory']
    require(isinstance(directory, str) and (directory == prefix or directory.startswith(prefix + '/')),
            'application-local installed directory')
    require(isinstance(value['dlls'], list) and len(value['dlls']) <= 256, 'application-local DLL list')
    names = set()
    for pin in value['dlls']:
        require(isinstance(pin, dict) and set(pin) == {'path', 'sha256'} and
                isinstance(pin['path'], str) and Path(pin['path']).parent.as_posix() == directory and
                Path(pin['path']).suffix.lower() == '.dll' and Path(pin['path']).name.lower() not in names and
                isinstance(pin['sha256'], str) and re.fullmatch(DIGEST, pin['sha256']), 'application-local DLL pin')
        names.add(Path(pin['path']).name.lower())
    require(any(Path(b['path']).parent.as_posix() == directory and Path(b['path']).suffix.lower() == '.exe'
                for b in record['binaries']), 'application-local directory must contain a pinned application EXE')
    return value


def application_binaries(record):
    # A DLL's imports are part of demand too, including delay imports.
    result = {b['path']: b for b in record['binaries']}
    for pin in record.get('application_local', {}).get('dlls', []):
        require(pin['path'] not in result or result[pin['path']] == pin, 'conflicting application-local PE pin')
        result[pin['path']] = pin
    return list(result.values())


def resolver_for(record, root=ROOT):
    providers = [local_file(p, root) for p in record['providers']]
    coverage = [local_file(p, root) for p in record['coverage']]
    require(all(p.is_dir() for p in providers) and all(p.is_file() for p in coverage), 'provider evidence absent')
    # The tracked reviewed classification joins every plan: each entry is
    # verified against its source when loaded and binds to its provider kind.
    classification = Path(root) / ac.CLASSIFICATION
    resolver = ac.Resolver(providers, coverage, [classification] if classification.is_file() else [], root)
    if 'application_local' in record:
        value = validate_application_local(record)
        directory = local_file(value['directory'], root, PRIVATE)
        require(directory.is_dir(), 'application-local installed directory absent')
        pins = {Path(p['path']).name.lower(): p for p in value['dlls']}
        paths = {name: local_file(pin['path'], root, PRIVATE) for name, pin in pins.items()}
        if directory.is_dir():
            for path in directory.iterdir():
                if path.suffix.lower() == '.dll':
                    local_file(path.relative_to(root).as_posix(), root, PRIVATE)
                    require(path.name.lower() not in paths or paths[path.name.lower()] == path,
                            'ambiguous application-local DLL name')
                    paths[path.name.lower()] = path
        for name, path in sorted(paths.items()):
            pin = pins.get(name)
            resolver.application_local(path, pin['sha256'] if pin else None, path.relative_to(root).as_posix())
    return resolver


def static_demand(record, resolver, root=ROOT):
    result = []
    for binary in application_binaries(record):
        path = local_file(binary['path'], root)
        if path.name.lower() in resolver.local_errors:
            continue  # The provider error is retained as missing evidence below.
        raw = path.read_bytes()
        require(hashlib.sha256(raw).hexdigest() == binary['sha256'], 'play PE hash mismatch')
        metadata = census.inspect(raw)
        for imported in metadata['imports']:
            for symbol in imported['symbols']:
                result.append({'source': imported['kind'], 'binary_sha256': binary['sha256'],
                               'dll': imported['dll'].lower(), 'symbol': symbol,
                               **resolver.resolve(imported['dll'], symbol)})
    return result


def provider_binding(resolver, image_sha256, root=ROOT):
    """Whether the resolved builtin store is the one the identified image
    carries (build-manifest `win32.manifest_sha256`, the store the image
    builder installs). Another image or no build manifest stays unverified."""
    stores = sorted({s['sha256'] for s in resolver.stores})
    try:
        manifest = json.loads((Path(root) / BUILD_MANIFEST).read_text())
    except (OSError, ValueError):
        return {'status': 'unverified', 'reason': 'build manifest absent', 'stores': stores}
    if not isinstance(manifest, dict) or manifest.get('image_sha256') != image_sha256:
        return {'status': 'unverified', 'reason': 'build manifest describes another image', 'stores': stores}
    expected = (manifest.get('win32') or {}).get('manifest_sha256')
    return {'status': 'match' if expected in stores else 'mismatch', 'image_store_sha256': expected, 'stores': stores}


def lan_fixture(host, image_sha256, root=ROOT):
    """The owner's accepted multiplayer proof is the authored lan-t23 suite."""
    name = host.get('lan_fixture_result')
    if name is None:
        return None
    path = local_file(name, root)
    require(path.stat().st_size <= 16*1024*1024, 'LAN result size cap')
    raw = path.read_bytes(); result = json.loads(raw)
    require(isinstance(result, dict) and isinstance(result.get('image'), dict) and
            isinstance(result.get('guests'), list) and isinstance(result.get('pes'), dict), 'LAN result fields')
    require(result.get('suite') == 'lan-t23', 'authored LAN suite identity')
    cases = json.loads((Path(root) / 'tests/suites/lan-t23.json').read_text())['cases']
    recipes = [c for c in cases if c['id'] == result.get('case') and c.get('lan_live')]
    require(len(recipes) == 1, 'unknown authored LAN fixture')
    expected = {g['id'] for g in recipes[0]['guests']}
    require(result.get('image', {}).get('sha256') == image_sha256 and
            result['image'].get('sha256_after') == image_sha256, 'LAN image mismatch')
    children = result.get('guests', [])
    hashes = result.get('pes', {})
    require(set(hashes) == {'lan2-ipx.exe', 'lan2-directplay.exe', 'lan2-departure.exe'} and
            all(isinstance(v, str) and re.fullmatch(DIGEST, v) for v in hashes.values()), 'authored LAN PE identities')
    passed = (result.get('outcome') == 'pass' and result.get('cleanup', {}).get('clean') is True and
              len(children) == len(expected) and {c.get('case') for c in children} == expected and
              all(c.get('evidence', {}).get('outcome') == 'pass' and
                  c['evidence'].get('cleanup', {}).get('clean') is True and
                  c['evidence'].get('image', {}).get('sha256') == image_sha256 and
                  c['evidence'].get('lan_fixture', {}).get('pes') == hashes for c in children))
    return {'outcome': 'pass' if passed else 'fail', 'case': result['case'],
            'sha256': hashlib.sha256(raw).hexdigest(), 'pes': hashes}


def demand(record, parser, resolver, root=ROOT):
    rows = static_demand(record, resolver, root)
    missing, failures = [], []
    pids = {r['pid'] for r in parser.records if r.get('case') == 'process' and r['op'] == 'start'}
    # Include child Win32 processes observed during the dedicated workload run.
    pids.update(r['pid'] for r in parser.kernel['start'] if 'pid' in r)
    require(pids, 'no workload process identity')
    trace = parser.kernel['demand']
    for pid in sorted(pids):
        own = [r for r in trace if r.get('pid') == pid]
        require(all(r.get('op') in ('begin', 'end', 'library', 'lookup', 'overflow') for r in own), 'unknown demand operation')
        begin = [i for i, r in enumerate(own) if r.get('op') == 'begin' and r.get('version') == '1']
        end = [i for i, r in enumerate(own) if r.get('op') == 'end']
        observations = [r for r in own if r.get('op') in ('library', 'lookup')]
        if begin != [0] or end != [len(own)-1] or not own:
            missing.append('complete_demand_trace_pid_' + pid)
        else:
            summary = own[-1]
            require(set(own[0]) == {'kind', 'pid', 'op', 'version'} and
                    set(summary) == {'kind', 'pid', 'op', 'count', 'dropped'}, 'malformed demand envelope')
            if summary.get('count') != str(len(observations)) or summary.get('dropped') != '0':
                missing.append('lossless_demand_trace_pid_' + pid)
        if any(r.get('op') == 'overflow' for r in own) or parser.kernel_dropped:
            missing.append('demand_overflow')
        keys = set()
        for observed in observations:
            require(set(observed) == {'kind', 'pid', 'op', 'dll', 'symbol', 'ok'} and
                    observed['ok'] in ('0', '1') and re.fullmatch(TOKEN, observed['dll']) and
                    re.fullmatch(TOKEN, observed['symbol']), 'malformed runtime demand')
            dll, symbol = observed['dll'].lower(), observed['symbol']
            key = observed['op'], dll, symbol, observed['ok']
            require(key not in keys, 'duplicate demand observation')
            keys.add(key)
            if dll in resolver.local_errors:
                resolved = resolver.resolve(dll, symbol)
            elif observed['op'] == 'library':
                resolution = ('unsupported' if observed['ok'] == '0' else
                              'implemented' if dll in resolver.exports else 'unresolved')
                resolved = {'resolution': resolution}
            else:
                resolved = resolver.resolve(dll, symbol)
                if observed['ok'] == '0':
                    resolved = {**resolved, 'resolution': 'unsupported', 'reason': 'runtime-lookup-failed'}
            rows.append({'source': observed['op'], 'pid': pid, 'dll': dll, 'symbol': symbol, **resolved})
    for stub in parser.kernel['stub']:
        if stub.get('pid') not in pids:
            continue
        dll, sep, symbol = stub.get('name', '').partition('!')
        require(sep and re.fullmatch(TOKEN, dll) and re.fullmatch(TOKEN, symbol), 'malformed stub demand')
        rows.append({'source': 'stub', 'pid': stub['pid'], 'dll': dll.lower(), 'symbol': symbol,
                     'resolution': 'unsupported', 'reason': 'runtime-stub-hit'})
    for stub in parser.records:
        if stub.get('case') == 'stub':
            rows.append({'source': 'stub', 'pid': stub['pid'], 'dll': stub.get('dll', 'unknown').lower(),
                         'symbol': stub['name'], 'resolution': 'unsupported', 'reason': 'observer-stub-hit'})
    rules = {(r['dll'], r['symbol']): r for r in record['requirements']}
    def aliases(dll, symbol):
        entry = resolver.exports.get(dll, {}).get(symbol)
        return {symbol, *entry['names'], '#' + str(entry['ordinal'])} if entry else {symbol}
    for row in rows:
        # Apply dispositions to ordinal/name aliases of the same PE export.
        matches = [rules[row['dll'], name] for name in sorted(aliases(row['dll'], row['symbol'])) if (row['dll'], name) in rules]
        require(len({r['required'] for r in matches}) <= 1, 'conflicting ordinal/name dispositions')
        rule = matches[0] if matches else None
        row['required'] = rule['required'] if rule else True
        row['disposition'] = rule['reason'] if rule else 'undisposed demand defaults to required'
        if not row['required']:
            continue
        identity = row['dll'] + '!' + row['symbol']
        if row['resolution'] in ('W21 stub', 'W24 refusal', 'unsupported'):
            failures.append(identity)
        elif row['resolution'] != 'implemented':
            missing.append('coverage_' + identity)
    # A declared branch absent from both static and dynamic demand remains
    # open. Path records separately require actual workload progress.
    for key, rule in rules.items():
        if rule['required'] and not any(r['dll'] == key[0] and key[1] in aliases(r['dll'], r['symbol']) for r in rows):
            missing.append('runtime_branch_' + '!'.join(key))
    missing.extend(reason + ':' + name for name, reason in sorted(resolver.local_errors.items()))
    return {'rows': rows, 'failures': sorted(set(failures)), 'missing': sorted(set(missing)), 'providers': resolver.inputs}


def validate_hardware_policy(policy):
    require(isinstance(policy, dict) and set(policy) == {'reference', 'loading_epochs'}, 'relative T23 hardware policy')
    spec = policy['reference']
    require(isinstance(spec, dict) and set(spec) == {'manifest', 'record', 'serial', 'identity'}, 'T23 reference capture')
    epochs = policy['loading_epochs']
    require(isinstance(epochs, list) and len(epochs) <= 64, 'recorded loading epochs')
    previous = 0
    for epoch in epochs:
        require(isinstance(epoch, dict) and set(epoch) == {'start_ms', 'end_ms'} and
                all(type(v) is int for v in epoch.values()) and
                previous <= epoch['start_ms'] < epoch['end_ms'] <= 480000, 'ordered loading epochs in play-relative guest ms')
        previous = epoch['end_ms']
    return policy


def timing_measurements(measurements, begin, end):
    rows = [r for r in measurements if r.get('case') == 'timing']
    gaps = [r for r in measurements if r.get('case') == 'gap']
    require(len(rows) == 1, 'frame timing summary absent or duplicated')
    row = rows[0]
    require(int(row['p10_us']) > 0 and int(row['gap_dropped']) == 0 and int(row['gap_count']) == len(gaps),
            'frame timing incomplete or overflowed')
    previous = begin
    for gap in gaps:
        a, b = int(gap['start_ms']), int(gap['end_ms'])
        require(gap['pid'] == row['pid'] and previous <= a < b <= end and b - a > 250, 'frame gap interval')
        previous = b
    return row, gaps


def hardware_verdict(record, parser, root):
    missing, failures = [], []
    policy = record['hardware_policy']
    if policy is None:
        return {'missing': ['lead_hardware_policy'], 'failures': []}
    validate_hardware_policy(policy)
    reference = None
    try:
        spec = policy['reference']
        require(spec['record'] == record['id'], 'T23 reference describes another record')
        identity = json.loads(local_file(spec['identity'], root, PRIVATE).read_text())
        require(identity.get('profile') == 't23', 'T23 hardware reference required')
        require(re.fullmatch(DIGEST, str((identity.get('source') or {}).get('serial_sha256'))),
                'T23 reference serial hash required')
        reference = verify_capture(spec, parser.image_sha256, root)
        require(reference['outcome'] == 'pass' and reference['payload_sha256'] == parser.payload_sha256,
                'T23 reference must pass for the same payload and build')
        play = parser.segments['play']
        current, gaps = timing_measurements(parser.records, play['begin'], play['end'])
        prior = reference['segments']['play']
        baseline, _ = timing_measurements(reference['measurements'], prior['begin'], prior['end'])
        fps = [r for r in parser.records if r.get('case') == 'fps' and r.get('segment') == 'play']
        ref_fps = [r for r in reference['measurements'] if r.get('case') == 'fps' and r.get('segment') == 'play']
        require(len(fps) == len(ref_fps) == 1 and int(ref_fps[0]['avg_milli']) > 0, 'reference FPS observation')
        if int(fps[0]['avg_milli']) * 100 < int(ref_fps[0]['avg_milli']) * 80:
            failures.append('hardware_average_fps')
        if int(current['p10_us']) * 100 > int(baseline['p10_us']) * 125:
            failures.append('hardware_p10_frame_time')
        for gap in gaps:
            cursor = int(gap['start_ms']) - play['begin']
            end = int(gap['end_ms']) - play['begin']
            uncovered = []
            for epoch in policy['loading_epochs']:
                if epoch['end_ms'] <= cursor or epoch['start_ms'] >= end:
                    continue
                uncovered.append(max(0, epoch['start_ms'] - cursor))
                cursor = max(cursor, epoch['end_ms'])
            uncovered.append(max(0, end - cursor))
            if max(uncovered) > 250:
                failures.append('hardware_frame_gap')
    except (ValueError, OSError, EvidenceError, KeyError) as error:
        missing.append('hardware_reference_or_timing: ' + str(error))
    return {'missing': missing, 'failures': sorted(set(failures)),
            'reference': None if reference is None else {k: reference[k] for k in
                ('image_sha256', 'payload_sha256', 'serial_sha256', 'identity_sha256')}}


def evaluate(record, parser, host, resolver, root=ROOT, *, hardware=False, focus=False, uninstall=False,
             timeout=False, installer_exit_codes=(0,)):
    optional = set()
    for rule in record['requirements']:
        if not rule['required']:
            optional.add(rule['dll'] + '!' + rule['symbol'])
            entry = resolver.exports.get(rule['dll'], {}).get(rule['symbol'])
            if entry:
                optional.update(rule['dll'] + '!' + n for n in [*entry['names'], '#' + str(entry['ordinal'])])
    base = parser.verdict(host, tier='titles', focus=focus, uninstall=uninstall,
                          exit_codes=tuple(record['exit_codes']), hardware=False, optional_stubs=optional, timeout=timeout,
                          installer_exit_codes=installer_exit_codes)
    require(parser.probe == record['probe'] and parser.scene == record['scene'] and
            parser.payload_sha256 == record['payload_sha256'], 'play record identity mismatch')
    coverage = demand(record, parser, resolver, root)
    missing, failures = list(coverage['missing']), list(coverage['failures'])
    hardware_result = hardware_verdict(record, parser, root) if hardware else None
    if hardware_result:
        missing.extend(hardware_result['missing'])
        failures.extend(hardware_result['failures'])
    binding = provider_binding(resolver, parser.image_sha256, root)
    if binding['status'] == 'mismatch':
        failures.append('provider_store_image_mismatch')
    excused = not_applicable(record)
    for kind in excused:
        # An excused path is not required; an observed failure still counts.
        if any(r.get('case') == 'path' and r['kind'] == kind and r['status'] == 'FAIL' for r in parser.records):
            failures.append('path_' + kind)
    network = lan_fixture(host, parser.image_sha256, root) if 'network' in record['paths'] else None
    # Require observed path completion independently of the demand census.
    for kind in record['paths']:
        if kind == 'network' and network is not None:
            if network['outcome'] != 'pass':
                failures.append('authored_lan_fixture')
            continue
        observations = [r for r in parser.records if r.get('case') == 'path' and r['kind'] == kind]
        segments = ('exit',) if kind == 'exit' else ('start', 'play') if kind == 'intro' else ('play',)
        if any(r['status'] == 'FAIL' for r in observations):
            failures.append('path_' + kind)
        elif not observations or any(r['status'] != 'PASS' or r['segment'] not in segments for r in observations):
            missing.append('path_' + kind)
    cpu = [r for r in parser.records if r.get('case') == 'cpu' and r['segment'] == 'play']
    duration = parser.segments.get('play', {}).get('end', 0) - parser.segments.get('play', {}).get('begin', 0)
    if len(cpu) != 1:
        missing.append('cpu_play_sample')
    elif int(cpu[0]['elapsed_ms']) != duration:
        failures.append('cpu_sample_duration')
    # A normal process exit must be observed, not merely an acceptable code
    # from a forced close or timeout. The base verdict checks ledger recovery.
    exits = parser.kernel['exit']
    if not exits or any(r.get('reason') != 'normal' for r in exits):
        failures.append('natural_exit')
    if base['outcome'] == 'fail' or failures:
        outcome = 'fail'
    elif base['outcome'] != 'pass' or missing:
        outcome = 'not_run'
    else:
        outcome = 'pass'
    return {'record': record['id'], 'image_sha256': parser.image_sha256,
            'payload_sha256': parser.payload_sha256, 'outcome': outcome,
            'base': base, 'hardware': hardware_result, 'segments': parser.segments, 'demand': coverage, 'network': network, 'provider_binding': binding,
            'not_applicable': excused, 'failures': sorted(set(failures)),
            'missing': sorted(set(missing)), 'measurements': [r for r in parser.records if r.get('case') in
                ('fps', 'timing', 'gap', 'audio', 'commit', 'cpu', 'input', 'path', 'shim', 'frames')]}


def verify_capture(spec, image_sha256, root=ROOT, *, hardware=False):
    """Re-evaluate original evidence, rather than trust a saved PASS boolean."""
    require(isinstance(spec, dict) and set(spec) == {'manifest', 'record', 'serial', 'identity'}, 'play capture reference')
    record = load({k: spec[k] for k in ('manifest', 'record')}, root)
    identity_path = local_file(spec['identity'], root, PRIVATE)
    serial_path = local_file(spec['serial'], root)
    require(identity_path.stat().st_size <= 1024*1024 and serial_path.stat().st_size <= 64*1024*1024, 'play capture size cap')
    identity = json.loads(identity_path.read_text())
    require(isinstance(identity, dict) and {'run', 'probe', 'image_sha256', 'payload_sha256', 'scene', 'host_checks'} <= identity.keys()
            and isinstance(identity['host_checks'], dict), 'play capture identity fields')
    require(identity['image_sha256'] == image_sha256, 'play capture image mismatch')
    from win32_evidence import Parser
    parser = Parser(identity['run'], identity['probe'], identity['image_sha256'],
                    identity['payload_sha256'], identity['scene'])
    digest = hashlib.sha256()
    with serial_path.open('rb') as capture:
        for line in capture:
            digest.update(line)
            parser.observe_line(line)
            parser.feed(line)
    source_pin = (identity.get('source') or {}).get('serial_sha256')
    require(source_pin is None or source_pin == digest.hexdigest(), 'play serial differs from identity pin')
    result = evaluate(record, parser, identity['host_checks'], resolver_for(record, root), root, hardware=hardware)
    result['serial_sha256'] = digest.hexdigest()
    result['identity_sha256'] = hashlib.sha256(identity_path.read_bytes()).hexdigest()
    return result


def capture_data(result_path, record):
    result_path = Path(result_path)
    require(result_path.stat().st_size <= 16*1024*1024, 'play result size cap')
    result = json.loads(result_path.read_text())
    win32 = result.get('win32') or {}
    require(result.get('probe') == record['probe'] == 'win32-play' and
            result.get('selector') == 'f5:win32-play run=' + str(result.get('run_id')), 'capture run is not the generic play probe')
    require(win32.get('tier') == 'titles' and win32.get('workload') == record['id'] and win32.get('scene') == record['scene'],
            'capture run is not this play record')
    require(win32.get('payload_sha256') == record['payload_sha256'], 'capture payload differs from the private plan')
    image = result.get('image') or {}
    require(re.fullmatch(DIGEST, str(image.get('sha256'))) and image.get('sha256_after') == image['sha256'] and
            win32.get('image_sha256') == image['sha256'], 'capture image identity')
    require(isinstance(win32.get('host_checks'), dict), 'capture host checks absent')
    serial = result_path.parent / 'serial.log'
    require(serial.stat().st_size <= 64*1024*1024, 'serial capture size cap')
    raw = serial.read_bytes()
    artifact = (result.get('artifacts') or {}).get('serial.log') or {}
    require(artifact.get('sha256') == hashlib.sha256(raw).hexdigest(), 'serial capture differs from the run record')
    identity = {'run': result['run_id'], 'probe': record['probe'], 'image_sha256': image['sha256'],
                'payload_sha256': record['payload_sha256'], 'scene': record['scene'], 'host_checks': win32['host_checks'],
                'source': {'suite': result.get('suite'), 'case': result.get('case'), 'outcome': result.get('outcome'),
                           'serial_sha256': artifact['sha256']}}
    return raw, identity


def export_capture(result_path, spec, root=ROOT):
    """Copy one `f5:win32-play` run's original serial capture and identity
    into the private play directory, where the acceptance case re-evaluates
    them. Refuses a run of another record, probe, scene or payload."""
    require(isinstance(spec, dict) and set(spec) == {'manifest', 'record', 'serial', 'identity'}, 'play capture reference')
    record = load({k: spec[k] for k in ('manifest', 'record')}, root)
    raw, identity = capture_data(result_path, record)
    serial_out = local_file(spec['serial'], root, PRIVATE)
    identity_out = local_file(spec['identity'], root, PRIVATE)
    serial_out.parent.mkdir(parents=True, exist_ok=True)
    serial_out.write_bytes(raw)
    identity_out.write_text(json.dumps(identity, indent=2, sort_keys=True) + '\n')
    return identity


def adopt_reference(result_path, spec, root=ROOT):
    """Adopt a reviewed reference run, with all validation before in-place writes.

    The lead reviews captured frames first. No progress address, screen digest
    or script is synthesized here: all come from this run's immutable inputs
    and captured observations. In-place writes preserve existing hard links.
    """
    import copy
    import win32_runner as wr
    import win32_session as ws
    from win32_evidence import Parser
    from run import read_ppm
    result_path = local_file(Path(result_path).relative_to(root).as_posix() if Path(result_path).is_absolute()
                             else str(result_path), root)
    record = load(spec, root)
    result = json.loads(result_path.read_text())
    evidence = result.get('win32') or {}
    reference = evidence.get('play_reference')
    require(isinstance(reference, dict), 'reference capture absent')
    request_path = local_file(reference['request'], root, PRIVATE)
    require(request_path.stat().st_size <= 1024*1024, 'play reference request size cap')
    raw_request = request_path.read_bytes()
    require(hashlib.sha256(raw_request).hexdigest() == reference['sha256'], 'reference request changed')
    request = json.loads(raw_request)
    require(set(request) == {'observer', 'capture'} and request == {k: reference[k] for k in request},
            'reference proposal differs from run')
    candidate = {**record, **copy.deepcopy(request)}
    observer = validate_observer(candidate['observer'])
    capture = validate_capture(candidate['capture'])
    raw, identity = capture_data(result_path, candidate)
    require(not result.get('timeout', {}).get('occurred') and result.get('outcome') == 'not_run' and
            result.get('reason') == 'private play reference collected; review frames and adopt explicitly',
            'reference capture did not complete')
    script_path = local_file(capture['script'], root, PRIVATE)
    script_raw = script_path.read_bytes()
    require(evidence.get('script', {}).get('path') == capture['script'] and
            evidence['script']['sha256'] == hashlib.sha256(script_raw).hexdigest(), 'reference input script changed')
    script = ws.validate_script(json.loads(script_raw))
    require(script['workload'] == record['id'] and script['scene'] == record['scene'], 'reference script identity')
    require(ws.latency_input_ids(script) == identity['host_checks'].get('input_ids') and
            {i['id'] for i in observer['inputs']} == set(ws.latency_input_ids(script)), 'reference input identity')
    parser = Parser(identity['run'], identity['probe'], identity['image_sha256'], identity['payload_sha256'], identity['scene'])
    for line in raw.splitlines(keepends=True):
        parser.feed(line)
        parser.observe_line(line)
    progress = [r for r in parser.records if r.get('case') == 'progress']
    require(len(progress) >= 2 and all(r['checkpoint'] == observer['checkpoint'] for r in progress) and
            int(progress[0]['counter']) >= observer['progress_start'] and
            all(int(b['counter']) > int(a['counter']) for a, b in zip(progress, progress[1:])),
            'reference observer progress not witnessed')
    launches = [r for r in parser.records if r.get('case') == 'launch']
    require(len(launches) == 1 and parser.name(launches[0]['id'], 'path').casefold() == observer['exe'].casefold(),
            'reference launch differs from observer')
    require(capture.get('progress'), 'reference progress screen checkpoints absent')
    require(isinstance(capture.get('edition'), str) and capture['edition'].strip(), 'reference edition absent')
    require({'menu', 'play', 'desktop'} <= {c.get('role') for c in capture['screens'].values()},
            'reference menu/play/desktop pins absent')
    files = []
    for name, check in capture['screens'].items():
        require(ws.screen_name(name), 'reference screen name')
        shot = local_file((result_path.parent / ('screen-' + name + '.ppm')).relative_to(root).as_posix(), root)
        require(shot.is_file(), 'reference screen capture absent: ' + name)
        require(shot.stat().st_size <= 16*1024*1024, 'reference screen size cap')
        pixels = shot.read_bytes()
        artifact = result.get('artifacts', {}).get(shot.name, {})
        require(artifact.get('sha256') == hashlib.sha256(pixels).hexdigest(), 'reference screen artifact changed: ' + name)
        digest = hashlib.sha256(ws.region(read_ppm(shot), check['region'])).hexdigest()
        observations = [f for f in evidence.get('frames', []) if f['name'] == name and
                        f['region_sha256'] == digest and (f.get('calibration') or f.get('match'))]
        require(len(observations) == 1 and check.get('sha256') in (None, digest), 'reference screen pin missing or mismatched: ' + name)
        check['sha256'] = digest
        target = PRIVATE + '/' + record['id'] + '-reference-' + name + '.ppm'
        if check.get('mode') == 'tolerance':
            check['reference'] = target
        files.append((local_file(target, root, PRIVATE), pixels))
    checkpoint_names = {c['name'] for c in capture['checkpoints'] if c.get('required', True)}
    require(checkpoint_names <= set(evidence.get('checkpoints_triggered', [])), 'reference checkpoints missing')
    # The merged case validator checks regions, checkpoint references and roles.
    case = json.loads((ROOT / 'tests/suites/f5-play.json').read_text())['cases'][0]
    case['win32']['play_gate'] = spec
    case['win32'].update({k: capture[k] for k in wr.PRIVATE_SUPPLIED if k in capture})
    case['win32'].pop('private')
    case['_private_capture'] = record['id']
    case['win32']['launch']['path'] = observer['exe']
    try:
        wr.validate_case(case, root)
    except wr.res.Refusal as error:
        raise ValueError('reference case: ' + str(error)) from error
    verdict = evaluate(candidate, parser, identity['host_checks'], resolver_for(candidate, root), root)
    require(verdict['outcome'] == 'pass', 'reference replay has missing or failed sustained-play evidence')
    plan_path = local_file(spec['manifest'], root, PRIVATE)
    plan = json.loads(plan_path.read_text())
    plan['records'] = [candidate if r['id'] == record['id'] else r for r in plan['records']]
    validate(plan)
    identity['source']['reference_request_sha256'] = reference['sha256']
    identity['source']['reference_script_sha256'] = evidence['script']['sha256']
    script['status'] = 'reference-qualified'
    files += [(local_file(PRIVATE + '/' + record['id'] + '-serial.log', root, PRIVATE), raw),
              (local_file(PRIVATE + '/' + record['id'] + '-identity.json', root, PRIVATE),
               (json.dumps(identity, indent=2, sort_keys=True) + '\n').encode()),
              (script_path, (json.dumps(script, indent=2) + '\n').encode()),
              (plan_path, (json.dumps(plan, indent=2) + '\n').encode())]
    for path, data in files:
        path.write_bytes(data)
    return {'record': record['id'], 'run': identity['run'], 'image_sha256': identity['image_sha256']}


def main(argv=None):
    argv = sys.argv[1:] if argv is None else list(argv)
    if argv[:1] == ['adopt']:
        ap = argparse.ArgumentParser(prog='win32_play.py adopt', description=adopt_reference.__doc__)
        ap.add_argument('--manifest', default=PRIVATE + '/workloads.json')
        ap.add_argument('--record', required=True)
        ap.add_argument('--result', type=Path, required=True)
        args = ap.parse_args(argv[1:])
        try:
            adopted = adopt_reference(args.result, {'manifest': args.manifest, 'record': args.record})
        except (ValueError, OSError, KeyError, EvidenceError) as error:
            print('play adoption: ' + str(error), file=sys.stderr)
            return 2
        print('adopted: %s run=%s' % (adopted['record'], adopted['run']))
        return 0
    if argv[:1] == ['export']:
        ep = argparse.ArgumentParser(prog='win32_play.py export', description=export_capture.__doc__)
        ep.add_argument('--manifest', default=PRIVATE + '/workloads.json')
        ep.add_argument('--record', required=True)
        ep.add_argument('--result', type=Path, required=True, help='result.json of the f5:win32-play run')
        args = ep.parse_args(argv[1:])
        spec = {'manifest': args.manifest, 'record': args.record,
                'serial': PRIVATE + '/' + args.record + '-serial.log', 'identity': PRIVATE + '/' + args.record + '-identity.json'}
        try:
            identity = export_capture(args.result, spec)
        except (ValueError, OSError, KeyError) as error:
            print('play capture: ' + str(error), file=sys.stderr)
            return 2
        print('exported: %s run=%s image=%s' % (args.record, identity['run'], identity['image_sha256']))
        return 0
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--manifest', required=True)
    ap.add_argument('--record', required=True)
    ap.add_argument('--serial', type=Path, required=True)
    ap.add_argument('--identity', type=Path, required=True,
                    help='JSON: run, probe, image_sha256, payload_sha256, scene, host_checks')
    ap.add_argument('--hardware', action='store_true')
    ap.add_argument('--output', type=Path, required=True)
    args = ap.parse_args(argv)
    from win32_evidence import Parser
    try:
        record = load({'manifest': args.manifest, 'record': args.record})
        identity = json.loads(args.identity.read_text())
        parser = Parser(identity['run'], identity['probe'], identity['image_sha256'],
                        identity['payload_sha256'], identity['scene'])
        require(args.serial.stat().st_size <= 64*1024*1024, 'serial input cap')
        with args.serial.open('rb') as capture:
            for line in capture:
                parser.observe_line(line)
                parser.feed(line)
        result = evaluate(record, parser, identity['host_checks'], resolver_for(record), hardware=args.hardware)
        args.output.parent.mkdir(parents=True, exist_ok=True)
        args.output.write_text(json.dumps(result, indent=2, sort_keys=True) + '\n')
        print(result['outcome'] + ': ' + record['id'])
        return 0 if result['outcome'] == 'pass' else 1
    except (ValueError, OSError, EvidenceError, KeyError) as error:
        print('play gate: ' + str(error), file=sys.stderr)
        return 2


if __name__ == '__main__':
    raise SystemExit(main())
