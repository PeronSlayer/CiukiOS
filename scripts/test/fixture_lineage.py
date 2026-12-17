#!/usr/bin/env python3
"""Verify an offline converted runner fixture and record its public-disk lineage."""

import argparse
import hashlib
import json
from pathlib import Path
import re
import subprocess
import runner_lifetime as lifetime
import sys


def sha(path):
    with Path(path).open('rb') as stream:
        return hashlib.file_digest(stream, 'sha256').hexdigest()


def read_json(path):
    path = Path(path)
    if path.stat().st_size > 64 * 1024 * 1024:
        raise ValueError('lineage JSON exceeds 64 MiB')
    return json.loads(path.read_text(encoding='utf-8'))


def require(condition, message):
    if not condition:
        raise ValueError(message)


def sidecar(image):
    return Path(str(image) + '.lineage.json')


def validate(data, fixture_sha256):
    require(isinstance(data, dict) and data.get('schema_version') == 1, 'invalid fixture lineage schema')
    for key in ('base_disk_sha256', 'fixture_sha256', 'source_result_sha256'):
        require(isinstance(data.get(key), str) and re.fullmatch('[0-9a-f]{64}', data[key]),
                'invalid fixture lineage ' + key)
    require(data['fixture_sha256'] == fixture_sha256, 'stale fixture lineage')
    return data


def attach(image_identity):
    """Keep test behavior unchanged; absent/unverifiable lineage blocks release only."""
    try:
        image_identity['lineage'] = validate(read_json(sidecar(image_identity['path'])), image_identity['sha256'])
    except (OSError, ValueError, TypeError, KeyError) as error:
        image_identity['lineage_error'] = str(error)


def record(result_path, fixture, base_image, qemu_img='qemu-img'):
    result_path, fixture, base_image = (Path(p).resolve() for p in (result_path, fixture, base_image))
    result_hash = sha(result_path)
    result = read_json(result_path)
    require(result.get('schema_version') == 1 and result.get('cleanup', {}).get('clean') is True,
            'source runner must have completed clean teardown')
    require(not result['image'].get('lineage'), 'nested fixture lineage is unsupported')
    base_hash = sha(base_image)
    require(result['image']['sha256'] == base_hash, 'source run does not name this public base disk')
    overlay = result_path.parent / 'run.qcow2'
    overlay_hash = sha(overlay)
    require(result['artifacts']['run.qcow2']['sha256'] == overlay_hash, 'source overlay changed since run')
    info = json.loads(lifetime.check_output(
        [qemu_img, 'info', '-f', 'qcow2', '--output=json', str(overlay)], text=True, timeout=60))
    require(info.get('format') == 'qcow2' and info.get('backing-filename-format') == 'raw' and
            Path(info.get('full-backing-filename', '')).resolve() == base_image,
            'source overlay backing differs from public base disk')
    require(fixture.stat().st_size == info['virtual-size'], 'fixture size differs from source overlay')
    fixture_hash = sha(fixture)
    # No -s: allocation legitimately differs between qcow2 and raw. Check size
    # above, then compare every guest-visible byte, using ordinary read locks.
    lifetime.run([qemu_img, 'compare', '-q', '-f', 'qcow2', '-F', 'raw', str(overlay), str(fixture)],
                   check=True, timeout=3600)
    require((sha(result_path), sha(base_image), sha(overlay), sha(fixture)) ==
            (result_hash, base_hash, overlay_hash, fixture_hash), 'lineage input changed during comparison')
    data = validate({'schema_version': 1, 'base_disk_sha256': base_hash,
                     'fixture_sha256': fixture_hash, 'source_result_sha256': result_hash}, fixture_hash)
    target = sidecar(fixture)
    # Exclusive publication: a previous assertion is never silently replaced.
    with target.open('x', encoding='utf-8') as stream:
        stream.write(json.dumps(data, indent=2) + '\n')
    return target


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--result', required=True, type=Path)
    parser.add_argument('--fixture', required=True, type=Path)
    parser.add_argument('--base-image', required=True, type=Path)
    parser.add_argument('--qemu-img', default='qemu-img')
    args = parser.parse_args(argv)
    try:
        print(record(args.result, args.fixture, args.base_image, args.qemu_img))
        return 0
    except (OSError, ValueError, KeyError, TypeError, AttributeError, subprocess.SubprocessError) as error:
        print('fixture lineage refused: ' + str(error), file=sys.stderr)
        return 1


if __name__ == '__main__':
    sys.exit(main())
