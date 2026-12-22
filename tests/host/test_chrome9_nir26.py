#!/usr/bin/env python3
"""fx-chromeh6 part 5 host tier (lead decision F3): the Mesa 26.2.2
nir_opt_shrink_vectors back-ported onto the CiukiOS Mesa 21.3.9 core as the
fourth libchrome9 NIR unit.

1. Sources: third_party/mesa-26.2.2-nir/src/compiler/nir/
   nir_opt_shrink_vectors.c is the archive member byte for byte (its SHA-256
   in the tree's UPSTREAM.json), and sdk/gallium/build.py compiles it into
   libchrome9 (CHROME9_NIR26), patched with --fuzz=0
   (sdk/gallium/chrome9/patches/nir26/nir_opt_shrink_vectors.c.patch).
2. Binding: in the Gallium module's libchrome9 archive the driver's two
   callers (chrome9_context.c chrome9_fs_prepare_semantic_nir,
   chrome9_fs_split.c) reference chrome9_nir_opt_shrink_vectors, which the
   ported unit defines, and no libchrome9 object references 21.3.9's
   nir_opt_shrink_vectors.
3. tests/host/chrome9_nir26_test.c: Mesa 26.2.2's own seven
   opt_shrink_vectors cases (src/compiler/nir/tests/
   opt_shrink_vectors_tests.cpp, translated to C) and the paths they do not
   reach, each beside 21.3.9's pass on the same shader. The test, the
   patched pass, sdk/gallium/chrome9/chrome9_nir26.c and 21.3.9's
   nir_validate.c are compiled with libchrome9's (and libnir's) flags
   without NDEBUG, so every shader is validated and the pass's assertions
   run; linked with the module's core archives; ASan, UBSan and LSan.
"""
from pathlib import Path
import hashlib
import importlib.util
import json
import os
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
UNIT = 'src/compiler/nir/nir_opt_shrink_vectors.c'


def load(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


def debug(cmd):
    """The same compile without NDEBUG."""
    assert '-DNDEBUG' in cmd, 'expected the module build to define NDEBUG'
    return [a for a in cmd if a != '-DNDEBUG']


def retarget(cmd, source, obj):
    """cmd with its source, object and dependency file replaced."""
    out = list(cmd)
    out[out.index('-c') + 1] = str(source)
    out[out.index('-o') + 1] = str(obj)
    out[out.index('-MF') + 1] = str(obj.with_suffix('.d'))
    return out


def check_sources():
    record = json.loads((ROOT / 'third_party/mesa-26.2.2-nir/UPSTREAM.json').read_text())
    pristine = ROOT / 'third_party/mesa-26.2.2-nir' / UNIT
    digest = hashlib.sha256(pristine.read_bytes()).hexdigest()
    if record['files'].get(UNIT) != digest:
        raise SystemExit(f'{UNIT}: SHA-256 {digest} is not the UPSTREAM.json record {record["files"].get(UNIT)}')
    gallium = load('gallium_build', ROOT / 'sdk/gallium/build.py')
    if UNIT not in gallium.CHROME9_NIR26:
        raise SystemExit(f'{UNIT} is not a libchrome9 NIR unit (sdk/gallium/build.py CHROME9_NIR26)')
    print(f'PASS sources: {UNIT} is the Mesa 26.2.2 archive member (SHA-256 {digest[:16]}...), '
          f'libchrome9 NIR units {len(gallium.CHROME9_NIR26)}', flush=True)
    return gallium


def check_binding(gout):
    lib = gout / 'lib/libchrome9.a'
    nm = subprocess.run(['nm', '-A', str(lib)], check=True, capture_output=True, text=True).stdout
    refs = {}
    for line in nm.splitlines():
        parts = line.split()
        if len(parts) >= 3 and parts[-1] in ('chrome9_nir_opt_shrink_vectors', 'nir_opt_shrink_vectors'):
            member = parts[0].rsplit(':', 1)[0].rsplit(':', 1)[-1]
            refs.setdefault(parts[-1], []).append((member, parts[-2]))
    users = sorted(m for m, kind in refs.get('chrome9_nir_opt_shrink_vectors', []) if kind == 'U')
    defs = [m for m, kind in refs.get('chrome9_nir_opt_shrink_vectors', []) if kind == 'T']
    if users != ['chrome9_chrome9_context.c.o', 'chrome9_chrome9_fs_split.c.o'] or \
            defs != ['nir26_nir_opt_shrink_vectors.c.o'] or refs.get('nir_opt_shrink_vectors'):
        raise SystemExit(f'binding: {refs}')
    print('PASS binding: chrome9_context.c and chrome9_fs_split.c call chrome9_nir_opt_shrink_vectors '
          '(the ported unit); no libchrome9 object references the 21.3.9 pass', flush=True)


def main():
    gallium = check_sources()
    gout = ROOT / 'build/host/gallium-core-sanitize'
    gallium.build(gout, sanitize=True, jobs=int(os.environ.get('GALLIUM_JOBS', '2')))
    check_binding(gout)

    out = ROOT / 'build/host/chrome9-nir26'
    out.mkdir(parents=True, exist_ok=True)
    m = gallium.manifest()
    chrome9 = {Path(src).name: cmd for _, _, cmd, src in gallium.chrome9_commands(gout, sanitize=True, m=m)}
    unit = chrome9[Path(UNIT).name]
    validate = [(cmd, src) for lib, _, cmd, src in gallium.unit_commands(gout, sanitize=True, m=m)
                if lib == 'libnir' and Path(src).name == 'nir_validate.c']
    assert len(validate) == 1
    _, patched = gallium.chrome9_tree()
    jobs = [
        (debug(unit), patched / Path(UNIT).name, out / 'nir_opt_shrink_vectors.o'),
        (debug(chrome9['chrome9_nir26.c']), gallium.CHROME9_SDK / 'chrome9_nir26.c', out / 'chrome9_nir26.o'),
        (debug(validate[0][0]), validate[0][1], out / 'nir_validate.o'),
        (debug(unit) + ['-Wextra', '-Wno-unused-parameter', '-Wno-sign-compare', '-Wno-missing-field-initializers',
                        '-Werror'],
         ROOT / 'tests/host/chrome9_nir26_test.c', out / 'chrome9_nir26_test.o'),
    ]
    for cmd, source, obj in jobs:
        subprocess.run(retarget(cmd, source, obj), check=True)
    binary = out / 'chrome9_nir26_test'
    libdir = gout / 'lib'
    subprocess.run(['clang++', '-o', str(binary), *[str(o) for _, _, o in jobs], '-Wl,--start-group',
                    *[str(libdir / (lib + '.a')) for lib in gallium.LINK_ORDER], '-Wl,--end-group',
                    '-lm', '-pthread', '-ldl', '-fsanitize=address,undefined'], check=True)
    env = dict(os.environ, ASAN_OPTIONS='detect_leaks=1', UBSAN_OPTIONS='print_stacktrace=1:halt_on_error=1',
               NIR_VALIDATE='1')
    only = [a for a in sys.argv[1:] if not a.startswith('-')]
    r = subprocess.run([str(binary), *only], capture_output=True, text=True, env=env, timeout=600)
    sys.stdout.write(r.stdout[-20000:])
    if r.returncode:
        sys.stdout.write(r.stderr[-20000:])
        raise SystemExit(f'chrome9_nir26_test: exit {r.returncode}')


if __name__ == '__main__':
    main()
