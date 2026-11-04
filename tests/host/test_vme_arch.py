"""Production TSS installer and scheduler ordering, with CPU operations faked."""
from pathlib import Path
import re
import subprocess
import tempfile
import unittest
from vm_creation_model import write_model

ROOT = Path(__file__).resolve().parents[2]


def function(source, name):
    match = re.search(r'^(?:static )?[^\n]+\b' + name + r'\([^\n]*\)\s*\{', source, re.M)
    if not match:
        raise AssertionError(name)
    depth, end = 1, match.end()
    while depth:
        depth += (source[end] == '{') - (source[end] == '}')
        end += 1
    return source[match.start():end] + '\n'


class VmeArchitecture(unittest.TestCase):
    def test_production_installer_and_scheduler(self):
        out = ROOT / 'build/host'
        out.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='vme-arch-', dir=out) as directory:
            temp = Path(directory)
            source = (ROOT / 'src/kernel/core/task.c').read_text()
            block = source[source.index('static struct task *rq_head'):source.index('void task_stack_init')]
            for name in ('schedule', 'sched_tick', 'task_sleep_ms', 'task_start', 'sched_tasks', 'kpreempt_point'):
                block += function(source, name)
            hooks = ('#include <ciuki/sync.h>\n#include <ciuki/arch.h>\n'
                     'extern void ndis_user_switch(const struct task *) __attribute__((weak));\n'
                     'extern void ndis_user_task_stopping(struct task *,int) __attribute__((weak));\n'
                     'extern void ndis_user_reaped(struct task *) __attribute__((weak));\n')
            (temp / 'latency_scheduler.inc').write_text(hooks + block)
            sync = (ROOT / 'src/kernel/core/sync.c').read_text()
            (temp / 'deadline_timers.inc').write_text(sync[sync.index('/* F0-46 timers:'):sync.index('/* End F0-46 timers. */')])
            write_model(temp / 'vm_creation_model.inc')
            desc = (ROOT / 'src/kernel/arch/desc.c').read_text()
            # Preserve every production initialization store and descriptor.
            # Only LGDT/LTR and segment reloads cannot execute on the host.
            init = function(desc, 'gdt_init')
            init = init[:init.index('    struct dtr d =')] + '}\n'
            definitions = (function(desc, 'set_gdt') + init)
            (temp / 'vme_desc_init.inc').write_text(definitions)
            binary = temp / 'vme_arch'
            subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                            '-Wno-pointer-to-int-cast', '-ffunction-sections', '-fdata-sections',
                            '-Wl,--gc-sections', '-fsanitize=address,undefined',
                            '-I', str(ROOT / 'src/kernel/include'), '-I', str(temp),
                            str(ROOT / 'tests/host/vme_arch_test.c'),
                            str(ROOT / 'src/kernel/lib/fmt.c'), '-o', str(binary)], check=True)
            subprocess.run([str(binary)], check=True)

    def test_unified_callback_return(self):
        out = ROOT / 'build/host'
        out.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='vme-unified-', dir=out) as directory:
            temp = Path(directory)
            source = (ROOT / 'src/kernel/vm/dos_file_vm.c').read_text()
            body = function(source, 'unified_interrupt')
            begin = body.index('    if (ip==DFV2_CRITICAL+2)')
            end = body.index('    if (ip!=DFV2_DIRECT+2', begin)
            # Execute the unchanged critical-return branch, with all other
            # file gates excluded from this focused transport fixture.
            code = function(source, 'unpack')
            code += ('static int unified_return(struct dosvm *v, struct v86_frame *f) {\n'
                     '    struct dos_file_frame r = unpack(f);\n'
                     '    uint32_t ip = f->tf.eip;\n')
            code += body[begin:end] + '    return -ENOSYS;\n}\n'
            (temp / 'vme_unified_return.inc').write_text(code)
            binary = temp / 'unified'
            subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                            '-ffunction-sections', '-fdata-sections', '-Wl,--gc-sections',
                            '-fsanitize=address,undefined', '-I', str(ROOT / 'src/kernel/include'),
                            '-I', str(temp), str(ROOT / 'tests/host/dosvm_unified_vme_test.c'),
                            str(ROOT / 'src/kernel/vm/dos_unified.c'),
                            str(ROOT / 'src/kernel/vm/v86.c'), str(ROOT / 'src/kernel/vm/dosvm_pic.c'),
                            '-o', str(binary)], check=True)
            subprocess.run([str(binary)], check=True)


if __name__ == '__main__':
    unittest.main()
