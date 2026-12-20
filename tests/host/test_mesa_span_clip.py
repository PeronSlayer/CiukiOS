#!/usr/bin/env python3
"""Complete Mesa 7.11.2 span unit: defined scissor interpolation and moves.

Standalone fixture includes the complete unit and links no Mesa library;
raw nm checks precede section collection. Release negative controls must
still fail with the original inactive-field/overlapping-copy defects.
"""
from pathlib import Path
import hashlib
import json
import os
import runpy
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
REL = 'src/mesa/swrast/s_span.c'
OUT = ROOT / 'build/host/mesa-span-clip'


def run(cmd, **kwargs):
    return subprocess.run(list(map(str, cmd)), **kwargs)


def main():
    sys.dont_write_bytecode = True
    mesa = runpy.run_path(str(ROOT / 'sdk/mesa/build.py'))
    vendor = ROOT / 'third_party/mesa-7.11.2' / REL
    pin = json.loads((vendor.parents[3] / 'UPSTREAM.json').read_text())['files'][REL]
    assert hashlib.sha256(vendor.read_bytes()).hexdigest() == pin
    patched = mesa['core_patched'](REL)
    assert patched in mesa['sources']() and vendor not in mesa['sources']()
    OUT.mkdir(parents=True, exist_ok=True)
    cc, flags, env = mesa['compile_flags'](sanitize=True)
    env.update(ASAN_OPTIONS=os.environ.get('ASAN_OPTIONS', 'detect_leaks=1'),
               UBSAN_OPTIONS='print_stacktrace=1:halt_on_error=1')
    for label, source in [('patched', patched), ('release', vendor)]:
        obj, binary = OUT / (label + '.o'), OUT / label
        run([cc, *flags, '-O1', '-I', vendor.parent,
             '-DCIUKI_MESA_SPAN_SOURCE="' + str(source) + '"',
             '-c', ROOT / 'tests/host/mesa_span_clip_test.c', '-o', obj], check=True, env=env)
        definitions = set()
        for line in subprocess.check_output(['nm', '-g', '--defined-only', str(obj)], text=True).splitlines():
            fields = line.split()
            if len(fields) != 3 or fields[1] not in 'TDBRC':
                continue
            assert fields[2] not in definitions, 'duplicate standalone external ' + fields[2]
            definitions.add(fields[2])
        print(f'{label}: raw nm {len(definitions)} unique strong definitions; standalone unit, no Mesa archive', flush=True)
        run([cc, '-fsanitize=address,undefined', obj, '-Wl,--gc-sections', '-lm', '-o', binary], check=True)
        cases = ['all'] if label == 'patched' else ['inactive', 'overlap']
        for case in cases:
            result = run([binary, case], capture_output=True, text=True, env=env, timeout=30)
            if label == 'patched':
                assert result.returncode == 0, (result.stdout, result.stderr)
                print(result.stdout, end='', flush=True)
            else:
                expected = 'signed integer overflow' if case == 'inactive' else 'memcpy-param-overlap'
                assert result.returncode and expected in result.stderr, (case, result.returncode, result.stderr)
                print('release negative control: ' + case + ' reproduces ' + expected, flush=True)
    # Compile the exact complete patched core view for the installed PE personality.
    cc, flags, env = mesa['compile_flags'](pe=True)
    run([cc, *flags, '-I', vendor.parent, '-c', patched, '-o', OUT / 'span-pe.obj'], check=True, env=env)
    print('complete patched s_span.c: PE i686 compile PASS; no new sanitizer exemption or vendor-byte change', flush=True)


if __name__ == '__main__':
    main()
