#!/usr/bin/env python3
"""fx-voodoo12 round 2: the GL provider of the 3dfx Voodoo Graphics /
Voodoo2 add-in boards (sdk/voodoo/mesa) and opengl32's selection of it.

1. vendored: third_party/mesa-7.7.1 byte for byte (SHA256SUMS, every file
   listed, the 22 round-1 entries unchanged).
2. core: the Mesa 7.7.1 core (src/mesa/sources.mak MESA_SOURCES +
   GLAPI_SOURCES) compiles for the host (-m32) and PE profiles.
3. frontend: the cm_* frontend compiles with -Werror for both chips and both
   profiles and defines exactly the boundary opengl32's module.c resolves.
4. fxmesa: Mesa 7.7.1's drivers/glide against its own core; it does not
   compile upstream (decision recorded in build/codex/voodoo12-r2-mesa.md):
   the test prints the measured state and is skipped until the lead's
   decision, so a later change of state is visible.
5. selection: the production WGL front end with fake primary and board
   modules (tests/host/voodoo_wgl_test.c), one process per scenario.
ASan/UBSan by default; --ubsan for the UBSan tier of the WGL test."""
from pathlib import Path
import hashlib
import json
import os
import re
import runpy
import subprocess
import sys
import unittest

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT))
MESA = ROOT / 'third_party/mesa-7.7.1'
OUT = ROOT / 'build/host/voodoo-mesa-test'
UBSAN = '--ubsan' in sys.argv
if UBSAN:
    sys.argv.remove('--ubsan')
recipe = runpy.run_path(str(ROOT / 'sdk/voodoo/mesa/build.py'))
ROUND1 = 22


def module_exports():
    text = (ROOT / 'sdk/win32/opengl32/module.c').read_text()
    block = re.search(r'static const char \*const exports\[\] = \{(.*?)\};', text, re.S).group(1)
    return sorted(re.findall(r'"(cm_\w+)"', block))


class VoodooMesa(unittest.TestCase):
    def test_1_vendored(self):
        lines = (MESA / 'SHA256SUMS').read_text().splitlines()
        listed = {}
        for line in lines:
            digest, name = line.split('  ', 1)
            self.assertEqual(hashlib.sha256((MESA / name).read_bytes()).hexdigest(), digest, name)
            listed[name] = digest
        files = {p.relative_to(MESA).as_posix() for p in MESA.rglob('*') if p.is_file()}
        self.assertEqual(files - {'SHA256SUMS', 'UPSTREAM.json', 'NOTICE.txt'}, set(listed))
        upstream = json.loads((MESA / 'UPSTREAM.json').read_text())
        self.assertEqual(upstream['files'], listed)
        self.assertEqual(upstream['modified'], [])
        self.assertEqual(upstream['archive_sha256'], 'dc44f73e50d2ccdb96e7b72cc71e56024c198a228112c69c5e86dbc610fd4e84')
        # Round 1's entries keep their bytes and their order.
        first = [line.split('  ', 1)[1] for line in lines[:ROUND1]]
        self.assertEqual(first[0], 'configs/linux-glide')
        self.assertEqual(first[-1], 'src/mesa/drivers/x11/xm_glide.h')
        print(f'vendored: {len(listed)} files verified', flush=True)

    def test_2_core(self):
        for profile in ('host', 'pe'):
            archives = recipe['build'](OUT / profile, profile, (), False, 4, False)
            core = archives['core']
            units = len(recipe['core_sources']())
            members = subprocess.run(['llvm-ar', 't', str(core)], check=True, capture_output=True, text=True).stdout.split()
            self.assertEqual(len(members), units)
            print(f'core {profile}: {units} units -> {core.name}', flush=True)

    def test_3_frontend(self):
        want = module_exports()
        self.assertEqual(len(want), 26)
        for profile in ('host', 'pe'):
            for chip in ('sst1', 'cvg'):
                obj = OUT / f'frontend-{profile}-{chip}.o'
                obj.parent.mkdir(parents=True, exist_ok=True)
                subprocess.run(['clang', *recipe['frontend_flags'](profile, chip), '-c',
                                str(ROOT / 'sdk/voodoo/mesa/frontend.c'), '-o', str(obj)], check=True)
                names = subprocess.run(['llvm-nm', '--defined-only', '--extern-only', '--format=just-symbols', str(obj)],
                                       check=True, capture_output=True, text=True).stdout.split()
                # PE: the i386 leading underscore; the MinGW target's
                # .refptr.* COMDAT stubs (auto-import pointers to data such as
                # _glapi_Context) are link-local, not definitions.
                names = sorted(n.lstrip('_') if profile == 'pe' else n for n in names if not n.startswith('.refptr.'))
                self.assertEqual(names, want, (profile, chip))
        print('frontend: sst1/cvg x host/pe compile with -Werror, exports = module.c exports (26)', flush=True)

    def test_4_fxmesa(self):
        state = {}
        for chip in ('cvg', 'sst1'):
            base = [*recipe['COMMON'], *recipe['DEFINES'], *recipe['target_flags']('host'), *recipe['QUIET'],
                    *recipe['includes'](chip), '-ferror-limit=0']
            for src in recipe['fx_sources']():
                r = subprocess.run(['clang', *base, '-fsyntax-only', str(src)], capture_output=True, text=True)
                state[f'{chip}/{src.name}'] = sum('error: ' in line for line in r.stderr.splitlines())
        failing = {k: v for k, v in state.items() if v}
        print('fxmesa (Mesa 7.7.1 drivers/glide against its own core): ' +
              (', '.join(f'{k}={v}' for k, v in sorted(failing.items())) or 'compiles'), flush=True)
        if failing:
            self.skipTest(f'{sum(failing.values())} upstream compile errors in {len(failing)} units: '
                          'decision needed (build/codex/voodoo12-r2-mesa.md)')

    def test_5_selection(self):
        from scripts.win32 import gdi32
        tiny = runpy.run_path(str(ROOT / 'sdk/libgl/build.py'))
        san = 'undefined' if UBSAN else 'address,undefined'
        small = tiny['host_tinygl'](sanitize=not UBSAN)
        flags = ['-std=c17', '-O1', '-g', '-D_GNU_SOURCE', '-D__user=', '-DW32_HOST_MODEL', '-DCIUKI_MESA_HOST',
                 '-Wall', '-Wextra', '-Werror', '-Wno-unused-function', '-fsanitize=' + san,
                 '-fno-sanitize-recover=undefined', '-I' + str(ROOT), '-I' + str(ROOT / 'src/kernel/include'),
                 '-I' + str(ROOT / 'sdk/win32/include'), '-I' + str(ROOT / 'sdk/libgl/vendor/include'),
                 '-I' + str(ROOT / 'sdk/mesa'), '-I' + str(ROOT / 'tests/host')]
        units = [ROOT / 'tests/host/voodoo_wgl_test.c']
        units += sorted((ROOT / 'sdk/win32/opengl32').glob('*.c'))
        units += [ROOT / 'sdk/win32/gdi32' / n for n in gdi32.SOURCES if n not in ('compiler.c', 'compiler.S')]
        units += [ROOT / 'sdk/win32/services/bytes.c', ROOT / 'tests/host/win32/gdi32/support.c',
                  ROOT / 'tests/host/win32/no_environment.c', ROOT / 'sdk/libgl/software/renderer.c']
        OUT.mkdir(parents=True, exist_ok=True)
        binary = OUT / ('voodoo_wgl_test' + ('-ubsan' if UBSAN else ''))
        subprocess.run(['clang', *flags, *map(str, units), str(small), '-lm', '-pthread', '-o', str(binary)], check=True)
        env = dict(os.environ, ASAN_OPTIONS='detect_leaks=1')
        for scenario in ('fullscreen', 'refused-relay', 'windowed', 'window-env', 'window-reg', 'disable',
                         'precedence', 'glide-key-first', 'voodoo2-key', 'noboard', 'refusal', 'voodoo1',
                         'd3d-caps-first'):
            r = subprocess.run([str(binary), scenario], capture_output=True, text=True, env=env)
            sys.stdout.write(r.stdout[-400:])
            self.assertEqual(r.returncode, 0, scenario + ':\n' + r.stdout[-2000:] + r.stderr[-4000:])


if __name__ == '__main__':
    unittest.main(verbosity=2)
