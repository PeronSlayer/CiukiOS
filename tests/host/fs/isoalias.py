#!/usr/bin/env python3
"""fx-isoalias: production FAT rules vs Win98 cases and mtools' image aliases.

No image build/copy. Read only the real image's directory/FAT metadata and
replay its names as empty objects on a small, disposable host FAT16 fixture.
The actual Setup real-media test separately copies and hashes all bytes.
"""
# SPDX-License-Identifier: GPL-2.0-only
import argparse
import hashlib
import importlib.util
import json
import mmap
import os
from pathlib import Path
import struct
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[3]
OUT = ROOT / 'build/host/fs/isoalias'


def run(*args, **kwargs):
    return subprocess.run(args, cwd=ROOT, check=True, **kwargs)


def blank(path):
    with path.open('wb') as stream:
        stream.truncate(16 * 1024 * 1024)
    run('mkfs.fat', '--invariant', '-F', '16', str(path), stdout=subprocess.DEVNULL)


def inventory(image):
    """Independent directory oracle: on-disc SFN bytes (as mtools sees them).

    Supports MBR FAT32 canonical images and FAT16 host fixtures. Reads no file
    contents, never mounts or writes the source, honors mtools NT case bits.
    """
    entries = {}
    with image.open('rb') as stream, mmap.mmap(stream.fileno(), 0, access=mmap.ACCESS_READ) as data:
        start = 0 if data[54:62] == b'FAT16   ' else struct.unpack_from('<I', data, 454)[0] * 512
        assert data[start+510:start+512] == b'\x55\xaa', 'FAT signature'
        sec, spc, reserved, fats, roots = struct.unpack_from('<HBHBH', data, start+11)
        fat16 = struct.unpack_from('<H', data, start+22)[0]
        fatsecs = fat16 or struct.unpack_from('<I', data, start+36)[0]
        root = start + (reserved + fats * fatsecs) * sec
        base = root + ((roots * 32 + sec - 1) // sec) * sec
        fat = start + reserved * sec
        cluster_size = sec * spc
        visited = set()

        def chain(first):
            parts, seen = [], set()
            while first >= 2:
                assert first not in seen, 'directory chain cycle'
                seen.add(first)
                at = base + (first - 2) * cluster_size
                assert at + cluster_size <= len(data), 'directory outside image'
                parts.append(data[at:at+cluster_size])
                first = struct.unpack_from('<H' if fat16 else '<I', data, fat + first * (2 if fat16 else 4))[0]
                first &= 0xffff if fat16 else 0xfffffff
                if first >= (0xfff8 if fat16 else 0xffffff8):
                    return b''.join(parts)
            raise AssertionError('unterminated directory chain')

        def walk(raw, prefix):
            lfn = {}
            for at in range(0, len(raw), 32):
                e = raw[at:at+32]
                if not e[0]:
                    break
                if e[0] == 0xe5:
                    lfn.clear()
                    continue
                if e[11] == 15:
                    if e[0] & 64:
                        lfn.clear()
                    lfn[e[0] & 31] = b''.join(e[o:o+2] for o in (1,3,5,7,9,14,16,18,20,22,24,28,30))
                    continue
                name11 = (b'\xe5' + e[1:11]) if e[0] == 5 else e[:11]
                stem, ext = name11[:8].rstrip(b' ').decode('cp437'), name11[8:].rstrip(b' ').decode('cp437')
                alias = stem + ('.' + ext if ext else '')
                if lfn:
                    units = b''.join(lfn[k] for k in sorted(lfn))
                    name = units.decode('utf-16le').split('\0')[0].rstrip('\uffff')
                else:
                    name = (stem.lower() if e[12] & 8 else stem) + ('.' + (ext.lower() if e[12] & 16 else ext) if ext else '')
                lfn.clear()
                if e[11] & 8 or alias in ('.', '..'):
                    continue
                path = prefix + '/' + name
                assert path.casefold() not in entries, path
                directory = bool(e[11] & 16)
                entries[path.casefold()] = (path, alias, directory)
                if directory:
                    first = struct.unpack_from('<H', e, 26)[0]
                    if not fat16:
                        first |= struct.unpack_from('<H', e, 20)[0] << 16
                    assert first not in visited, 'directory cycle'
                    visited.add(first)
                    walk(chain(first), path)
        walk(data[root:root+roots*32] if fat16 else chain(struct.unpack_from('<I', data, start+44)[0]), '')
    return entries


def compare(binary, image, manifest, folder):
    record = json.loads(manifest.read_text())
    with image.open('rb') as stream:
        digest = hashlib.file_digest(stream, 'sha256').hexdigest()
    assert digest == record['image_sha256'], 'image differs from build-manifest.json'
    rows = inventory(image)
    placement = record.get('native_layout', {}).get('placement', {})
    for payload in record['payloads']:
        path = placement.get(payload['path'], payload['path'])
        assert path.casefold() in rows and not rows[path.casefold()][2], f'manifest file absent: {path}'
    layout = None
    if record.get('native_layout', {}).get('active_layout') == 1:
        spec = importlib.util.spec_from_file_location('isoalias_layout', ROOT/'scripts/native_layout_image.py')
        layout = importlib.util.module_from_spec(spec); spec.loader.exec_module(layout)
    for directory in record['directories']:
        name = directory['path']
        candidates = [name]
        if layout:
            candidates.append(layout.place(name))
        # A bundled program directory follows its file placements, which
        # carry the planner's ELF classification in the real manifest.
        for logical, physical in placement.items():
            if logical.casefold().startswith(name.casefold().rstrip('/') + '/'):
                candidates.append(physical[:len(physical)-(len(logical)-len(name))])
        assert any(p.casefold() in rows and rows[p.casefold()][2] for p in candidates), f'manifest directory absent: {name}'
    # Setup's CD builder inventories actual physical directories (including
    # empty ones), and sorts files by physical path. Test that entire tree,
    # a superset of every selectable component in the build manifest.
    directories = sorted((r for r in rows.values() if r[2]), key=lambda r: (r[0].count('/'), r[0]))
    files = sorted(r for r in rows.values() if not r[2])
    text = ''.join(f'{"D" if isdir else "F"}\t{path}\t{alias}\n' for path, alias, isdir in directories + files)
    destination = folder / 'replay.img'
    try:
        for mode in ('--replay', '--replay-hints'):
            blank(destination)
            run(str(binary), str(destination), mode, input=text, text=True)
            run('fsck.fat', '-n', str(destination), stdout=subprocess.DEVNULL)
    finally:
        destination.unlink(missing_ok=True)
    print(f'PASS manifest coverage: {len(record["payloads"])} payloads, {len(directories)} directories, {len(files)} files; source SHA-256={digest}')


def oracle(binary, folder):
    """Always exercise the real-image comparison even without build outputs."""
    image = folder / 'mtools.img'
    blank(image)
    env = dict(os.environ, LC_ALL='C.UTF-8', MTOOLSRC=str(folder/'mtoolsrc'), MTOOLS_NO_VFAT='0',
               MTOOLS_NAME_NUMERIC_TAIL='1', MTOOLS_DOTTED_DIR='0', MTOOLS_LOWER_CASE='0')
    (folder/'mtoolsrc').write_text('default_codepage=437\n')
    directories = ['/System', '/System/tests', '/System/tests/lua-5.4.8-tests', '/Collisions']
    for name in sorted(directories, key=lambda p: (p.count('/'), p)):
        run('mmd', '-i', str(image), '::' + name, env=env)
    names = ['/System/tests/' + n for n in ('a.b.c', 'readme.txt', '.txt', 'ab+cd.txt')]
    names += [f'/Collisions/ciuki-{i:03}.h.txt' for i in range(1, 20)]
    names += ['/Collisions/ciuki-present_abi.h.txt', '/Collisions/ciuki-priority.h.txt']
    names += [f'/Collisions/ciuki-tail{i:03}.h.txt' for i in range(23, 31)]
    seed = folder/'seed'; seed.write_bytes(b'')
    for name in sorted(names):
        run('mcopy', '-i', str(image), str(seed), '::' + name, env=env)
    rows = inventory(image)
    assert rows['/collisions/ciuki-present_abi.h.txt'][1] == 'CIUKI~20.TXT'
    assert rows['/collisions/ciuki-priority.h.txt'][1] == 'CIUKI~22.TXT'
    assert 'CIUKI~21.TXT' not in {alias for path, alias, _ in rows.values() if path.startswith('/Collisions/')}
    with image.open('rb') as stream:
        digest = hashlib.file_digest(stream, 'sha256').hexdigest()
    manifest = folder/'manifest.json'
    manifest.write_text(json.dumps(dict(image_sha256=digest, payloads=[dict(path=n) for n in names], directories=[dict(path=n) for n in directories])))
    compare(binary, image, manifest, folder)
    # Cross-check the raw SFN oracle against mdir itself, including the
    # motivating directory and lowercase names stored with NT case bits.
    listings = {}
    for path, alias, _ in inventory(image).values():
        parent = path.rsplit('/', 1)[0] or '/'
        if parent not in listings:
            listings[parent] = subprocess.check_output(['mdir', '-a', '-i', str(image), '::'+parent+'/*'], env=env, text=True).splitlines()
        stem, _, ext = alias.partition('.')
        assert any(row[:8].rstrip().upper() == stem and row[9:12].rstrip().upper() == ext for row in listings[parent]), (path, alias, listings[parent])
    print('PASS mtools on-disc SFN oracle (mdir), >20 collisions, ~20/~22 gap at ~21, hinted and ordinary replay')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--image', type=Path, default=ROOT/'build/f0/ciukios.img')
    parser.add_argument('--manifest', type=Path)
    args = parser.parse_args()
    OUT.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=OUT) as temp:
        folder = Path(temp)
        binary = folder/'isoalias'
        sources = ['src/kernel/fs/' + s + '.c' for s in ('fs_port', 'blkreq', 'cache', 'path', 'fat', 'fs_ro')]
        run('clang', '-DFS_HOST', '-D_POSIX_C_SOURCE=200809L', '-std=c17', '-Wall', '-Wextra', '-Werror', '-g', '-O1',
            '-fsanitize=address,undefined', '-fno-sanitize-recover=all', '-fno-omit-frame-pointer', '-pthread',
            '-Isrc/kernel/include', '-Isrc/kernel/fs', '-Itests/host/fs', *sources,
            'tests/host/fs/fake.c', 'tests/host/fs/test_isoalias.c', '-o', str(binary))
        fixture = folder/'table.img'; blank(fixture)
        run(str(binary), str(fixture))
        run('fsck.fat', '-n', str(fixture), stdout=subprocess.DEVNULL)
        oracle(binary, folder)
        if not args.image.is_file():
            print(f'SKIP real-manifest alias comparison: canonical image absent: {args.image}; lead must rerun on integration tree')
        else:
            compare(binary, args.image, args.manifest or args.image.parent/'build-manifest.json', folder)


if __name__ == '__main__':
    main()
