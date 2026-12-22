#!/usr/bin/env python3
"""fx-tdfxfin Parts 11-12: the trapped-window executor (src/kernel/vm/user_trap.c).

1. tests/host/user_trap_test.c, an i386 process (ASan+UBSan): every listed
   instruction form runs natively on ordinary memory and again with its
   operand in a PROT_NONE window executed through the kernel executor
   (the SIGSEGV harness tests/host/user_trap_host.c, the kernel's trap
   path); registers, defined flags, the FXSAVE image, both memory areas and
   the raised vector must agree; operand widths are checked; the forms no
   executor implements must deliver the fault. Part 12: the single-step
   executor's forms (MMX/SSE..SSE4.2/SSE4a/AES/PCLMUL/SHA/GFNI arithmetic,
   the 0F 38/0F 3A maps, MOVBE/CRC32/ADX, VEX BMI1/BMI2, far CALL/JMP,
   VERR/VERW/LAR/LSL/ARPL) must go through it; EFLAGS.AC (#AC), data
   breakpoints (a perf_event hardware breakpoint natively, the executor's
   DR0-DR3 emulation trapped), the program's TF, the return-path hide/show
   and the XSAVE family's #UD with CR4.OSXSAVE clear are compared too.
2. The kernel objects: user_trap.c and x87_load.asm build with the kernel
   flags and pass the FPU/SIMD audit of scripts/build_kernel.py.
3. Part 12: proc/thread.c arch_user_step, cut from the production source,
   against tests/host/user_trap_step_alloc_test.c (scratch reuse and
   revalidation, Win32 allocation, failure and release).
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

    def test_3_step_allocation(self):
        source = (ROOT / 'src/kernel/proc/thread.c').read_text()
        start = source.index('struct user_trap_step *arch_user_step(bool create)\n{')
        body = source[start:source.index('\n}\n', start) + 3]
        OUT.mkdir(parents=True, exist_ok=True)
        cut = OUT / 'arch_user_step.inc'
        cut.write_text(body)
        binary = OUT / 'user_trap_step_alloc'
        trap._run(['clang', '-O1', '-g', *SAN, '-std=gnu17', '-Wall', '-Wextra', '-Werror', '-Wno-pointer-bool-conversion',
                   '-I', ROOT / 'src/kernel/include', f'-DUSER_TRAP_STEP_SOURCE="{cut}"',
                   ROOT / 'tests/host/user_trap_step_alloc_test.c', '-o', binary])
        p = subprocess.run([str(binary)], capture_output=True, text=True, timeout=120,
                           env=dict(os.environ, ASAN_OPTIONS='detect_leaks=1'))
        sys.stderr.write(p.stderr[-3000:])
        self.assertEqual(p.returncode, 0, p.stderr[-3000:])
        self.assertIn('user-trap-step-alloc: PASS', p.stderr)

    @classmethod
    def tearDownClass(cls):
        shutil.rmtree(OUT, ignore_errors=True)


if __name__ == '__main__':
    unittest.main(verbosity=2)
