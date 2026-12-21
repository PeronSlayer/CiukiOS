#!/usr/bin/env python3
"""fx-tdfxfin Part 11: the trapped-window executor (src/kernel/vm/user_trap.c).

1. tests/host/user_trap_test.c, an i386 process (ASan+UBSan): every listed
   instruction form runs natively on ordinary memory and again with its
   operand in a PROT_NONE window executed through the kernel executor
   (the SIGSEGV harness tests/host/user_trap_host.c, the kernel's trap
   path); registers, defined flags, the FXSAVE image, both memory areas and
   the raised vector must agree; operand widths are checked; the forms no
   executor implements must deliver the fault.
2. The kernel objects: user_trap.c and x87_load.asm build with the kernel
   flags and pass the FPU/SIMD audit of scripts/build_kernel.py.
Outputs go to build/host/user-trap and are deleted after a passing run.
"""
from pathlib import Path
import importlib.util
import os
import shutil
import subprocess
import sys
import unittest

ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / 'build/host/user-trap'
SAN = ['-fsanitize=address,undefined', '-fno-sanitize-recover=undefined', '-fno-omit-frame-pointer']


def _load(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    module = importlib.util.module_from_spec(spec)
    previous, sys.dont_write_bytecode = sys.dont_write_bytecode, True
    try:
        spec.loader.exec_module(module)
    finally:
        sys.dont_write_bytecode = previous
    return module


trap = _load('user_trap_build', ROOT / 'tests/host/user_trap_build.py')


class UserTrap(unittest.TestCase):
    @unittest.skipIf(os.environ.get('CIUKI_SKIP_I386') == '1', 'i386 execution: lead reruns outside sandbox')
    def test_1_differential(self):
        objs = trap.objects(OUT, SAN)
        test = OUT / 'user_trap_test.o'
        trap._run(['clang', '-m32', '-O1', '-g', '-fno-pie', *SAN, '-std=gnu17', '-Wall', '-Wextra', '-Werror',
                   '-I', ROOT / 'src/kernel/include', '-I', ROOT / 'tests/host', '-c',
                   ROOT / 'tests/host/user_trap_test.c', '-o', test])
        binary = OUT / 'user_trap_test'
        trap._run(['clang', '-m32', '-no-pie', *SAN, test, *objs, '-o', binary])
        env = dict(os.environ, ASAN_OPTIONS='detect_leaks=1:abort_on_error=0', UBSAN_OPTIONS='print_stacktrace=1')
        p = subprocess.run([str(binary)], capture_output=True, text=True, env=env, timeout=300)
        sys.stderr.write(p.stderr[-6000:])
        self.assertEqual(p.returncode, 0, p.stderr[-6000:])
        self.assertIn('user-trap: PASS', p.stderr)
        self.assertNotIn('MISMATCH', p.stderr)

    def test_2_kernel_objects(self):
        bk = _load('build_kernel', ROOT / 'scripts/build_kernel.py')
        OUT.mkdir(parents=True, exist_ok=True)
        obj = OUT / 'k_user_trap.o'
        trap._run(['clang', *bk.CFLAGS, '-I', ROOT / 'src/kernel/include', '-c', ROOT / 'src/kernel/vm/user_trap.c',
                   '-o', obj])
        asm = OUT / 'k_x87_load.o'
        trap._run(['nasm', '-f', 'elf32', ROOT / 'src/kernel/arch/x87_load.asm', '-o', asm])
        for o in (obj, asm):
            dis = trap._run(['llvm-objdump', '-d', '--no-show-raw-insn', o]).stdout
            self.assertEqual(bk.module_audit(dis), [], o.name)

    @classmethod
    def tearDownClass(cls):
        shutil.rmtree(OUT, ignore_errors=True)


if __name__ == '__main__':
    unittest.main(verbosity=2)
