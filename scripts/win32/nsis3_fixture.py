"""The authored NSIS 3.11 installer fixture (fx-inst-acceptance); no image build.

tests/win32/fixtures/nsis3/fixture.nsi compiled by the pinned makensis of
scripts/build_nsis3.py with the payload and child of the NSIS 2 fixture
(scripts/win32/installer_fixture.py). The compile runs twice and the two
installers must be byte-identical (SOURCE_DATE_EPOCH, LC_ALL=C, TZ=UTC).
"""
# SPDX-License-Identifier: MIT
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
if str(ROOT) not in sys.path:
    sys.path.insert(0, str(ROOT))
from scripts import build_nsis3
from scripts.win32 import installer_fixture

SOURCE = ROOT / 'tests/win32/fixtures/nsis3'
NAME = 'ciuki-nsis3-fixture.exe'


def owned_run(*args, **kwargs):
    """Use runner ownership when imported for an in-process fixture build."""
    import sys
    lifetime = sys.modules.get('runner_lifetime') or sys.modules.get('scripts.test.runner_lifetime')
    return (lifetime.run if lifetime is not None else subprocess.run)(*args, **kwargs)


def sha(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


def build(out, compiler=None):
    """Compile the fixture into `out`; return {'file': NAME, 'sha256', 'size', ...}."""
    out = Path(out)
    out.mkdir(parents=True, exist_ok=True)
    compiler = compiler or build_nsis3.build()
    record = json.loads((Path(compiler).parent / 'build.json').read_text())
    nsis2 = installer_fixture.SOURCE
    shutil.copyfile(nsis2 / 'payload.txt', out / 'payload.txt')
    child = installer_fixture.authored_pe(out, 'child.exe', installer_fixture.CHAIN / 'child.c', {})
    if child.parent != out:
        shutil.copyfile(child, out / 'child.exe')
    shutil.copyfile(SOURCE / 'fixture.nsi', out / 'fixture.nsi')
    for name in ('fixture.nsi', 'payload.txt', 'child.exe'):
        os.utime(out / name, (946684800, 946684800))
    env = dict(os.environ, NSISDIR=record['data'], LC_ALL='C', TZ='UTC', SOURCE_DATE_EPOCH='946684800')
    hashes = []
    for _ in range(2):
        compiled = owned_run([compiler, '-NOCONFIG', '-V2', out / 'fixture.nsi'], env=env,
                                  check=True, capture_output=True, text=True)
        if re.search(r'\bwarning\b', compiled.stdout + compiled.stderr, re.I):
            raise ValueError('NSIS 3 fixture compiler warning: ' + compiled.stdout + compiled.stderr)
        hashes.append(sha(out / NAME))
    if hashes[0] != hashes[1]:
        raise ValueError('NSIS 3 fixture is not reproducible')
    return {'file': NAME, 'sha256': hashes[0], 'size': (out / NAME).stat().st_size, 'engine': 'NSIS ' + record['version'],
            'compiler_sha256': sha(compiler), 'identical_runs': 2,
            'payload_sha256': sha(out / 'payload.txt'), 'child_sha256': sha(out / 'child.exe')}


if __name__ == '__main__':
    print(json.dumps(build(ROOT / 'build/host/win32/installers/nsis3'), indent=2))
