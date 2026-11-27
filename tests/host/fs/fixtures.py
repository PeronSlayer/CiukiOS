#!/usr/bin/env python3
"""Independent mkfs.fat/mtools fixtures; all paths beneath build/host/fs."""
import hashlib
import json
import os
from pathlib import Path
import struct
import subprocess

ROOT = Path(__file__).resolve().parents[3]
OUT = ROOT / 'build/host/fs'
SEED = 0xC1A001
ENV = dict(os.environ, LC_ALL='C.UTF-8', MTOOLS_SKIP_CHECK='1', MTOOLS_NO_VFAT='0', MTOOLSRC=str(OUT/'mtoolsrc'))

def run(*args):
    return subprocess.run(args, check=True, env=ENV, capture_output=True, text=True).stdout

def geometry(path):
    b = path.open('rb').read(512)
    u16 = lambda n: struct.unpack_from('<H', b, n)[0]
    u32 = lambda n: struct.unpack_from('<I', b, n)[0]
    fat = u16(22) or u32(36)
    total = u16(19) or u32(32)
    root = (u16(17)*32+511)//512
    return dict(sector_size=u16(11), spc=b[13], reserved=u16(14), fats=b[16], fat_sectors=fat,
                root_entries=u16(17), sectors=total, clusters=(total-u16(14)-b[16]*fat-root)//b[13])

def private(path):
    """fx-suitereds: every fixture is built under a private name and published
    with one rename (os.replace). Several host test modules regenerate these
    shared files; a consumer opening one while another process rebuilt it in
    place saw a truncated or half-formatted image (FAT32 mounted read-only,
    hostfull4). A rename gives every reader either the old or the new file."""
    return path.with_name(f'.{path.name}.{os.getpid()}.tmp')

def publish_bytes(path, data, mtime=None):
    temporary = private(path)
    temporary.write_bytes(data)
    if mtime is not None:
        os.utime(temporary, (mtime, mtime))
    os.replace(temporary, path)

def main(argv=None):
    """fx-redssys: --out DIR writes the same deterministic set into a private folder
    below build/. tests/host/fs/fake.c opens an image read-write and writes it in
    place (undone afterwards), so a module that runs a fake.c harness on the shared
    build/host/fs images changes them under host_fs_tests.sh and under the other
    modules running in parallel (ordered-write: fat_mount -117 while
    test_updateux ran, hostfull8). Such a module uses its own copy."""
    global OUT
    import argparse
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--out', type=Path, default=OUT)
    out = parser.parse_args(argv).out.resolve()
    if not out.is_relative_to(ROOT/'build') or out == ROOT/'build':
        parser.error('--out must be a folder below this worktree build/')
    OUT = out
    ENV['MTOOLSRC'] = str(OUT/'mtoolsrc')
    OUT.mkdir(parents=True, exist_ok=True)
    publish_bytes(OUT/'mtoolsrc', b'default_codepage=437\n')
    payload = bytes(((i*37+(i>>8)+SEED)&255) for i in range(12345))
    publish_bytes(OUT/'seed.bin', payload, 946684800)
    report = dict(seed=SEED, mkfs=run('mkfs.fat','--help').splitlines()[-1],
                  mtools=run('mcopy','-V').splitlines()[0], fixtures={})
    for bits, mib, spc in [(12,12,8),(16,16,2),(32,40,1)]:
        final = OUT/f'fat{bits}.img'
        path = private(final)
        with path.open('wb') as f: f.truncate(mib*1024*1024)
        output=run('mkfs.fat','--invariant','-F',str(bits),'-S','512','-s',str(spc),'-f','2','-R',str(160 if bits == 32 else 32),'-i','00C1A001',str(path))
        run('mcopy','-m','-i',str(path),str(OUT/'seed.bin'),'::/Seed data with spaces.bin')
        run('mcopy','-m','-i',str(path),str(OUT/'seed.bin'),'::/SHORT.BIN')
        run('mcopy','-m','-i',str(path),str(OUT/'seed.bin'),'::/café.txt')
        run('mmd','-i',str(path),'::/Fixture dir')
        run('mcopy','-m','-i',str(path),str(OUT/'seed.bin'),'::/Fixture dir/Nested.bin')
        if bits == 12:
            boundary = bytes(((i*37+(i>>8)+SEED)&255) for i in range(350*4096+123))
            publish_bytes(OUT/'boundary.bin', boundary)
            run('mcopy','-i',str(path),str(OUT/'boundary.bin'),'::/Boundary.bin')
        fsck=run('fsck.fat','-n',str(path))
        g=geometry(path)
        with path.open('rb') as f: digest=hashlib.file_digest(f,'sha256').hexdigest()
        listing=run('mdir','-i',str(path),'::/')
        os.replace(path, final)
        report['fixtures'][str(bits)]=dict(bytes=final.stat().st_size, geometry=g,
            sha256=digest, payload_sha256=hashlib.sha256(payload).hexdigest(),
            listing=listing, fsck=fsck, mkfs_output=output)
        print(f'fixture FAT{bits}: bytes={final.stat().st_size} sectors={g["sectors"]} spc={g["spc"]} clusters={g["clusters"]} seed={SEED}')
    publish_bytes(OUT/'fixtures.json', (json.dumps(report,indent=2)+'\n').encode())
    print('tools: '+report['mkfs']+'; '+report['mtools'])

if __name__=='__main__': main()
