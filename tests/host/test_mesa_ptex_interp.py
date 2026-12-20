#!/usr/bin/env python3
"""fx-d3dbeta: the listed CiukiOS change to the shared classic core's vertex
template, sdk/mesa/patches/0002-tnl_dd-fake-projective-texture-clip-
interpolation.patch (third_party/mesa-7.11.2/CORE-PATCHES.md,
sdk/mesa/build.py CORE_PATCHES).

1. The vendored tnl_dd/t_dd_vbtmp.h is the release file (its UPSTREAM.json
   pin); the patch applies exactly (--fuzz=0) to a copy in build/external
   whose root sdk/mesa/build.py includes() puts ahead of the vendored
   src/mesa, so the drivers that include the template (mga/mgavb.c,
   i810/i810vb.c) compile the copy; the copy differs from the release file
   in the fake projective-texture interpolation only.
2. tests/host/mesa_ptex_interp_test.c under ASan/UBSan, the template
   instantiated as mga and i810 instantiate it (HAVE_PTEX_VERTICES 0):
   against the patched copy every case passes (a vertex made between a
   vertex inside and one outside the clip volume, a chain where a made
   vertex is the next plane's out or in end point, a store holding stale
   data); against the release file the made vertex's w, u and v are wrong
   in every case (the q of the clipped end point came from a w emit() never
   wrote; the made vertex stored w / q)."""
from pathlib import Path
import hashlib
import json
import os
import runpy
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
REL = 'src/mesa/tnl_dd/t_dd_vbtmp.h'
OUT = ROOT / 'build/host/mesa-ptex-interp'
SAN = ['-fsanitize=address,undefined', '-fno-sanitize-recover=undefined', '-fno-omit-frame-pointer', '-g', '-O1']
# The template's own idiom (`DO_FOG || DO_SPEC || DO_TEX0`, DO_x a constant
# bit test); sdk/mesa/build.py compiles the drivers without -Werror.
WARN = ['-Wall', '-Werror', '-Wno-constant-logical-operand']
CASES = ('clipped', 'chain', 'made-in', 'stale')


def run(cmd, **kw):
    return subprocess.run([str(c) for c in cmd], **kw)


def main():
    sys.dont_write_bytecode = True
    mesa = runpy.run_path(str(ROOT / 'sdk/mesa/build.py'))
    vendored = ROOT / 'third_party/mesa-7.11.2' / REL
    pins = json.loads((ROOT / 'third_party/mesa-7.11.2/UPSTREAM.json').read_text())['files']
    assert hashlib.sha256(vendored.read_bytes()).hexdigest() == pins[REL], 'vendored t_dd_vbtmp.h changed'
    names = mesa['CORE_PATCHES'][REL]
    listing = (ROOT / 'third_party/mesa-7.11.2/CORE-PATCHES.md').read_text()
    assert all(n in listing for n in names) and '`src/mesa/tnl_dd/t_dd_vbtmp.h`' in listing, names
    copy = mesa['core_patched'](REL)
    roots = mesa['core_headers']()   # one content-addressed root per listed header (review r1 finding 1)
    root = next(r for r in roots if (r / 'tnl_dd/t_dd_vbtmp.h').is_file())
    assert copy == root / 'tnl_dd/t_dd_vbtmp.h' and copy.read_bytes() != vendored.read_bytes(), copy
    includes = mesa['includes']()
    assert includes.index(str(root)) < includes.index(str(mesa['MESA'] / 'src/mesa')), 'the patched root precedes src/mesa'
    diff = run(['diff', '-u', vendored, copy], capture_output=True, text=True).stdout
    removed = [l[1:].strip() for l in diff.splitlines() if l.startswith('-') and not l.startswith('---')]
    assert sorted(removed) == sorted(['GLfloat wout = VB->NdcPtr->data[eout][3];', 'GLfloat win = VB->NdcPtr->data[ein][3];',
                                      'GLfloat qout = out->pv.w / wout;', 'GLfloat qin = in->pv.w / win;',
                                      'dst->v.w *= rqdst;']), removed
    added = [l[1:].strip() for l in diff.splitlines() if l.startswith('+') and not l.startswith('+++')]
    code = [l for l in added if l and not l.startswith(('/*', '*'))]
    assert code == ['const GLvector4f *tc = VB->AttribPtr[_TNL_ATTRIB_TEX0 + GET_TEXSOURCE(0)];',
                    'GLfloat qout = eout < VB->Count',
                    '? (tc->size == 4 ? ((GLfloat *)((GLubyte *)tc->data + eout * tc->stride))[3] : 1.0F)',
                    ': out->pv.w * VB->ClipPtr->data[eout][3];',
                    'GLfloat qin = ein < VB->Count',
                    '? (tc->size == 4 ? ((GLfloat *)((GLubyte *)tc->data + ein * tc->stride))[3] : 1.0F)',
                    ': in->pv.w * VB->ClipPtr->data[ein][3];',
                    'dst->v.w *= qdst;'], code
    print(f't_dd_vbtmp.h: vendored file = release pin; {", ".join(names)} applied exactly to {copy.relative_to(ROOT)}, '
          f'whose root sdk/mesa/build.py includes() puts ahead of src/mesa; the copy differs in the fake projective '
          f'interpolation only PASS', flush=True)

    OUT.mkdir(parents=True, exist_ok=True)
    results = {}
    for label, paths in (('patched', includes), ('release', [p for p in includes if p != str(root)])):
        binary = OUT / ('ptex_interp_' + label)
        run(['clang', *SAN, '-std=gnu99', *WARN, *[a for p in paths for a in ('-I', p)],
             ROOT / 'tests/host/mesa_ptex_interp_test.c', '-lm', '-o', binary], check=True)
        for case in CASES:
            results[(label, case)] = run([binary, case], capture_output=True, text=True, timeout=60,
                                         env=dict(os.environ, ASAN_OPTIONS='detect_leaks=1',
                                                  UBSAN_OPTIONS='print_stacktrace=1:halt_on_error=1'))
        binary.unlink()
    for case in CASES:
        r = results[('patched', case)]
        assert r.returncode == 0 and f'ptex interp {case}: PASS' in r.stdout, (case, r.stdout, r.stderr[-3000:])
    for case in CASES:
        r = results[('release', case)]
        assert r.returncode == 1 and f'FAIL {case} vertex 2:' in r.stderr, (case, r.returncode, r.stdout, r.stderr[-3000:])
    print('mesa_ptex_interp_test.c (ASan/UBSan): patched copy ' + '/'.join(CASES) + ' PASS; the release file makes the '
          'clipped vertex with a wrong w, u and v in every case (the defect the change removes) PASS', flush=True)
    return 0


if __name__ == '__main__':
    sys.exit(main())
