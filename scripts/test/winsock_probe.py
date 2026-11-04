"""One-guest authored Winsock probe: pinned PE, ordinary desktop launch."""
import hashlib
import json
from pathlib import Path

import acceptance
import dos_fixtures
import dos_games
import resources as res
from evidence import EvidenceNotRun

DIRECTORY = 'build/host/winsock-probe'
NAME = 'lan2-winsock.exe'
PASS = 'PASS WINSOCK beta completeness'


def case_recipe():
    return {'id': 'winsock-beta', 'kind': 'acceptance', 'probe': 'acceptance',
            'profile': 'qemu-t23', 'timeout': 600, 'item': 18,
            'title': 'Authored Winsock beta completeness', 'winsock_probe': True,
            'expected': {'evidence_kind': 'acceptance'}, 'devices': {'network': 'i82559er'},
            'forbid': [r'^\[user \d+\] FAIL ', r'^\[win32\] (?:crash|refused) ',
                       r'^\[win32\] exit pid=\d+ code=(?!00000000 )',
                       r'^\[win32\] exit .* reason=(?!normal )'],
            'steps': [
                {'template': 'boot', 'prefix': 'b1', 'check': 'boot', 'settle': 2},
                {'name': 'launch', 'check': 'winsock', 'actions': [{'keys': 'meta_l+r', 'pause': 1}]},
                {'name': 'command', 'check': 'winsock', 'actions': [
                    {'text': r'C:\TESTS\LAN\lan2-winsock.exe --ciuki-serial'}, {'keys': 'ret'}]},
                {'name': 'start', 'check': 'winsock', 'timeout': 120,
                 'wait': r'^\[win32\] start pid=(?P<ws_pid>[1-9]\d*) exe=C:\\TESTS\\LAN\\lan2-winsock\.exe pe='},
                {'name': 'pass', 'check': 'winsock', 'timeout': 120,
                 'wait': r'^\[user \d+\] ' + PASS + '$'},
                {'name': 'exit', 'check': 'winsock', 'timeout': 30,
                 'wait': r'^\[win32\] exit pid=<<ws_pid>> code=00000000 reason=normal '},
            ]}


def validate(case):
    actual = {k: v for k, v in case.items() if k not in ('_run_id', '_prune_keep')}
    acceptance.refuse(actual == case_recipe(), 'Winsock probe requires the complete pinned recipe')


def precheck(root):
    root = Path(root).resolve(); directory = root / DIRECTORY
    for p in (directory, *directory.parents):
        if p == root:
            break
        if p.is_symlink():
            raise res.Refusal('Winsock probe directory symlink')
    path = directory / NAME; manifest = directory / 'build.json'
    if not manifest.is_file() or not path.is_file():
        raise EvidenceNotRun('Winsock probe absent; run nice -n 19 python3 tests/win32/lan/build.py --winsock')
    if path.is_symlink() or manifest.is_symlink() or manifest.stat().st_size > 16384 or not 64 <= path.stat().st_size <= 1024**2:
        raise res.Refusal('invalid Winsock probe artifacts')
    rows = json.loads(manifest.read_text())
    if not isinstance(rows, dict) or set(rows) != {NAME} or not isinstance(rows[NAME], dict):
        raise res.Refusal('Winsock probe PE census')
    row = rows[NAME]; data = path.read_bytes(); digest = hashlib.sha256(data).hexdigest()
    sources = ['tests/win32/lan/' + n for n in ('build.py', 'common.h', 'winsock.c')]
    sources.append('scripts/win32/lobby_fixture.py')
    expected = {p: hashlib.sha256((root / p).read_bytes()).hexdigest() for p in sources}
    if not data.startswith(b'MZ') or row.get('sha256') != digest or row.get('bytes') != len(data) or row.get('sources') != expected:
        raise EvidenceNotRun('Winsock probe build stale; rebuild explicitly')
    return {'/TESTS/LAN/' + NAME: data}, {'sha256': digest, 'bytes': len(data), 'sources': expected}


def stage(host, case, image, overlay, directory, root, cancel_event=None):
    validate(case); directory = dos_fixtures.check_output(directory, root)
    if Path(overlay).resolve() != (directory / 'run.qcow2').resolve() or Path(overlay).is_symlink():
        raise res.Refusal('Winsock probe staging requires the private run overlay')
    files, manifest = precheck(root)
    offset, size = dos_games.partition(image)
    with host.export_writable(overlay, directory, offset, size) as volume:
        copied = dos_games.copy_files(volume, files, directory, cancel_event)
        dos_fixtures.run(['fsck.fat', '-n', volume])
    return {'pe': manifest, 'files': copied}
