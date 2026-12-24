#!/usr/bin/env python3
"""Classic KMS WGL dispatch, context and present routes (native supplement).

This native tier wraps only the ILP32 wire pointer conversion. It never
substitutes for the production i386/H1 adapter, which the lead runs.

Run as a script (scripts/test/host_kernel_tests.sh: the native tier, then
--i386) or under unittest discovery, which runs the native tier, as the
sibling WGL modules (test_mesa_radeon_wgl.py, test_mesa_r128_wgl.py) do.
The command line is parsed only by main(): discovery's own argv is not this
script's (fx-hostred2b: parse_args() at import exited 2 under discovery).
"""
from pathlib import Path
import importlib.util
import argparse
import subprocess
import sys
import unittest

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT))
from scripts.win32 import gdi32


def module(name, relative):
    spec = importlib.util.spec_from_file_location(name, ROOT / relative)
    result = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(result)
    return result


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--i386', action='store_true', help='production ILP32 wire and calling convention')
    parser.add_argument('--compile-only', action='store_true', help='build/audit the fixture without executing it')
    args = parser.parse_args(argv)
    mesa = module('classic_mesa', 'sdk/mesa/build.py')
    tiny = module('classic_tiny', 'sdk/libgl/build.py')
    out = ROOT / 'build/host' / ('mesa-radeon-kms-wgl-i386' if args.i386 else 'mesa-radeon-kms-wgl')
    out.mkdir(parents=True, exist_ok=True)
    lib = mesa.build(ROOT / 'build/host' / ('mesa-radeon-kms-i386' if args.i386 else 'mesa-r128-sanitize'),
                     sanitize='address,undefined', extra_flags=('-m32', '-D_FILE_OFFSET_BITS=64') if args.i386 else ())
    if args.i386:
        tiny_out = out / 'tinygl'
        tiny_out.mkdir(exist_ok=True)
        small = tiny.build_tinygl(tiny_out, flags=[*tiny.host_flags(True), '-m32'])
    else:
        small = tiny.host_tinygl(sanitize=True)
    flags = ['-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-Wno-unused-function',
             '-fsanitize=address,undefined', '-fno-sanitize-recover=undefined', '-D_GNU_SOURCE', '-D__user=',
             '-DW32_HOST_MODEL', '-DCIUKI_MESA_HOST',
             *[a for p in (ROOT, ROOT / 'src/kernel/include', ROOT / 'sdk/win32/include',
                           ROOT / 'sdk/libgl/vendor/include', ROOT / 'sdk/mesa', ROOT / 'tests/host',
                           ROOT / 'third_party/libdrm-2.4.110/include/drm', ROOT / 'third_party/libdrm-2.4.110')
               for a in ('-I', str(p))]]
    if args.i386:
        flags += ['-m32', '-D_FILE_OFFSET_BITS=64']
    units = [ROOT / 'tests/host/mesa_radeon_kms_wgl_test.c']
    units += list((ROOT / 'sdk/win32/opengl32').glob('*.c'))
    units += [ROOT / 'sdk/win32/gdi32' / n for n in gdi32.SOURCES if n not in ('compiler.c', 'compiler.S')]
    units += [ROOT / 'sdk/win32/services/bytes.c', ROOT / 'tests/host/win32/gdi32/support.c',
              ROOT / 'tests/host/win32/no_environment.c', ROOT / 'sdk/libgl/software/renderer.c']
    binary = out / 'mesa_radeon_kms_wgl_test'
    fixture = out / 'fixture.o'
    subprocess.run(['clang', *flags, '-c', str(units[0]), '-o', str(fixture)], check=True)

    # The fixture includes the GEM loader test's static process transport.
    # Audit before linking so the included C source cannot hide a collision.
    def strong(path):
        return {f[2] for line in subprocess.check_output(['nm', '-g', '--defined-only', str(path)], text=True).splitlines()
                if len(f := line.split()) == 3 and f[1] in 'TDBRC' and
                not f[2].startswith('__odr_asan') and f[2] != '___asan_globals_registered'}
    assert not (strong(fixture) & strong(lib)), sorted(strong(fixture) & strong(lib))
    subprocess.run(['clang', *flags, str(fixture), *map(str, units[1:]), str(lib), str(small),
                    '-Wl,--wrap=cm_radeon_kms_wire_control', '-lm', '-pthread', '-o', str(binary)], check=True)
    if args.compile_only:
        print('COMPILE ONLY: lead runs ' + str(binary), flush=True)
    else:
        subprocess.run([str(binary)], check=True)


class RadeonKmsWglTests(unittest.TestCase):
    def test_native_tier(self):
        """The script's default run (no --i386, no --compile-only): build, audit, link and run."""
        main([])


if __name__ == '__main__':
    main()
