#!/usr/bin/env python3
"""fx-i915 round 7: the listed backport of upstream Mesa commit c4629ad3f944
("mesa: don't memcmp() off the end of a cache key.", Chris Forbes,
2013-04-01) into the shared classic core (third_party/mesa-7.11.2/
CORE-PATCHES.md, sdk/mesa/build.py CORE_PATCHES).

1. The vendored prog_cache.c is the release file (its UPSTREAM.json pin); the
   patch applies exactly (--fuzz=0) to a copy in build/external, which is
   what sdk/mesa/build.py sources() compiles for every classic driver; the
   copy differs from the release file by the upstream diff only.
2. tests/host/mesa_prog_cache_test.c under ASan/UBSan: against the patched
   copy every case passes (a key that is a longer prefix-equal variant of a
   cached key misses, through cache->last and through the bucket walk;
   equal-size keys hit; the cache grows and clears); against the unpatched
   release file every case stops with ASan's heap-buffer-overflow in memcmp
   called from _mesa_search_program_cache (the defect the backport removes;
   `hits` reaches it through the cache->last shortcut, compared with the
   size of the next, longer key)."""
from pathlib import Path
import hashlib
import json
import os
import runpy
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
REL = 'src/mesa/program/prog_cache.c'
OUT = ROOT / 'build/host/mesa-prog-cache'
SAN = ['-fsanitize=address,undefined', '-fno-sanitize-recover=undefined', '-fno-omit-frame-pointer', '-g', '-O1']


def run(cmd, **kw):
    return subprocess.run([str(c) for c in cmd], **kw)


def main():
    sys.dont_write_bytecode = True
    mesa = runpy.run_path(str(ROOT / 'sdk/mesa/build.py'))
    vendored = ROOT / 'third_party/mesa-7.11.2' / REL
    pins = json.loads((ROOT / 'third_party/mesa-7.11.2/UPSTREAM.json').read_text())['files']
    assert hashlib.sha256(vendored.read_bytes()).hexdigest() == pins[REL], 'vendored prog_cache.c changed'
    names = mesa['CORE_PATCHES'][REL]
    listing = (ROOT / 'third_party/mesa-7.11.2/CORE-PATCHES.md').read_text()
    assert all(n in listing for n in names) and 'c4629ad3f9440ec7ad3d9f4881d0aba41a93f2f5' in listing, names
    copy = mesa['core_patched'](REL)
    assert copy.is_file() and copy.read_bytes() != vendored.read_bytes(), copy
    assert copy in mesa['sources']() and vendored not in mesa['sources'](), 'the SDK compiles the patched copy'
    diff = run(['diff', '-u', vendored, copy], capture_output=True, text=True).stdout
    added = [l[1:].strip() for l in diff.splitlines() if l.startswith('+') and not l.startswith('+++')]
    removed = [l[1:].strip() for l in diff.splitlines() if l.startswith('-') and not l.startswith('---')]
    assert sorted(filter(None, added)) == sorted([
        'unsigned keysize;', 'if (cache->last &&', 'cache->last->keysize == keysize &&', 'if (c->hash == hash &&',
        'c->keysize == keysize &&', 'memcmp(c->key, key, keysize) == 0) {', 'c->keysize = keysize;',
        'c->keysize = keysize;']), added
    assert sorted(removed) == sorted(['if (cache->last &&', 'if (c->hash == hash && memcmp(c->key, key, keysize) == 0) {']), removed
    print(f'prog_cache.c: vendored file = release pin; {", ".join(names)} applied exactly to {copy.relative_to(ROOT)}, '
          f'which sdk/mesa/build.py compiles; the copy differs by the upstream diff only PASS', flush=True)

    OUT.mkdir(parents=True, exist_ok=True)
    includes = [a for p in mesa['includes']() for a in ('-I', p)]
    results = {}
    for label, source in (('patched', copy), ('release', vendored)):
        binary = OUT / ('prog_cache_' + label)
        run(['clang', *SAN, '-std=gnu99', '-Wall', '-Werror', *includes, source,
             ROOT / 'tests/host/mesa_prog_cache_test.c', '-o', binary], check=True)
        for case in ('last', 'bucket', 'hits'):
            r = run([binary, case], capture_output=True, text=True, timeout=60,
                    env=dict(os.environ, ASAN_OPTIONS='detect_leaks=1',
                             UBSAN_OPTIONS='print_stacktrace=1:halt_on_error=1'))
            results[(label, case)] = r
        binary.unlink()
    for case in ('last', 'bucket', 'hits'):
        r = results[('patched', case)]
        assert r.returncode == 0 and f'prog_cache {case}: PASS' in r.stdout, (case, r.stdout, r.stderr[-3000:])
    for case in ('last', 'bucket', 'hits'):
        r = results[('release', case)]
        assert r.returncode != 0 and 'heap-buffer-overflow' in r.stderr and '_mesa_search_program_cache' in r.stderr, \
            (case, r.returncode, r.stderr[-3000:])
    print('mesa_prog_cache_test.c (ASan/UBSan): patched copy last/bucket/hits PASS; the release file stops with '
          'heap-buffer-overflow in _mesa_search_program_cache in all three (the defect: `hits` reaches it through '
          'the cache->last shortcut after a shorter key hit)', flush=True)
    print('PASS test_mesa_prog_cache', flush=True)


if __name__ == '__main__':
    main()
