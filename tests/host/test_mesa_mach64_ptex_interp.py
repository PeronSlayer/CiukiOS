#!/usr/bin/env python3
"""fx-d3dbeta: the numbered change MACH64-0002 to the Mesa 7.11.2 mach64
driver's own vertex template, src/mesa/drivers/dri/mach64/
mach64_native_vbtmp.h (third_party/mesa-7.11.2/MACH64-0002-native-projective-
texture-clip-interpolation.patch, docs/validation/fx-mesamach64.md).

1. MACH64-SHA256SUMS keeps the archive hash of the template and the hash of
   the patch; reverting the patch (--fuzz=0) on a copy of the vendored file
   gives the archive bytes back, and the patch changes only the projective
   (DO_PTEX) branches of TAG(interp) and adds TAG(ptex_point).
2. tests/host/mesa_mach64_ptex_interp_test.c under ASan/UBSan, the template
   instantiated as mach64_vb.c instantiates it (projective setups with TEX0
   and with TEX0 and TEX1), in the convention the driver compiles
   (MACH64_PREMULT_TEXCOORDS, mach64_vb.h:40) and in the template's other one:
   against the vendored file every case passes (a vertex made between a vertex
   inside and one outside the clip volume, a chain where a made vertex is the
   next plane's out or in end point, both texture units); against the archive
   file the made vertex's S, T or W is wrong in every case."""
from pathlib import Path
import hashlib
import os
import runpy
import shutil
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
BASE = ROOT / 'third_party/mesa-7.11.2'
REL = 'src/mesa/drivers/dri/mach64/mach64_native_vbtmp.h'
PATCH = 'MACH64-0002-native-projective-texture-clip-interpolation.patch'
OUT = ROOT / 'build/host/mesa-mach64-ptex-interp'
SAN = ['-fsanitize=address,undefined', '-fno-sanitize-recover=undefined', '-fno-omit-frame-pointer', '-g', '-O1']
# The template's own idiom (`DO_TEX1 || DO_TEX0`, DO_x a constant bit test).
WARN = ['-Wall', '-Werror', '-Wno-constant-logical-operand']
CASES = ('clipped', 'chain', 'made-in', 'two-units')
CONVENTIONS = (('premult', []), ('divided', ['-DMACH64_PTEX_TEST_NO_PREMULT']))


def run(cmd, **kw):
    return subprocess.run([str(c) for c in cmd], **kw)


def main():
    sys.dont_write_bytecode = True
    sums = dict(line.split()[::-1] for line in (BASE / 'MACH64-SHA256SUMS').read_text().splitlines() if line)
    assert sums[PATCH] == hashlib.sha256((BASE / PATCH).read_bytes()).hexdigest(), PATCH
    vendored = BASE / REL
    assert hashlib.sha256(vendored.read_bytes()).hexdigest() != sums[REL], 'MACH64-0002 is not applied'
    OUT.mkdir(parents=True, exist_ok=True)
    release = OUT / 'release'
    shutil.rmtree(release, ignore_errors=True)
    release.mkdir()
    copy = release / 'mach64_native_vbtmp.h'
    shutil.copyfile(vendored, copy)
    run(['patch', '--batch', '--fuzz=0', '-R', '--no-backup-if-mismatch', '-i', BASE / PATCH, copy], check=True,
        stdout=subprocess.DEVNULL)
    assert hashlib.sha256(copy.read_bytes()).hexdigest() == sums[REL], 'MACH64-0002 does not revert to the archive'
    diff = run(['diff', '-u', copy, vendored], capture_output=True).stdout.decode('latin-1')
    removed = [l[1:].strip() for l in diff.splitlines() if l.startswith('-') and not l.startswith('---')]
    removed = [l for l in removed if l]
    upstream = ['GLfloat wout = VB->NdcPtr->data[eout][3];', 'GLfloat win = VB->NdcPtr->data[ein][3];',
                'GLfloat qout = LE32_IN_FLOAT( out + 2 ) / wout;', 'GLfloat qin = LE32_IN_FLOAT( in + 2 ) / win;',
                'GLfloat qdst, rqdst;', 'INTERP_F( t, qdst, qout, qin );', 'rqdst = 1.0 / qdst;',
                'INTERP_F( t, temp, LE32_IN_FLOAT( out ) * qout, LE32_IN_FLOAT( in ) * qin );',
                'LE32_OUT_FLOAT( dst, temp*rqdst );\t\t\t/* VERTEX_?_SECONDARY_S */',
                'INTERP_F( t, temp, LE32_IN_FLOAT( out ) * qout, LE32_IN_FLOAT( in ) * qin );',
                'LE32_OUT_FLOAT( dst, temp*rqdst );\t\t\t/* VERTEX_?_SECONDARY_T */',
                'LE32_OUT_FLOAT( dst, w*rqdst );\t\t\t\t/* VERTEX_?_SECONDARY_W */']
    upstream += [l.replace('SECONDARY_', '') for l in upstream]
    assert sorted(removed) == sorted(upstream), removed
    hunks = [l for l in diff.splitlines() if l.startswith('@@')]
    assert len(hunks) == 3 and 'static void TAG(ptex_point)' in diff, hunks
    print(f'mach64_native_vbtmp.h: archive hash and {PATCH} in MACH64-SHA256SUMS; the patch reverts the vendored file '
          'to the archive bytes and changes only the projective branches of TAG(interp) (plus TAG(ptex_point)) PASS',
          flush=True)

    mesa = runpy.run_path(str(ROOT / 'sdk/mesa/build.py'))
    includes = mesa['includes']()
    results = {}
    for label, folder in (('vendored', vendored.parent), ('release', release)):
        for convention, defines in CONVENTIONS:
            binary = OUT / f'ptex_{label}_{convention}'
            run(['clang', *SAN, '-std=gnu99', *WARN, *defines, '-I', folder, *[a for p in includes for a in ('-I', p)],
                 ROOT / 'tests/host/mesa_mach64_ptex_interp_test.c', '-lm', '-o', binary], check=True,
                env=dict(os.environ, TMPDIR=str(OUT)))
            for case in CASES:
                results[(label, convention, case)] = run(
                    [binary, case], capture_output=True, text=True, timeout=60,
                    env=dict(os.environ, ASAN_OPTIONS='detect_leaks=1', UBSAN_OPTIONS='print_stacktrace=1:halt_on_error=1'))
            binary.unlink()
    shutil.rmtree(release)
    for convention, _ in CONVENTIONS:
        for case in CASES:
            r = results[('vendored', convention, case)]
            assert r.returncode == 0 and f'mach64 ptex interp {case}: PASS' in r.stdout, \
                (convention, case, r.stdout, r.stderr[-3000:])
            r = results[('release', convention, case)]
            assert r.returncode == 1 and f'FAIL {case} vertex 2 tex0:' in r.stderr, \
                (convention, case, r.returncode, r.stdout, r.stderr[-3000:])
    print('mesa_mach64_ptex_interp_test.c (ASan/UBSan): vendored template ' + '/'.join(CASES) + ' PASS in both texture '
          'conventions; the archive template makes the clipped vertex with a wrong S, T or W in every case (the defect '
          'MACH64-0002 removes) PASS', flush=True)
    return 0


if __name__ == '__main__':
    sys.exit(main())
