#!/usr/bin/env python3
"""Host NSIS 3.11 compiler built with the pinned SCons 4.10.1 (config/nsis3.json).

Only makensis is compiled, as `scons SKIPSTUBS=all SKIPPLUGINS=all
SKIPUTILS=all SKIPMISC=all SKIPDOC=all NSIS_CONFIG_CONST_DATA_PATH=no VERSION=3.11 makensis`
(the options of NSIS's own INSTALL file), by the SCons of the pinned archive
run with `python -I` from an extracted copy. The release ZIP supplies the
Windows stubs, includes, plugins and UI resources (NSISDIR). Nothing is
downloaded and no system NSIS or SCons is used. The archives are untrusted
data: each is extracted into its own new directory under build/tools/nsis3.
"""
# SPDX-License-Identifier: MIT
import argparse
import fcntl
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tarfile
import zipfile

ROOT = Path(__file__).resolve().parents[1]
PIN = ROOT / 'config/nsis3.json'
OUT = ROOT / 'build/tools/nsis3'
SCONS_RUN = ('import sys; sys.path.insert(0, sys.argv[1]); sys.argv = ["scons"] + sys.argv[2:]; '
             'import SCons.Script; SCons.Script.main()')
VERSION = 'v3.11'


def owned_run(*args, **kwargs):
    """Use runner ownership when imported for an in-process fixture build."""
    import sys
    lifetime = sys.modules.get('runner_lifetime') or sys.modules.get('scripts.test.runner_lifetime')
    return (lifetime.run if lifetime is not None else subprocess.run)(*args, **kwargs)


def sha(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


def archives():
    pin = json.loads(PIN.read_text())
    result = {}
    for kind in ('source', 'binary', 'scons'):
        entry = pin[kind]
        path = ROOT / entry['file']
        if not path.is_file():
            raise FileNotFoundError(f'NSIS 3 {kind} archive missing: {path}; no download or fallback ({entry["url"]})')
        if path.stat().st_size != entry['size'] or sha(path) != entry['sha256']:
            raise ValueError(f'NSIS 3 {kind} archive does not match config/nsis3.json')
        result[kind] = path
    return pin, result


def safe_extract_tar(path, folder):
    with tarfile.open(path) as archive:
        archive.extractall(folder, filter='data')


def data_manifest(data):
    """Every release file under NSISDIR, so that an edited stub or plugin is detected."""
    result = {}
    for path in sorted(data.rglob('*')):
        if path.is_symlink():
            raise ValueError('symlink in NSISDIR')
        if path.is_file():
            result[path.relative_to(data).as_posix()] = sha(path)
    return result


def extract_data(archive_path, folder):
    if folder.exists():
        shutil.rmtree(folder)
    folder.mkdir(parents=True)
    with zipfile.ZipFile(archive_path) as archive:
        for entry in archive.infolist():
            if entry.filename.startswith('/') or '..' in Path(entry.filename).parts:
                raise ValueError('unsafe NSIS ZIP member')
        archive.extractall(folder)
    return folder / 'nsis-3.11'


def build(out=OUT):
    """Build or verify the tool in `out`, one process at a time per folder: parallel host-sweep
    units share the default folder, and a cold or invalid cache would otherwise be rebuilt by
    several of them at once, each deleting the others' data/ (rv-rcfix2 L2, 2026-12-24)."""
    out = Path(out)
    out.mkdir(parents=True, exist_ok=True)
    with open(out / '.build.lock', 'w') as lock:
        fcntl.flock(lock, fcntl.LOCK_EX)
        return _build(out)


def _build(out):
    pin, files = archives()
    key = {k: pin[k]['sha256'] for k in files}
    key['recipe'] = sha(__file__)
    key['compiler'] = owned_run(['g++', '--version'], check=True, capture_output=True, text=True).stdout.splitlines()[0]
    record, program, data = out / 'build.json', out / 'makensis', out / 'data/nsis-3.11'
    if record.is_file() and program.is_file():
        old = json.loads(record.read_text())
        if old['inputs'] == key and old['makensis_sha256'] == sha(program):
            # As build_nsis.py: a tool directory copied from another tree keeps
            # the old absolute NSISDIR, which the fixtures pass to makensis.
            try:
                valid = (old.get('data') == str(data) and bool(old.get('data_manifest')) and
                         data_manifest(data) == old['data_manifest'])
            except (OSError, ValueError):
                valid = False
            if not valid:
                data = extract_data(files['binary'], out / 'data')
                old['data_manifest'] = data_manifest(data)
                old['data'] = str(data)
                record.write_text(json.dumps(old, indent=2) + '\n')
            return program
    for name in ('scons', 'src'):
        if (out / name).exists():
            shutil.rmtree(out / name)
        (out / name).mkdir()
    safe_extract_tar(files['scons'], out / 'scons')
    safe_extract_tar(files['source'], out / 'src')
    scons = out / 'scons/scons-4.10.1'
    source = out / 'src/nsis-3.11-src'
    if not (scons / 'SCons/Script').is_dir() or not (source / 'SConstruct').is_file():
        raise ValueError('unexpected NSIS 3 archive layout')
    command = [sys.executable, '-I', '-c', SCONS_RUN, str(scons), '-j2', 'SKIPSTUBS=all', 'SKIPPLUGINS=all',
               'SKIPUTILS=all', 'SKIPMISC=all', 'SKIPDOC=all', 'NSIS_CONFIG_CONST_DATA_PATH=no', 'VERSION=3.11',
               f'PREFIX={out / "prefix"}', 'makensis']
    log = owned_run(command, cwd=source, check=True, capture_output=True, text=True,
                         env=dict(os.environ, LC_ALL='C', TZ='UTC', PYTHONDONTWRITEBYTECODE='1'))
    built = source / 'build/urelease/makensis/makensis'
    if not built.is_file():
        raise ValueError('scons did not produce makensis:\n' + log.stdout[-2000:])
    shutil.copyfile(built, program)
    program.chmod(0o755)
    data = extract_data(files['binary'], out / 'data')
    version = owned_run([program, '-VERSION'], env=dict(os.environ, NSISDIR=str(data)), check=True,
                             capture_output=True, text=True).stdout.strip()
    if version != VERSION:
        raise ValueError(f'wrong compiler version: {version}')
    record.write_text(json.dumps({'inputs': key, 'version': version, 'makensis_sha256': sha(program),
                                  'data': str(data), 'data_manifest': data_manifest(data),
                                  'scons_command': command[3:]}, indent=2) + '\n')
    shutil.rmtree(out / 'src')    # the object files are not needed again
    return program


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--output', type=Path, default=OUT)
    args = parser.parse_args()
    print(build(args.output))
