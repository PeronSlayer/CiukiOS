#!/usr/bin/env python3
"""Original non-Linux INI parser, six DAC operations and actual client loader.
No device or i386 execution. Default ASan leak policy is inherited unchanged;
the sandbox invocation may explicitly select detect_leaks=0. Sequential tests.
"""
from pathlib import Path
import os
import importlib.util
import runpy
import shutil
import subprocess
import sys
import unittest

ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / 'build/host/voodoo-ini'
PORT = ROOT / 'third_party/glide3x/ciuki'


def run(command, **kwargs):
    return subprocess.run(list(map(str, command)), check=True, **kwargs)


class VoodooIni(unittest.TestCase):
    @classmethod
    def tearDownClass(cls):
        if os.environ.get('CIUKI_KEEP_VOODOO_INI') is None:
            shutil.rmtree(OUT, ignore_errors=True)

    def test_actual_client_precedence(self):
        OUT.mkdir(parents=True, exist_ok=True)
        spec = importlib.util.spec_from_file_location('voodoo_ini_recipe', ROOT / 'sdk/voodoo/glide/recipe.py')
        recipe = importlib.util.module_from_spec(spec); spec.loader.exec_module(recipe)
        for chip in ('sst1', 'cvg'):
            binary = OUT / (chip + '-glue')
            glue = ROOT / 'sdk/voodoo/glide/glue.c'
            # Only actual bind/getenv is live in this native fixture. The
            # unexecuted board paths assume i386 and are collected by the
            # linker; full i386 sessions remain external lead verification.
            run(['clang', '-std=gnu17', '-O1', '-g', '-fsanitize=address,undefined',
                 '-fno-sanitize-recover=undefined', '-ffunction-sections', '-fdata-sections',
                 '-Wno-pointer-to-int-cast', '-Wno-int-to-pointer-cast', '-Wl,--gc-sections', '-I', ROOT,
                 *recipe.flags(ROOT, chip, glue), ROOT / 'tests/host/voodoo_ini_glue_test.c',
                 glue, ROOT / 'sdk/voodoo/glide/ini.c', '-lm', '-o', binary])
            run([binary])

    def test_source_and_generated_views(self):
        run([sys.executable, '-B', PORT / 'generate_ini.py', '--check'])
        run([sys.executable, '-B', PORT / 'generate_ini_hardware.py', '--check'])

    def test_actual_hardware_transactions(self):
        OUT.mkdir(parents=True, exist_ok=True)
        spec = importlib.util.spec_from_file_location('voodoo_hardware_recipe', ROOT / 'sdk/voodoo/glide/recipe.py')
        recipe = importlib.util.module_from_spec(spec); spec.loader.exec_module(recipe)
        glue = ROOT / 'sdk/voodoo/glide/glue.c'
        binary = OUT / 'hardware'
        root = OUT / 'glide-root.c'
        # No Glide drawing entry executes; only its lock-presence pointer
        # is consulted by the native close path. Match the actual type.
        root.write_text('#include "glide.h"\n#include "fxglide.h"\nstruct _GlideRoot_s _GlideRoot;\n'
                        'void (*_glapi_get_proc_address(const char *n))(void) { (void)n; return 0; }\n')
        frontend = OUT / 'frontend-native.o'
        mesa_recipe = runpy.run_path(str(ROOT / 'sdk/voodoo/mesa/build.py'))
        frontend_flags = [f for f in mesa_recipe['frontend_flags']('host', 'cvg') if f != '-m32']
        run(['clang', *frontend_flags, '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
             '-c', ROOT / 'sdk/voodoo/mesa/frontend.c', '-o', frontend])
        custom = OUT / 'custom-only.ini'
        original = ROOT / 'third_party/glide3x/glide3x/cvg/init/voodoo2.ini'
        custom.write_text(original.read_text().replace('dacRd(0x2,0x84)', 'dacRd(0x2,0x56)'))
        run(['clang', '-std=gnu17', '-D_DEFAULT_SOURCE', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
             '-Wno-unused-function', '-Wno-unused-parameter', '-Wno-pointer-to-int-cast', '-Wno-int-to-pointer-cast',
             '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
             '-ffunction-sections', '-fdata-sections', '-Wl,--gc-sections', '-I', ROOT,
             '-I', ROOT / 'src/kernel/include', *recipe.flags(ROOT, 'cvg', glue),
             ROOT / 'tests/host/voodoo_ini_hardware_test.c', frontend, root, glue, ROOT / 'sdk/voodoo/glide/ini.c',
             '-I', ROOT / 'sdk/mesa',
             *[ROOT / 'src/kernel/drivers/video/voodoo' / (name + '.c')
               for name in ('voodoo_owner', 'voodoo_verify', 'voodoo_hw')], '-lm', '-o', binary])
        run([binary, original, custom])
        names = [row.split()[-1] for row in subprocess.check_output(['nm', '-g', '--defined-only', binary], text=True).splitlines()
                 if row.split()]
        for prefix in ('cg_ini_', 'voodoo_ini_'):
            for suffix in ('parse', 'destroy', 'source', 'get', 'has_dac', 'detect', 'run',
                           'manufacturer', 'device', 'hardware_detect', 'hardware_default_detect',
                           'hardware_default_program', 'hardware_run'):
                # gc-sections discards unneeded entries, but no duplicate can
                # be hidden by archive extraction: these are direct objects.
                self.assertLessEqual(names.count(prefix + suffix), 1)
        print('nm: separate kernel/client original-source namespaces, no duplicate external definition PASS', flush=True)

    def test_sst1_custom_module_query(self):
        OUT.mkdir(parents=True, exist_ok=True)
        recipe = runpy.run_path(str(ROOT / 'sdk/voodoo/glide/recipe.py'))
        mesa_recipe = runpy.run_path(str(ROOT / 'sdk/voodoo/mesa/build.py'))
        frontend = OUT / 'frontend-native-sst1.o'
        flags = [f for f in mesa_recipe['frontend_flags']('host', 'sst1') if f != '-m32']
        run(['clang', *flags, '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
             '-c', ROOT / 'sdk/voodoo/mesa/frontend.c', '-o', frontend])
        root = OUT / 'glide-root-sst1.c'
        root.write_text('#include <3dfx.h>\n#include <fxdll.h>\n#include "glide.h"\n#include "fxglide.h"\nstruct _GlideRoot_s _GlideRoot;\n'
                        'void (*_glapi_get_proc_address(const char *n))(void) { (void)n; return 0; }\n')
        original = ROOT / 'third_party/glide3x/glide3x/cvg/init/voodoo2.ini'
        custom = OUT / 'custom-sst1.ini'
        custom.write_text(original.read_text().replace('dacRd(0x2,0x84)', 'dacRd(0x2,0x56)'))
        glue = ROOT / 'sdk/voodoo/glide/glue.c'
        binary = OUT / 'probe-sst1'
        run(['clang', '-std=gnu17', '-D_DEFAULT_SOURCE', '-DPROBE_ONLY', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
             '-Wno-unused-function', '-Wno-unused-parameter', '-Wno-pointer-to-int-cast', '-Wno-int-to-pointer-cast',
             '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
             '-ffunction-sections', '-fdata-sections', '-Wl,--gc-sections', '-I', ROOT,
             '-I', ROOT / 'src/kernel/include', '-I', ROOT / 'sdk/mesa',
             *recipe['flags'](ROOT, 'sst1', glue), ROOT / 'tests/host/voodoo_ini_hardware_test.c',
             frontend, root, glue, ROOT / 'sdk/voodoo/glide/ini.c',
             *[ROOT / 'src/kernel/drivers/video/voodoo' / (name + '.c')
               for name in ('voodoo_owner', 'voodoo_verify', 'voodoo_hw')], '-lm', '-o', binary])
        run([binary, original, custom])

    def test_original_parsers_and_client_loader(self):
        OUT.mkdir(parents=True, exist_ok=True)
        for chip in ('sst1', 'cvg'):
            flags = ['-DCIUKI_GLIDE_SST1'] if chip == 'sst1' else []
            base = ['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                    '-fsanitize=address,undefined', '-fno-sanitize-recover=undefined', '-I', ROOT, *flags]
            obj = OUT / (chip + '.o')
            run([*base, '-c', PORT / 'ini.c', '-o', obj])
            binary = OUT / (chip + '-test')
            run([*base, ROOT / 'tests/host/voodoo_ini_test.c', obj, '-pthread', '-o', binary])
            run([binary, ROOT / 'third_party/glide3x/glide3x/cvg/init/voodoo2.ini'])
            loader = OUT / (chip + '-loader')
            # ini.c includes the reusable source once: the linked namespace
            # must contain only one copy of each cg_ini_* entry point.
            run([*base, '-I', ROOT / 'src/kernel/drivers/video/voodoo',
                 ROOT / 'tests/host/voodoo_ini_loader_test.c', ROOT / 'sdk/voodoo/glide/ini.c', '-pthread', '-o', loader])
            run([loader])
            symbols = subprocess.check_output(['nm', '-g', '--defined-only', loader], text=True)
            names = [row.split()[-1] for row in symbols.splitlines() if row.split()]
            expected = ('cg_ini_parse', 'cg_ini_destroy', 'cg_ini_get', 'cg_ini_detect', 'cg_ini_run',
                        'cg_ini_has_dac', 'cg_ini_manufacturer', 'cg_ini_device',
                        'cm_voodoo_ini_get', 'cm_voodoo_ini_reset')
            for name in expected:
                self.assertEqual(names.count(name), 1, (chip, name))
            self.assertFalse(any(name.startswith('sst1Init') for name in names))
            print(chip + ': nm one definition per private entry; original symbols static PASS', flush=True)

    def test_kernel_arithmetic_profile(self):
        OUT.mkdir(parents=True, exist_ok=True)
        flags = runpy.run_path(str(ROOT / 'scripts/build_kernel.py'))['CFLAGS']
        # Kernel-safe reusable parser, independent of the client CRT loader.
        for chip in ('sst1', 'cvg'):
            obj = OUT / (chip + '-kernel.o')
            run(['clang', *flags, '-DCIUKI_INI_KERNEL', '-I', ROOT / 'src/kernel/include',
                 *(['-DCIUKI_GLIDE_SST1'] if chip == 'sst1' else []), '-c', PORT / 'ini.c', '-o', obj])
            dis = subprocess.check_output(['objdump', '-d', obj], text=True)
            import re
            self.assertIsNone(re.search(r'\b(?:xmm\d|mm\d|st\([0-7]\)|fld\w*|fst\w*|fild\w*|fist\w*)\b', dis))
            undefined = subprocess.check_output(['nm', '-u', obj], text=True)
            self.assertFalse(any(name in undefined for name in ('malloc', 'free', 'strtok', 'sscanf')))
        print('both original parsers: canonical i686 arithmetic profile, no FPU/SIMD/CRT allocation PASS', flush=True)


if __name__ == '__main__':
    unittest.main()
