"""fx-threadprio: native thread priorities (POSIX) on the shared Win32 table.

Host only; no QEMU and no runner lock. Covers
- the SDK wrappers (sdk/libciuki/priority.c) compiled with the installed
  public headers (sdk/sysroot-overlay) and a scripted call-104 model;
- the public ABI: call number, constants and the documented mapping;
- the kernel side through tests/host/proc/proc_test.c (call 104 on the
  production thread table) and the scheduler model in
  tests/host/scheduler_priorities_test.c (run by test_kernel_latency.py).
"""
import os
from pathlib import Path
import re
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
OVERLAY = ROOT / 'sdk/sysroot-overlay/include'

# Minimal stand-ins for the newlib headers the overlay headers include; the
# overlay's own pthread.h, sched.h, sys/resource.h, sys/types.h and
# sys/unistd.h are compiled unchanged.
SHIMS = {
    'ciuki/runtime.h': '#ifndef CIUKI_RUNTIME_H\n#define CIUKI_RUNTIME_H\n#include <ciuki/abi.h>\n#include <pthread.h>\n'
                       '#include <stdint.h>\nuint32_t host_priority_syscall(uint32_t,uint32_t,uint32_t,uint32_t,uint32_t,uint32_t,uint32_t);\n'
                       '#define CU_CALL(n,b,c,d,s,i,p) host_priority_syscall(CIUKI_SYS_##n,(uint32_t)(b),(uint32_t)(c),(uint32_t)(d),'
                       '(uint32_t)(s),(uint32_t)(i),(uint32_t)(p))\n'
                       'static inline int ciuki_error(uint32_t r) { return r >= (uint32_t)-CIUKI_SYSCALL_ERROR_MAX ? -(int32_t)r : 0; }\n#endif\n',
    'errno.h': '#include <sys/errno.h>\n',
    'unistd.h': '#include <sys/unistd.h>\n',
    'time.h': '#include <sys/time.h>\n',
    'sys/_types.h': '#include <stdint.h>\n#include <stddef.h>\ntypedef uint32_t __id_t;\n',
    'sys/sched.h': '#ifndef _SYS_SCHED_H_\n#define _SYS_SCHED_H_\n#define SCHED_OTHER 0\n#define SCHED_FIFO 1\n#define SCHED_RR 2\n'
                   'struct sched_param { int sched_priority; };\n#endif\n',
    'stdio.h': 'int printf(const char *, ...);\nint puts(const char *);\nstruct _FILE; typedef struct _FILE FILE;\n'
               'extern FILE *stderr;\nint fprintf(FILE *, const char *, ...);\n',
    'stdlib.h': 'void exit(int) __attribute__((noreturn));\n',
}


class ThreadPriorityTests(unittest.TestCase):
    def test_sdk_wrappers(self):
        out = ROOT / 'build/host'
        out.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='threadprio-', dir=out) as directory:
            temp = Path(directory)
            shim = temp / 'shim'
            for name, text in SHIMS.items():
                (shim / name).parent.mkdir(parents=True, exist_ok=True)
                (shim / name).write_text(text)
            resource = subprocess.check_output(['clang', '-print-resource-dir'], text=True).strip()
            binary = temp / 'priority_host'
            subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                            '-fsanitize=address,undefined', '-nostdinc', '-isystem', resource + '/include',
                            '-D_DEFAULT_SOURCE=1', '-D__CIUKIOS__=1',
                            '-I', str(shim), '-I', str(OVERLAY), '-I', str(ROOT / 'src/kernel/include'),
                            str(ROOT / 'tests/host/sdk_priority_host.c'), str(ROOT / 'sdk/libciuki/priority.c'),
                            '-o', str(binary)], check=True)
            result = subprocess.run([str(binary)], capture_output=True, text=True,
                                    env={**os.environ, 'ASAN_OPTIONS': 'detect_leaks=0'})
            print(result.stdout, end='')
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertIn('fx-threadprio SDK', result.stdout)

    def test_public_abi(self):
        abi = (ROOT / 'src/kernel/include/ciuki/abi.h').read_text()
        # Later calls may extend the enum; the existing bindings stay frozen.
        # Both integration lanes append calls: fx-cardbus 107, main's block
        # job 108, fx-ndis 109 (ISA inventory) and 110 (NDIS control device).
        syscalls = abi.split('enum ciuki_syscall {', 1)[1].split('};', 1)[0]
        for name, value in (('SURFACE_REOPEN', 103), ('PRIORITY', 104),
                            ('MAILSLOT', 105), ('DRIVER_CONTROL', 106),
                            ('PCCARD', 107), ('BLOCK_JOB', 108),
                            ('ISA_DEVICE', 109), ('NDIS_DEVICE', 110)):
            self.assertEqual(re.findall(r'^\s*CIUKI_SYS_' + name + r'\s*=\s*(\d+)\s*,',
                                        syscalls, re.M), [str(value)], name)
        steps = dict(re.findall(r'#define CIUKI_THREAD_PRIORITY_(\w+) \(?(-?\d+)\)?', abi))
        # Microsoft THREAD_PRIORITY_* values (processthreadsapi.h / winbase.h).
        self.assertEqual(steps, {'IDLE': '-15', 'LOWEST': '-2', 'BELOW_NORMAL': '-1', 'NORMAL': '0',
                                 'ABOVE_NORMAL': '1', 'HIGHEST': '2', 'TIME_CRITICAL': '15'})
        header = (OVERLAY / 'ciuki/priority.h').read_text()
        for row in ('| -15 | THREAD_PRIORITY_IDLE | 19 | 19 | 1, idle class |',
                    '| -1 | THREAD_PRIORITY_BELOW_NORMAL | 3 | 1..4 | 6 |',
                    '| 15 | THREAD_PRIORITY_TIME_CRITICAL | -19 | -19..-20 | 15 |'):
            self.assertIn(row, header)
        # One table: the kernel's nice column is the one documented.
        table = (ROOT / 'src/kernel/proc/priority.c').read_text()
        nices = re.findall(r'\{ CIUKI_THREAD_PRIORITY_\w+, (-?\d+) \}', table)
        self.assertEqual(nices, ['19', '6', '3', '0', '-2', '-5', '-19'])
        # Win32 paths use the shared class, no private copy of the old expression.
        for path in ('src/kernel/proc/win32/system.c', 'src/kernel/proc/win32/process.c', 'src/kernel/proc/win32/service.c'):
            text = (ROOT / path).read_text()
            self.assertIn('proc_priority_kind(', text, path)
            self.assertNotIn('== -15 ? P_IDLE', text, path)

    def test_logon_ui_high_class(self):
        """fx-animfluid round 3: the trusted logon screen is spawned in the high
        class (level 13, SetPriorityClass's HIGH_PRIORITY_CLASS base), above the
        session desktop's compositor class (9) it shows "Please wait" for; the
        scheduler behaviour is scheduler_priorities_test.c logon_ui_class_test."""
        text = (ROOT / 'src/kernel/proc/supervisor.c').read_text()
        self.assertIn('if (role == CIUKI_SECURITY_ROLE_LOGON_UI) task_set_class(thread->task, P_HIGH);', text)
        task_h = (ROOT / 'src/kernel/include/ciuki/task.h').read_text()
        self.assertIn('#define SCHED_HIGH 13u', task_h)
        self.assertIn('{ SCHED_DEVICE, SCHED_FOREGROUND, CIUKI_SCHED_NORMAL, 0, SCHED_HIGH }',
                      (ROOT / 'src/kernel/core/task.c').read_text())


if __name__ == '__main__':
    unittest.main()
