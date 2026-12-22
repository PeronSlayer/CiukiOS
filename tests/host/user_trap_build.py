"""fx-tdfxfin Part 11: the objects of the host trapped-window path.

The kernel units of the LFB trap (src/kernel/vm/user_trap.c, the memory-
operand emulator src/kernel/vm/vga_x86.c, the x87 store transaction
src/kernel/ndis/x87.c and the isolated evaluators arch/x87_store.asm and
arch/x87_load.asm) built for an i386 host process, plus the SIGSEGV
harness tests/host/user_trap_host.c that supplies their platform services
(tests/host/user_trap_host.h). Used by the Glide and Mesa Voodoo sessions
and by test_user_trap.py.
"""
from pathlib import Path
import subprocess

ROOT = Path(__file__).resolve().parents[2]
KERNEL = ['-std=c17', '-D_DEFAULT_SOURCE', '-Wall', '-Wextra', '-Werror', '-Wno-unused-parameter',
          '-I', str(ROOT), '-I', str(ROOT / 'src/kernel/include')]


def _run(cmd):
    p = subprocess.run([str(c) for c in cmd], capture_output=True, text=True)
    if p.returncode:
        raise AssertionError('command failed (%d): %s\n%s%s' % (p.returncode, ' '.join(map(str, cmd[:6])) + ' ...',
                                                                 p.stdout[-4000:], p.stderr[-6000:]))
    return p


def objects(out, san, prefix='trap_'):
    """Compile the trap path into out (i386, the caller's sanitizers)."""
    out = Path(out)
    out.mkdir(parents=True, exist_ok=True)
    objs = []
    for source in ('src/kernel/vm/user_trap.c', 'src/kernel/vm/vga_x86.c', 'src/kernel/ndis/x87.c'):
        obj = out / (prefix + Path(source).stem + '.o')
        # An i386 Linux process's user space ends at 4 GiB, not at
        # CIUKI_MAIN_STACK_LIMIT (vm/user_trap.c USER_TRAP_TOP).
        _run(['clang', '-m32', '-O1', '-g', *san, *KERNEL, '-DUSER_TRAP_TOP=0xffffe000u', '-c', ROOT / source,
              '-o', obj])
        objs.append(obj)
    for source in ('src/kernel/arch/x87_store.asm', 'src/kernel/arch/x87_load.asm'):
        obj = out / (prefix + Path(source).stem + '_asm.o')
        _run(['nasm', '-f', 'elf32', ROOT / source, '-o', obj])
        objs.append(obj)
    obj = out / (prefix + 'user_trap_host.o')
    _run(['clang', '-m32', '-O1', '-g', *san, '-std=gnu17', '-Wall', '-Wextra', '-Werror',
          '-I', ROOT / 'src/kernel/include', '-c', ROOT / 'tests/host/user_trap_host.c', '-o', obj])
    objs.append(obj)
    return objs
