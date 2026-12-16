#!/usr/bin/env python3
"""fx-fatalias: production FAT transactions and independent on-media readers."""
# SPDX-License-Identifier: GPL-2.0-only
import os
from pathlib import Path
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / 'scripts/test'))
from win32_inventory import FatVolume


def run(*args, **kwargs):
    return subprocess.run(args, cwd=ROOT, check=True, **kwargs)


def oracle(image, bits, env):
    listing = run('mdir', '-a', '-i', str(image), '::/GROW', env=env,
                  capture_output=True, text=True).stdout
    assert 'README   TXT' in listing and 'Readme.txt' in listing, listing
    for i, name in enumerate(('CIUKILOG.ZIP', 'CiukiLog.zip', 'ciukilog.zip')):
        listing = run('mdir', '-a', '-i', str(image), f'::/REPL{i}', env=env,
                      capture_output=True, text=True).stdout
        assert 'CIUKILOG ZIP' in listing and 'CIUKIL~' not in listing, listing
        if i:
            assert name in listing, listing
    if bits == 12:
        return  # FatVolume intentionally supports FAT16/32; mdir covers FAT12.
    with image.open('rb') as stream:
        volume = FatVolume(stream)
        roots = {e[0]: e for e in volume.entries(0)}
        # Independently decode the relocated entry and every CP437 lowercase
        # character whose uppercase is unchanged or expands beyond one unit.
        chars = [bytes([c]).decode('cp437') for c in range(128, 256)]
        lowercase = [c for c in chars if c.islower() and (c.upper() == c or len(c.upper()) != 1)]
        assert set(lowercase) == {'ß', 'ª', 'º', 'ⁿ'}, lowercase
        for folder, name in [('GROW', 'Readme.txt')] + [(f'LOW{i}', c + '.TXZ') for i, c in enumerate(('ß', 'ª', 'º', 'ⁿ'))]:
            entries = list(volume.entries(roots[folder][2]))
            assert len(entries) == 1 and entries[0][0] == name, entries
        for i, name in enumerate(('CAFÉ.TXT', 'café.txt', 'à.BIN', 'A.É', '─.TXT', '\u00a0.TXT')):
            first = roots[f'EXT{i}'][2]
            entries = list(volume.entries(first))
            assert len(entries) == 1 and entries[0][0] == name, entries
            raw = volume.directory_bytes(first)
            live = [raw[at:at+32] for at in range(0, len(raw), 32)
                    if raw[at] not in (0, 0xe5) and raw[at:at+1] != b'.']
            assert sum(e[11] == 15 for e in live) == 1, (name, live)
        for prefix, names in [('CASE', ('README.TXT', 'Readme.txt', 'readme.txt')),
                              ('REPL', ('CIUKILOG.ZIP', 'CiukiLog.zip', 'ciukilog.zip'))]:
            for i, name in enumerate(names):
                first = roots[f'{prefix}{i}'][2]
                entries = list(volume.entries(first))
                assert len(entries) == 1 and entries[0][0] == name, entries
                raw, long_count, owners = volume.directory_bytes(first), 0, []
                for at in range(0, len(raw), 32):
                    entry = raw[at:at+32]
                    if not entry[0]:
                        break
                    if entry[0] == 0xe5:
                        continue
                    if entry[11] == 15:
                        long_count += 1
                    elif entry[:1] != b'.':
                        owners.append(entry)
                assert long_count == (1 if i else 0), (prefix, i, long_count)
                assert len(owners) == 1 and owners[0][12] == 0, owners
                assert owners[0][:11] == (b'README  TXT' if prefix == 'CASE' else b'CIUKILOGZIP')
    print(f'PASS FAT{bits} independent FatVolume/mtools: exact names, SFN bytes, live LFN counts, one owner, NT bits zero')


def main():
    out = ROOT / 'build/host/fs'
    out.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix='fatalias-', dir=out) as temp:
        folder = Path(temp)
        binary = folder / 'fatalias'
        sources = [f'src/kernel/fs/{s}.c' for s in ('fs_port', 'blkreq', 'cache', 'path', 'fat', 'vfs', 'fs_ro')]
        run('clang', '-DFS_HOST', '-D_POSIX_C_SOURCE=200809L', '-std=c17', '-Wall', '-Wextra', '-Werror',
            '-g', '-O1', '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
            '-fno-omit-frame-pointer', '-pthread', '-Isrc/kernel/include', '-Isrc/kernel/fs',
            *sources, 'tests/host/fs/fake.c', 'tests/host/fs/scan.c', 'tests/host/fs/test_fatalias.c', '-o', str(binary))
        config = folder / 'mtoolsrc'
        config.write_text('default_codepage=437\n')
        env = dict(os.environ, MTOOLSRC=str(config), LC_ALL='C.UTF-8')
        seed = folder / 'seed'
        seed.write_bytes(b'old')
        for bits, mib, spc in ((12, 12, 8), (16, 16, 2), (32, 40, 1)):
            image = folder / f'fat{bits}.img'
            with image.open('wb') as stream:
                stream.truncate(mib * 1024 * 1024)
            run('mkfs.fat', '--invariant', '-F', str(bits), '-s', str(spc), str(image), stdout=subprocess.DEVNULL)
            for name in ('CIUKILOG.ZIP', 'Legacy document.zip'):
                run('mcopy', '-i', str(image), str(seed), '::/' + name, env=env)
            run('mmd', '-i', str(image), '::/IMPORT', env=env)
            run('mcopy', '-i', str(image), str(seed), '::/IMPORT/legacy.txt', env=env)
            run(str(binary), str(image))
            run('fsck.fat', '-n', str(image))
            oracle(image, bits, env)
            image.unlink()


if __name__ == '__main__':
    main()
