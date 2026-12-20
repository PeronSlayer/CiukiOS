"""Replay production latency policy with deterministic time, never QEMU."""
import os
import json
from pathlib import Path
import re
import runpy
import subprocess
import tempfile
import unittest
from vm_creation_model import write_model

ROOT = Path(__file__).resolve().parents[2]


class KernelLatencyTests(unittest.TestCase):
    def test_win32_syscall_attribution(self):
        out = ROOT / 'build/host'
        out.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='win32-latency-', dir=out) as directory:
            temp = Path(directory)
            source = (ROOT / 'src/kernel/proc/win32/syscall.c').read_text()
            begin = source.index('static void w32_latency_begin(')
            end = source.index('int32_t w32_syscall(', begin)
            (temp / 'syscall_latency_policy.inc').write_text(
                '#include "' + str(ROOT / 'src/kernel/core/lease_perf.h') + '"\n' + source[begin:end])
            (temp / 'activity_poll.inc').write_text('#include <ciuki/kpages.h>\n#include "' + str(ROOT / 'tests/host/boot_buffers_fixture.h') + '"\n' + source[source.index('/* IRQ0 only captures'):source.index('/* Native calls issued')])
            (temp / 'native_latency_hooks.inc').write_text(source[source.index('/* Native calls issued by the Win32 personality'):])
            native = (ROOT / 'src/kernel/core/syscall.c').read_text()
            (temp / 'native_latency_dispatch.inc').write_text(native[native.index("/* USER's desktop transport"):])
            binary = temp / 'policy'
            command = ['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                            '-fno-sanitize-recover=all',
                            '-I', str(ROOT / 'src/kernel/include'), '-I', str(temp)]
            unavailable = False
            for unit in ('syscall_latency_test.c', 'native_syscall_latency_test.c'):
                compile_unit = [*command, str(ROOT / 'tests/host/win32' / unit)]
                subprocess.run([*compile_unit, '-fsanitize=undefined', '-o', str(binary)], check=True)
                subprocess.run([str(binary)], check=True)
                subprocess.run([*compile_unit, '-fsanitize=address,undefined', '-o', str(binary)], check=True)
                result = subprocess.run([str(binary)], capture_output=True, text=True)
                if ('LeakSanitizer has encountered a fatal error' in result.stderr and
                        not any(marker in result.stderr for marker in
                                ('ERROR: AddressSanitizer', 'runtime error:', 'latency line'))):
                    unavailable = True
                else:
                    self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            if unavailable:
                self.skipTest('UBSan policy passed; ASan/LSan unavailable under sandbox ptrace, leak detection remains enabled')

    def test_bounded_cached_filesystem_walks(self):
        out = ROOT / 'build/host'
        out.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='bounded-fs-', dir=out) as directory:
            temp = Path(directory)
            source = (ROOT / 'src/kernel/fs/fat.c').read_text()
            source = source.replace('uint32_t off=offset(v,c), x;', 'model_charge(1000); uint32_t off=offset(v,c), x;')
            # fx-q3io: a walk decodes the links of a held FAT sector in
            # link_next(); charge each such decode like a get_copy decode.
            held = 'uint32_t x=v->type==32 ? fs_rd32(r->b+off%512) : fs_rd16(r->b+off%512);'
            self.assertEqual(source.count(held), 1)
            source = source.replace(held, 'model_charge(1000); ' + held)
            (temp / 'bounded_fat.inc').write_text(source)
            source = (ROOT / 'src/kernel/fs/cache.c').read_text()
            source = source.replace('if (++probes>32)', 'model_charge(1000); if (++probes>32)')
            source = source.replace('static void scan_service(unsigned *work)\n{ if',
                                    'static void scan_service(unsigned *work)\n{ model_charge(1000); if')
            source = source.replace('blocks[at]->lba<b->lba', '(model_charge(250), blocks[at]->lba<b->lba)')
            source = source.replace('blocks[j]=blocks[j-1];', '{ model_charge(250); blocks[j]=blocks[j-1]; }')
            (temp / 'bounded_cache.inc').write_text(source)
            for mode in ('FAT', 'CACHE'):
                binary = temp / mode
                extra = [str(ROOT / 'src/kernel/fs/blkreq.c')]
                if mode == 'FAT': extra.append(str(ROOT / 'src/kernel/fs/cache.c'))
                subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                                '-DFS_HOST', '-D_POSIX_C_SOURCE=200809L', '-DBOUNDED_' + mode, '-pthread',
                                '-ffunction-sections', '-fdata-sections', '-Wl,--gc-sections',
                                '-fsanitize=address,undefined', '-I', str(ROOT / 'src/kernel/include'),
                                '-I', str(ROOT / 'src/kernel/fs'), '-I', str(temp),
                                str(ROOT / 'tests/host/fs/bounded_work_test.c'),
                                str(ROOT / 'src/kernel/fs/fs_port.c'), *extra, '-o', str(binary)], check=True)
                subprocess.run([str(binary)], check=True, env={**os.environ, 'ASAN_OPTIONS': 'detect_leaks=0'})

    def test_bounded_dos_metadata_names(self):
        out = ROOT / 'build/host'
        out.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='bounded-names-', dir=out) as directory:
            temp = Path(directory)
            source = (ROOT / 'src/kernel/fs/fs_ro.c').read_text()
            source = source.replace('for (struct ro_page *p = v->pages; p; p = p->next) {',
                                    'for (struct ro_page *p = v->pages; p; p = p->next) { model_charge(1000);')
            source = source.replace('const uint8_t *x=(const uint8_t *)a->name,',
                                    'model_charge(64000); const uint8_t *x=(const uint8_t *)a->name,')
            source = source.replace('*at(v,j)=*at(v,j-1);', 'model_charge(2000); *at(v,j)=*at(v,j-1);')
            source = source.replace('path_equal(', 'model_equal(')
            (temp / 'bounded_names.inc').write_text(source)
            binary = temp / 'names'
            subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                            '-DFS_HOST', '-D_POSIX_C_SOURCE=200809L', '-pthread',
                            '-ffunction-sections', '-fdata-sections', '-Wl,--gc-sections',
                            '-fsanitize=address,undefined', '-I', str(ROOT / 'src/kernel/include'),
                            '-I', str(ROOT / 'src/kernel/fs'), '-I', str(temp),
                            str(ROOT / 'tests/host/fs/bounded_dos_names_test.c'),
                            *[str(ROOT / ('src/kernel/fs/' + name + '.c')) for name in
                              ('fs_port', 'blkreq', 'cache', 'path')], '-o', str(binary)], check=True)
            subprocess.run([str(binary)], check=True, env={**os.environ, 'ASAN_OPTIONS': 'detect_leaks=0'})

    def test_bounded_memory_walks(self):
        out = ROOT / 'build/host'
        out.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='bounded-memory-', dir=out) as directory:
            temp = Path(directory)
            source = (ROOT / 'src/kernel/core/vmm.c').read_text().split('/* ---- user address spaces ---- */', 1)[1]
            source = source.replace('uint32_t old = pt[j];', 'charge(1000); uint32_t old = pt[j];')
            source = source.replace('if (pd[i] & PTE_P) {', 'charge(1000); if (pd[i] & PTE_P) {')
            (temp / 'bounded_aspace.inc').write_text(source)
            source = (ROOT / 'src/kernel/proc/uaddr.c').read_text()
            source = source.replace('for (uint32_t va = base; va < end; va += PAGE_SIZE) {',
                                    'for (uint32_t va = base; va < end; va += PAGE_SIZE) { charge(1000);')
            source = source.replace('while (j < 1024 && !pt[j]) j++;',
                                    'while (j < 1024 && !pt[j]) { charge(250); j++; }')
            tree_loop = 'for (struct ua_extent *e=u->root; e;) {'
            self.assertEqual(source.count(tree_loop), 1)
            source = source.replace(tree_loop, tree_loop + ' charge(1000); tree_visits++;')
            self.assertIn('walk_step();', source)
            source = source.replace('walk_step();', 'charge(1000); range_visits++; walk_step();')
            (temp / 'bounded_uaddr.inc').write_text(source)
            binary = temp / 'memory'
            subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                            '-ffunction-sections', '-fdata-sections', '-Wl,--gc-sections',
                            '-fsanitize=address,undefined', '-I', str(ROOT / 'src/kernel/include'),
                            '-I', str(temp), str(ROOT / 'tests/host/bounded_memory_test.c'), '-o', str(binary)], check=True)
            subprocess.run([str(binary)], check=True, env={**os.environ, 'ASAN_OPTIONS': 'detect_leaks=0'})

    def test_pic_mask_write_sites(self):
        # Enumerate the owners, not just a call total: adding an IMR toggle
        # to a request path must fail even if another site is removed.
        allowed = {
            ('arch/pic_pit.c', 'pic_unmask'): ['pic_unmask(2)'],
            ('arch/pic_pit.c', 'pit_init'): ['pic_unmask(0)'],
            ('core/registry.c', 'chain_mask'): ['pic_mask(irq)'],
            ('core/registry.c', 'chain_resume'): ['pic_unmask(irq)'],
            ('core/registry.c', 'irq_chain_add'): ['pic_unmask(irq)'],
            # fx-r300 D10 (f7-family-radeon-r300.md): a threaded member keeps the shared
            # line masked until every thread half completes (IRQF_ONESHOT); the rearm
            # is the chain's own deferral/rearm, never a request path.
            ('core/registry.c', 'chain_thread_rearm'): ['pic_unmask(irq)'],
            ('core/serial.c', 'serial_writer_init'): ['pic_unmask(uart_irq)'],
            ('drivers/com.c', 'attach_route'): ['pic_unmask(irq)'],
            # f1-115: IRQ6 handler attach/detach/quarantine only, never per request.
            ('drivers/floppy_platform.c', 'real_irq'): ['pic_unmask(6)', 'pic_mask(6)'],
            # f1-114: an exclusively claimed ECP ISA route is masked once at admission.
            ('drivers/lpt.c', 'lpt_admit'): ['pic_mask(r->irq)'],
            # fx-ataerr: the channel containment moved, unchanged, from failure() to contain().
            ('drivers/ata.c', 'contain'): ['pic_mask(c->irq)'],
            # T23 c42f556e: the fence shared by ata_channel_idle and the empty-channel fence.
            ('drivers/ata.c', 'channel_fence_master'): ['pic_mask(c->irq)'],  # fx-hlautorun: channel_fence's body
            ('drivers/ata.c', 'ata_init'): ['pic_unmask(c->irq)'],
            # fx-sata: a native SATA host in legacy mode on IRQ14/15: handler activation
            # after the resource activation, quarantine, the failed-stop fence (as ata.c
            # failure/channel_fence_master) and the registry-idle detach; never per command.
            ('drivers/sata_native.c', 'host_get'): ['pic_unmask(irq)'],
            ('drivers/sata_native.c', 'quarantine'): ['pic_mask(irq)'],
            ('drivers/sata_native.c', 'native_fence'): ['pic_mask(irq)'],
            ('drivers/sata_native.c', 'sata_native_registry_idle'): ['pic_mask(irq)'],
            ('drivers/i8042.c', 'quarantine'): ['pic_mask(1)', 'pic_mask(12)'],
            # fx-vmps2: a failed/missing AUX device leaves IRQ12 masked at activation.
            ('drivers/i8042.c', 'i8042_init'): ['pic_unmask(1)', 'pic_unmask(12)', 'pic_mask(12)'],
            # fx-e500in combined round (IN-1): the native-first activation's
            # D2h/D3h loopback opens IRQ1/IRQ12 under temporary handlers and
            # masks them again before the regular path attaches; boot only.
            ('drivers/i8042.c', 'irq_proof'): ['pic_unmask(1)', 'pic_unmask(12)', 'pic_mask(1)', 'pic_mask(12)'],
            # fx-bc-mm: the SB16 quarantine-only mask moved, unchanged, into the
            # per-device shutdown shared by the primary and auxiliary engines.
            ('audio/backend.c', 'backend_dma_shutdown'): ['pic_mask(5)'],
            ('audio/backend.c', 'backend_dma_init'): ['pic_unmask(5)'],
            ('vm/biosvm.c', 'biosvm_init_for'): ['pic_unmask(1)', 'pic_unmask(12)'],
            ('probes/registry_probe.c', 'shared_fixture'): ['pic_mask((unsigned)irq)'],
            # fx-cardbus round 2: Linux's ISA autoprobe (kernel/irq/autoprobe.c) on
            # lines nobody owns, once per CardBus bridge at boot: started, masked by
            # their first interrupt, stopped; never on a request path.
            ('arch/irq_autoprobe.c', 'irq_probe_start'): ['pic_unmask(irq)'],
            ('arch/irq_autoprobe.c', 'irq_probe_fired'): ['pic_mask(irq)'],
            ('arch/irq_autoprobe.c', 'irq_probe_stop'): ['pic_mask(irq)'],
            # fx-cardbus round 2: a 16-bit PC Card's ISA line: opened with its
            # first handler (Linux __setup_irq -> irq_startup), masked with its last
            # (free_irq -> irq_shutdown); and the COM driver's PC Card UART line.
            ('drivers/pcmcia/kernel_platform.c', 'isa_attach'): ['pic_unmask(m->irq)'],
            ('drivers/pcmcia/kernel_platform.c', 'isa_detach'): ['pic_mask(m->irq)'],
            ('drivers/com.c', 'pccard_line_attach'): ['pic_unmask(irq)'],
            ('drivers/com.c', 'pccard_line_detach'): ['pic_mask(irq)'],
            # fx-ndis round 34 (lead decision 1: contain a faulting ISA card at the
            # interrupt controller): an ISA network card has no INTx disable bit, so its
            # line is the isolated host's source mask (userhost.c masks the source while
            # the host's ISR/DPC run and rearms it after, as the PCI INTx disable bit; the
            # host's stop/fault masks it). isa_original_fence masks the old line once
            # while the configuration manager reprograms a card's resources.
            ('ndis/native.c', 'isa_mask'): ['pic_mask(line)', 'pic_unmask(line)'],
            ('ndis/native.c', 'isa_original_fence'): ['pic_mask(x->start==2?9:x->start)'],
        }
        actual = {}
        call = re.compile(r'\bpic_(?:mask|unmask)\s*\(')
        definition = re.compile(r'^\w[^;{}]*?\b(\w+)\([^;{}]*\)\s*\{', re.M)
        for path in sorted((ROOT / 'src/kernel').rglob('*.c')):
            # Ignore comments, while retaining all executable source text.
            source = re.sub(r'/\*.*?\*/|//[^\n]*', '', path.read_text(), flags=re.S)
            if not call.search(source):
                continue
            for match in definition.finditer(source):
                depth, end = 1, match.end()
                while depth:
                    depth += (source[end] == '{') - (source[end] == '}')
                    end += 1
                body = source[match.end():end - 1]
                calls = []
                for found in call.finditer(body):
                    closing, pos = 1, found.end()
                    while closing:
                        closing += (body[pos] == '(') - (body[pos] == ')')
                        pos += 1
                    calls.append(re.sub(r'\s+', '', body[found.start():pos]))
                if calls:
                    actual[(path.relative_to(ROOT / 'src/kernel').as_posix(), match[1])] = calls
        self.assertEqual(actual, allowed)
        print('PIC sites: initial handler activation, quarantine, chain deferral/rearm and H-page probe only PASS')

    def test_pmm_scan_reserve_and_rollback_chunks(self):
        out = ROOT / 'build/host'
        out.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='pmm-audit-', dir=out) as directory:
            temp = Path(directory)
            # Instrument only the bitmap memory boundary, retaining every
            # production loop and mutation. Charge a conservative model
            # microsecond per access; no host wall-time assertion.
            source = (ROOT / 'src/kernel/core/pmm.c').read_text()
            source = source.replace('{ return bitmap[', '{ audit_mem(); return bitmap[')
            source = source.replace('{ bitmap[', '{ audit_mem(); bitmap[')
            (temp / 'pmm_audit.inc').write_text(source)
            harness = (ROOT / 'tests/host/pmm_contig_test.c').read_text()
            harness = harness.replace('static uint32_t test_irq_save(void) { return 0; }', '''
static unsigned irq_depth, accesses, maximum;
static void audit_mem(void) { if (irq_depth) accesses++; }
static uint32_t test_irq_save(void) { if (!irq_depth++) accesses=0; return irq_depth==1 ? 0x200 : 0; }''')
            harness = harness.replace('static void test_irq_restore(uint32_t f) { (void)f; }', '''
static void test_irq_restore(uint32_t f) {
    if (f & 0x200) { CHECK(irq_depth==1 && accesses<=64); if(accesses>maximum) maximum=accesses; }
    irq_depth--;
}''')
            harness = harness.replace('#include "../../src/kernel/core/pmm.c"', '#include "pmm_audit.inc"')
            harness = harness.replace('../../src/kernel/core/ledger.c', str(ROOT / 'src/kernel/core/ledger.c'))
            harness = harness.replace('return failures ? 1 : 0;', '''
    CHECK(maximum==64 && !irq_depth);
    printf("PMM IRQ audit: max=%uus model (64 bitmap accesses), fragmentation/reserve/rollback PASS\\n",maximum);
    return failures ? 1 : 0;''')
            (temp / 'audit.c').write_text(harness)
            binary = temp / 'audit'
            subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                            '-fsanitize=address,undefined', '-I', str(ROOT / 'src/kernel/include'),
                            '-I', str(temp), str(temp / 'audit.c'), '-o', str(binary)], check=True)
            subprocess.run([str(binary)], check=True, env={**os.environ, 'ASAN_OPTIONS': 'detect_leaks=0'})

    def test_pic_mask_transactions_and_ten_second_timer(self):
        out = ROOT / 'build/host'
        out.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='irq-audit-', dir=out) as directory:
            temp = Path(directory)
            source = (ROOT / 'src/kernel/core/timing.c').read_text()
            begin = source.index('static inline uint64_t rdtsc(void)')
            end = source.index('\nvoid crit_begin(void)', begin)
            (temp / 'latency_timing.inc').write_text(source[:begin] + source[end:])
            source = (ROOT / 'src/kernel/arch/pic_pit.c').read_text()
            begin = source.index('void pic_unmask(')
            end = source.index('static void shared_tick_work(', begin)
            (temp / 'latency_pic.inc').write_text('static uint8_t mask_master=0xff, mask_slave=0xff;\n' + source[begin:end])
            binary = temp / 'audit'
            subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                            '-fsanitize=address,undefined', '-I', str(ROOT / 'src/kernel/include'),
                            '-I', str(temp), str(ROOT / 'tests/host/pic_mask_latency_test.c'),
                            '-o', str(binary)], check=True)
            subprocess.run([str(binary)], check=True, env={**os.environ, 'ASAN_OPTIONS': 'detect_leaks=0'})
    def test_dosvm_perf_irq_work(self):
        out = ROOT / 'build/host'
        out.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='perf-irq-', dir=out) as directory:
            binary = Path(directory) / 'perf-irq'
            subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                            '-Wno-unused-function', '-ffunction-sections', '-fdata-sections',
                            '-Wl,--gc-sections', '-fsanitize=address,undefined',
                            '-fsanitize-coverage=trace-pc-guard,trace-loads,trace-stores,trace-div',
                            '-I', str(ROOT / 'src/kernel/include'),
                            str(ROOT / 'tests/host/dosvm_perf_irq_test.c'), '-o', str(binary)], check=True)
            subprocess.run([str(binary)], check=True, env={**os.environ, 'ASAN_OPTIONS': 'detect_leaks=0'})

    def test_critical_section_attribution(self):
        out = ROOT / 'build/host'
        out.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='timing-', dir=out) as directory:
            temp = Path(directory)
            source = (ROOT / 'src/kernel/core/timing.c').read_text()
            begin = source.index('static inline uint64_t rdtsc(void)')
            end = source.index('\nvoid crit_begin(void)', begin)
            # Replace only the CPU instruction boundary; retain all policy.
            (temp / 'latency_timing.inc').write_text(source[:begin] + source[end:])
            binary = temp / 'timing'
            subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                            '-fsanitize=address,undefined', '-I', str(ROOT / 'src/kernel/include'),
                            '-I', str(temp), str(ROOT / 'tests/host/kernel_timing_test.c'),
                            '-o', str(binary)], check=True)
            subprocess.run([str(binary)], check=True, env={**os.environ, 'ASAN_OPTIONS': 'detect_leaks=0'})

    def test_contention_record_budget(self):
        out = ROOT / 'build/host'
        out.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='contention-budget-', dir=out) as directory:
            binary = Path(directory) / 'budget'
            subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                            '-Wno-unused-function', '-DFS_HOST', '-D_POSIX_C_SOURCE=200809L', '-pthread',
                            '-ffunction-sections', '-fdata-sections', '-Wl,--gc-sections',
                            '-fsanitize=address,undefined', '-I', str(ROOT / 'src/kernel/include'),
                            str(ROOT / 'tests/host/contention_budget_test.c'),
                            *[str(ROOT / ('src/kernel/fs/' + unit + '.c')) for unit in ('fs_port', 'blkreq', 'vfs')],
                            str(ROOT / 'src/kernel/lib/fmt.c'), '-o', str(binary)], check=True)
            subprocess.run([str(binary)], check=True, env={**os.environ, 'ASAN_OPTIONS': 'detect_leaks=0'})

    def test_i8042_pacing_bound(self):
        out = ROOT / 'build/host'
        out.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='pacing-', dir=out) as directory:
            temp = Path(directory)
            source = (ROOT / 'src/kernel/drivers/i8042.c').read_text()
            begin = source.index('static uint8_t physical_read(')
            end = source.index('static void physical_write(', begin)
            (temp / 'latency_i8042_pacing.inc').write_text(source[begin:end])
            binary = temp / 'pacing'
            subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                            '-fsanitize=address,undefined', '-I', str(temp),
                            str(ROOT / 'tests/host/i8042_pacing_test.c'), '-o', str(binary)], check=True)
            subprocess.run([str(binary)], check=True, env={**os.environ, 'ASAN_OPTIONS': 'detect_leaks=0'})

    def test_desktop_storage_reason(self):
        out = ROOT / 'build/host'
        out.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='storage-notice-', dir=out) as directory:
            temp = Path(directory)
            source = (ROOT / 'apps/desktop/desktop.c').read_text()
            begin = source.index('static void storage_poll(')
            # G9 declares the Run helpers right after storage_poll.
            end = source.index('static int run_submit(struct desktop *', begin)
            (temp / 'latency_storage_notice.inc').write_text(source[begin:end])
            binary = temp / 'notice'
            subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                            '-fsanitize=address,undefined', '-I', str(temp),
                            '-I', str(ROOT / 'src/kernel/include'),
                            str(ROOT / 'tests/host/desktop/storage_notice_test.c'), '-o', str(binary)], check=True)
            subprocess.run([str(binary)], check=True, env={**os.environ, 'ASAN_OPTIONS': 'detect_leaks=0'})

    def test_desktop_accel_notice(self):
        out = ROOT / 'build/host'
        out.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='accel-notice-', dir=out) as directory:
            temp = Path(directory)
            source = (ROOT / 'apps/desktop/desktop.c').read_text()
            begin = source.index('void accel_notice_text(')
            end = source.index('static void storage_poll(', begin)
            (temp / 'latency_accel_notice.inc').write_text(source[begin:end])
            binary = temp / 'notice'
            subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                            '-fsanitize=address,undefined', '-I', str(temp),
                            '-I', str(ROOT / 'src/kernel/include'),
                            str(ROOT / 'tests/host/desktop/accel_notice_test.c'), '-o', str(binary)], check=True)
            subprocess.run([str(binary)], check=True, env={**os.environ, 'ASAN_OPTIONS': 'detect_leaks=0'})

    def test_diagnostics_require_explicit_boot_selection(self):
        menu = (ROOT / 'src/boot/ciukldr/menu.inc').read_text()
        platform = (ROOT / 'src/boot/ciukldr/platform.inc').read_text()
        accept = platform.split('mov byte [selector_fw], 1', 1)[1]
        self.assertIn('call selector_accept\n    or byte [B(flags)+1], CBI_F_DIAG_VERBOSE >> 8', accept)
        screen = menu.split('.log:', 1)[1].split('.probe:', 1)[0]
        self.assertIn('or byte [B(flags)+1], CBI_F_DIAG_VERBOSE >> 8', screen)
        self.assertEqual(menu.count('CBI_F_DIAG_VERBOSE'), 1)
        for path in ('usb/uhci.c', 'usb/usb_hid.c', 'vm/dosvm_perf.inc', 'drivers/video/s3savage/owner.c'):
            self.assertIn('CBI_F_DIAG_VERBOSE', (ROOT / 'src/kernel' / path).read_text(), path)
        for suite in ('f0-smoke', 'f1-usb', 'f4-audio', 'f3-vm'):
            cases = json.loads((ROOT / 'tests/suites' / (suite + '.json')).read_text())['cases']
            for case in cases:
                # All probe cases use fw_cfg unless explicitly cfg-driven;
                # normal boot intentionally has no diagnostic selector.
                if case.get('kind') != 'normal-boot':
                    self.assertEqual(case.get('selector_source', 'fw_cfg'), 'fw_cfg', case['id'])

    def test_scheduler_and_sampler(self):
        self._scheduler_and_sampler()

    def test_udelay_active_caller(self):
        folder=ROOT/'build/host'; folder.mkdir(parents=True,exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='udelay-caller-',dir=folder) as directory:
            tmp=Path(directory)
            source=(ROOT/'src/kernel/core/sync.c').read_text()
            start=source.index('static uint64_t us_cycles(')
            end=source.index('\ngen_t gen_alloc(',start)
            (tmp/'udelay_production.inc').write_text(source[start:end])
            binary=tmp/'caller'
            subprocess.run(['clang','-std=c17','-O1','-g','-mno-red-zone','-Wall','-Wextra','-Werror',
                '-fsanitize=address,undefined','-fno-sanitize-recover=all',
                '-I',str(ROOT/'src/kernel/include'),'-I',str(tmp),
                str(ROOT/'tests/host/udelay_caller_test.c'),'-o',str(binary)],check=True)
            subprocess.run([str(binary)],check=True)

    def test_graphics_waits(self):
        self._scheduler_and_sampler(only_graphics=True)

    def _scheduler_and_sampler(self, only_graphics=False):
        out = ROOT / 'build/host'
        out.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='latency-', dir=out) as directory:
            temp = Path(directory)
            source = (ROOT / 'src/kernel/core/task.c').read_text()
            block = source[source.index('static struct task *rq_head'):source.index('void task_stack_init')]
            # fx-scperf round 2: task_yield_process (PeekMessage's yield).
            for name in ('schedule', 'sched_tick',
                         'task_sleep_ms', 'task_start', 'sched_tasks', 'kpreempt_point', 'task_yield_process'):
                match = re.search(r'^(?:static )?[^\n]+\b' + name + r'\([^\n]*\)\s*\{', source, re.M)
                self.assertIsNotNone(match, name)
                depth, end = 1, match.end()
                while depth:
                    depth += (source[end] == '{') - (source[end] == '}')
                    end += 1
                block += source[match.start():end] + '\n'
            # f6-05/f6-06: task.c's scheduler calls these weak NDIS user-host
            # hooks and the TSS I/O-bitmap installer, whose declarations and
            # definition sit outside the sliced region. Declare the hooks (null
            # in the host model) and give arch_io_install a no-op body so the
            # standalone scheduler model still compiles and links.
            ndis_hooks = ('extern void ndis_user_switch(const struct task *) __attribute__((weak));\n'
                          'extern void ndis_user_task_stopping(struct task *,int) __attribute__((weak));\n'
                          'extern void ndis_user_reaped(struct task *) __attribute__((weak));\n'
                          'struct arch_io_range;\n'
                          '__attribute__((weak)) void arch_io_install(const struct arch_io_range *r, unsigned n)'
                          ' { (void)r; (void)n; }\n')
            (temp / 'latency_scheduler.inc').write_text('#include <ciuki/sync.h>\n' + ndis_hooks + block)
            # Exercise the target service policy verbatim (FS_HOST uses a
            # pthread observer and cannot reproduce voluntary task handoffs).
            port_source = (ROOT / 'src/kernel/fs/fs_port.c').read_text()
            service_begin = port_source.index('void fs_service(void)\n{')
            service_end = port_source.index('\n/* T23 trial', service_begin)
            yield_begin = source.index('void task_yield(void)\n{')
            yield_end = source.index('\nvoid task_sleep_ms(', yield_begin)
            (temp / 'fs_service_policy.inc').write_text(
                'static struct task *fs_worker;\nstatic uint32_t service_tick;\n' +
                source[yield_begin:yield_end] + port_source[service_begin:service_end])
            # fx-kstall: real presenter wait boundary, owner pacing and DRM
            # fence loop beside the production scheduler/timers. Only MMIO,
            # elapsed CPU time and hardware completion are modeled.
            def function(text, name):
                match = re.search(r'^(?:static )?[^\n]+\b' + name + r'\([^\n]*\)\s*\{', text, re.M)
                self.assertIsNotNone(match, name)
                depth, end = 1, match.end()
                while depth:
                    depth += (text[end] == '{') - (text[end] == '}')
                    end += 1
                return text[match.start():end] + '\n'
            fbdev = (ROOT / 'src/kernel/drivers/fbdev.c').read_text()
            owner = (ROOT / 'src/kernel/drivers/video/s3savage/owner.c').read_text()
            platform = (ROOT / 'src/kernel/drivers/video/s3savage/platform.c').read_text()
            savage3d=(ROOT/'src/kernel/drivers/video/s3savage/savage3d.c').read_text()
            mesa_owner=(ROOT/'src/kernel/drivers/video/s3savage/savage3d_owner.c').read_text()
            first=mesa_owner.index('struct savage_mesa_client {')
            last=mesa_owner.index('\n};',first)+4
            (temp/'kstall_client.inc').write_text(mesa_owner[first:last])
            # upd13h integration (fx-q3submit): this model runs without the deferred
            # command queue; mesa_close's queue release must find none.
            (temp/'kstall_close.inc').write_text(
                'static void mesa_defer_end(struct savage_mesa_client *m) { CHECK(!m->defer_storage); }\n' +
                function(mesa_owner,'lost_idle') +
                function(mesa_owner,'mesa_close') +
                function(mesa_owner[mesa_owner.index('static int mesa_terminal_retire(struct savage2d *engine)\n{'):], 'mesa_terminal_retire'))
            # fx-gtad3d round 3: owner_wait_point and hw_delay meter a runtime
            # stop (stop_metering, stop_* counters, the owner's hw_now clock).
            # The counters come from owner.c verbatim; hw_now is the model's
            # microsecond clock (cycles), like fake_now.
            metering = owner[owner.index('static bool stop_metering;'):]
            metering = metering[:metering.index('static void owner_wait_point(')]
            self.assertIn('stop_wait_us', metering)
            (temp / 'kstall_waits.inc').write_text(
                '\n'.join(function(fbdev, n) for n in ('fbdev_hw_wait_point', 'fbdev_render3d_yield', 'fbdev_render3d_sleep')) +
                'static uint64_t hw_now(void *ctx) { (void)ctx; return cycles; }\n' + metering +
                function(owner, 'owner_wait_point') + function(owner, 'savage2d_wait_point') +
                function(owner, 'hw_write_bci').replace('bci[i] = words[i];', 'cpu(20); bci[i] = words[i];') + function(owner, 'hw_delay') +
                function((ROOT/'src/kernel/drivers/video/s3savage/engine_ddx.c').read_text(), 'status_read') +
                # fx-biosfast: platform_checkpoint/platform_delay account their
                # time in platform.c's transaction counters.
                'static uint64_t transaction_delay_cycles,transaction_poll_cycles;\n' +
                function(platform, 'platform_checkpoint') + function(platform, 'platform_delay') +
                function(owner, 'wait_may_sleep') + function(owner, 'stream_yield_slice') +
                function(owner, 'wait_sleep') +
                # upd13h integration (fx-q3submit): the production ticket wait is
                # drm_wait_written; savage2d_drm_wait only adds the deferred queue,
                # which this model never fills (defer_drain must not run).
                'enum { DEFER_NOWAIT, DEFER_ALL, DEFER_TICKET, DEFER_ROOM };\n'
                # fx-q3net2: room_words, the batch a DEFER_ROOM drain makes room for.
                'static int defer_drain(struct savage2d *s,int mode,uint64_t ticket,unsigned room,const uint32_t *room_words)\n'
                '{ (void)s;(void)mode;(void)ticket;(void)room;(void)room_words; CHECK(false); return -EIO; }\n' +
                function(owner, 'drm_unwritten') + function(owner, 'drm_wait_written') +
                function(owner, 'savage2d_drm_wait') +
                function(mesa_owner, 'memory_read').replace('memory_read(', 'owner_memory_read(').replace('savage2d_wait_point();', 'if (fixed) savage2d_wait_point(); cpu(20);') +
                function(savage3d, 'memory_read') + function(savage3d, 'memory_write') +
                function(savage3d, 'mesa_guards') + function(savage3d, 'savage3d_mesa_retire'))
            timing = (ROOT / 'src/kernel/core/timing.c').read_text()
            begin = timing.index('static inline uint64_t rdtsc(void)')
            end = timing.index('\nvoid crit_begin(void)', begin)
            timing = (timing[:begin] + timing[end:]).replace('uint64_t g_tsc_per_ms;', 'extern uint64_t g_tsc_per_ms;')
            (temp / 'latency_timing.inc').write_text(timing)
            timers = (ROOT / 'src/kernel/core/sync.c').read_text()
            (temp / 'deadline_timers.inc').write_text(timers[timers.index('/* F0-46 timers:'):timers.index('/* End F0-46 timers. */')])
            pit = (ROOT / 'src/kernel/arch/pic_pit.c').read_text()
            (temp / 'pit_timer.inc').write_text(pit[pit.index('static void shared_tick_work('):pit.index('void pit_init(')])
            write_model(temp / 'vm_creation_model.inc')
            # Execute the native event/kwait path, not LWIP_HOST's pthread
            # condition variables. Only the privileged EFLAGS read is faked.
            port = (ROOT / 'src/kernel/net/lwip/sys_arch.c').read_text()
            instruction = '__asm__ volatile("pushfl; popl %0" : "=r"(flags));'
            self.assertEqual(port.count(instruction), 1)
            (temp / 'native_poll_port.inc').write_text(
                'struct proc_object;\n'
                'uint32_t *net_socket_flags(struct proc_object *) __attribute__((weak));\n'
                'int net_socket_close_wait_udp(struct proc_object *) __attribute__((weak));\n' +
                port.replace(instruction, 'flags = read_eflags();'))
            def functions(path, names):
                text = (ROOT / path).read_text()
                result = ''
                for name in names:
                    match = re.search(r'^[^\n]+\b' + name + r'\([^\n]*\)\s*\{', text, re.M)
                    self.assertIsNotNone(match, name)
                    depth, end = 1, match.end()
                    while depth:
                        depth += (text[end] == '{') - (text[end] == '}')
                        end += 1
                    result += text[match.start():end] + '\n'
                return result
            (temp / 'native_poll_process.inc').write_text(
                'extern void play_runtime_stopping(struct process *) __attribute__((weak));\n' +
                'extern void resize_program_stopping(struct process *) __attribute__((weak));\n' +
                # fx-sessionr3: proc_stop's thread loop is stop_threads, shared
                # with proc_stop_reinterrupt (a session end's kill step).
                functions('src/kernel/proc/process.c', ('proc_interrupt', 'stop_threads', 'proc_stop')))
            (temp / 'native_poll_fd.inc').write_text(functions(
                # fx-u13integ2: the literal common close helper is now UDP-aware.
                'src/kernel/proc/fdtable.c', ('file_fd_slot', 'file_fd_object', 'file_close_wait', 'file_close')))
            lwip = runpy.run_path(str(ROOT / 'src/kernel/net/lwip/build.py'))
            poll_includes = lwip['includes'](lwip['source']())
            # f6-21: the jitter collector's turn policy, verbatim from entropy.c.
            entropy = (ROOT / 'src/kernel/core/entropy.c').read_text()
            (temp / 'entropy_turns.inc').write_text(
                entropy[entropy.index('/* f6-21 turns: begin'):entropy.index('static struct entropy_turns turns;')])
            # fx-22: the switch policy (transaction boost, parked-VM wait),
            # verbatim from dosvm_fullscreen.c, for the return replay.
            fullscreen = (ROOT / 'src/kernel/vm/dosvm_fullscreen.c').read_text()
            policy = fullscreen[fullscreen.index('/* fx-22 policy: begin'):fullscreen.index('/* fx-22 policy: end */')]
            (temp / 'fullscreen_return_policy.inc').write_text(policy + functions(
                'src/kernel/vm/dosvm_fullscreen.c', ('park_released', 'dosvm_fullscreen_checkpoint')))
            for unit, extra in (
                ('kernel_latency_test.c', []),
                ('jitter_collector_latency_test.c', []),
                ('scheduler_irqoff_test.c', []),
                ('dos_foreground_share_test.c', []),
                ('general_speed_stats_test.c', []),
                ('general_speed_irqoff_test.c', []),
                ('acc_serialcap_test.c', []),
                ('scheduler_priorities_test.c', []),
                ('fs/cached_read_latency_test.c', []),
                ('control_display_wait_test.c', ['apps/control/display.c']),
                ('channel_donation_test.c', ['apps/control/display.c']),
                ('timer_audio_load_test.c', []),
                ('fs/wait_latency_test.c', []),
                ('fs/publish_fifo_test.c', []),
                # f1-98: desktop minimum share and reservation-holder boost
                # on the T23 b453bc92 replay model (negative controls inside).
                ('t23_desktop_share_test.c', []),
                # f1-101: audio producer boost on the T23 a4d9454e replay
                # (trial windows, 50 % interactive load, budget bound, unit
                # checks; zero refill overruns in every scenario).
                ('t23_audio_producer_test.c', []),
                # fx-9: the DOS VM clock beside the device class on the T23
                # 423b803a replay (f0-46 transport as the negative control).
                ('t23_vm_clock_test.c', []),
                ('vga_transport_latency_test.c', ['src/kernel/vm/vga_hardware.c']),
                # fx-22: the full-screen return beside the desktop on the T23
                # e831e685 replay (pre-fx-22 policy as the negative control).
                ('t23_fullscreen_return_test.c', ['src/kernel/vm/vga_hardware.c']),
                # fx-q3audio: the Quake III lease return (SavageLeaveVT GE
                # reset waits) beside the audio refill on the T23 2026-11-18
                # replay (the fx-q3front delay loop as the negative control).
                ('t23_q3audio_return_test.c', []),
                ('kstall_test.c', []),
            ):
                if (unit == 'kstall_test.c') != only_graphics:
                    continue
                binary = temp / Path(unit).stem
                compile_unit = ['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                                '-ffunction-sections', '-fdata-sections', '-Wl,--gc-sections',
                                '-fsanitize=address,undefined', '-I', str(ROOT / 'src/kernel/include'),
                                *(['-fsanitize-coverage=trace-pc-guard'] if unit == 'dos_foreground_share_test.c' else []),
                                '-I', str(temp),
                                *(poll_includes if unit in ('control_display_wait_test.c', 'channel_donation_test.c') else []),
                                # The kernel lwIP include path also has a
                                # poll.h. Force the public client type for
                                # the separately compiled Control Panel TU.
                                *(['-include', str(ROOT / 'sdk/sysroot-overlay/include/poll.h')]
                                  if unit in ('control_display_wait_test.c', 'channel_donation_test.c') else []),
                                *(['-idirafter', str(ROOT / 'sdk/sysroot-overlay/include')] if unit in ('control_display_wait_test.c', 'channel_donation_test.c') else []),
                                str(ROOT / 'tests/host' / unit),
                                *([str(ROOT/'src/kernel/drivers/video/s3savage/ddx.c'),
                                   str(ROOT/'src/kernel/drivers/video/xddx/services.c'),
                                   str(ROOT/'src/kernel/drivers/video/xddx/vga_mode.c')] if unit=='kstall_test.c' else []),
                                *(str(ROOT / path) for path in extra),
                                str(ROOT / 'src/kernel/lib/fmt.c'), '-o', str(binary)]
                subprocess.run(compile_unit, check=True)
                subprocess.run([str(binary)], check=True, env={**os.environ, 'ASAN_OPTIONS': 'detect_leaks=0'})
                if unit == 'fs/cached_read_latency_test.c':
                    policy = temp / 'fs_service_policy.inc'
                    fixed = policy.read_text()
                    guard = ('    if (g_current && g_current->fs_bookkeeping_holds &&\n'
                             '        fs_now_ms()-g_current->fs_bookkeeping_since<2) return;\n')
                    self.assertEqual(fixed.count(guard), 1)
                    try:
                        policy.write_text(fixed.replace(guard, ''))
                        subprocess.run(compile_unit, check=True)
                        old = subprocess.run([str(binary)], capture_output=True, text=True,
                                             env={**os.environ, 'ASAN_OPTIONS': 'detect_leaks=0'})
                        self.assertNotEqual(old.returncode, 0)
                        self.assertIn('g_current==&normal && !switches_in_copy', old.stderr)
                        print('PASS fx-t23lease negative control: original fs_service hands off a locked cached read')
                    finally:
                        policy.write_text(fixed)

            if only_graphics:
                return
            binary = temp / 't23_audio_replay_test'
            subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                            '-ffunction-sections', '-fdata-sections', '-Wl,--gc-sections',
                            '-fsanitize=address,undefined', '-DFS_HOST', '-D_POSIX_C_SOURCE=200809L',
                            '-pthread', '-I', str(ROOT / 'src/kernel/include'),
                            '-I', str(temp), str(ROOT / 'tests/host/t23_audio_replay_test.c'),
                            str(ROOT / 'src/kernel/fs/fs_port.c'), str(ROOT / 'src/kernel/fs/blkreq.c'),
                            *(str(ROOT / 'src/kernel/fs' / unit) for unit in
                              ('vfs.c', 'fat.c', 'cache.c', 'path.c', 'fs_ro.c')),
                            str(ROOT / 'src/kernel/lib/fmt.c'), '-o', str(binary)], check=True)
            subprocess.run([str(binary)], check=True, env={**os.environ, 'ASAN_OPTIONS': 'detect_leaks=0'})
            for policy in ('--vfs', '--old-vfs'):
                subprocess.run([str(binary), policy], check=True,
                               env={**os.environ, 'ASAN_OPTIONS': 'detect_leaks=0'})
            # F1-87 amendment 4 / f1-90: the trial's measured device work.
            # The trial image's aggregate device budget must reproduce the
            # overruns with either VFS policy (negative controls); the f1-90
            # attributed budget must give zero audio-refill device overruns
            # with either. C is fatal with CIUKI_F187_REQUIRE_C=1.
            strict = ['--require-c'] if os.environ.get('CIUKI_F187_REQUIRE_C') == '1' else []
            for policy in (['--old-vfs', '--old-device-budget'], ['--vfs', '--old-device-budget'],
                           ['--old-vfs'], ['--vfs', *strict]):
                subprocess.run([str(binary), *policy, '--trial-device-work'], check=True,
                               env={**os.environ, 'ASAN_OPTIONS': 'detect_leaks=0'})
            # f2-96: 2.1 ms SMI blackouts (the T23 EC transaction's SMIs) at
            # 1 Hz, in the refill's own service (worst case) and anywhere; the
            # default 2 s EC poll's pair anywhere and in the device worker;
            # ecpoll=1's pair in the device worker. No transport gap, no
            # refill own-budget overrun, no service deadline miss. The pair
            # inside the refill is a reported stress case; without the
            # firmware proof the pre-f2-96 charge reproduces the T23 5a10eef4
            # audio_refill_overrun records (negative control).
            for smi in ('1000:1:refill', '1000:1:any', '2000:2:any', '2000:2:device', '1000:2:device',
                        '2000:2:refill', '1000:1:refill:unproven'):
                result = subprocess.run([str(binary), '--smi=' + smi], text=True, capture_output=True,
                                        env={**os.environ, 'ASAN_OPTIONS': 'detect_leaks=0'})
                print(''.join(line + '\n' for line in result.stdout.splitlines() if 'F2-96' in line), end='')
                self.assertEqual(result.returncode, 0, result.stdout[-2000:] + result.stderr[-2000:])

            if os.environ.get('CIUKI_SCHED_BENCH') == '1':
                binary = temp / 'scheduler_benchmark'
                subprocess.run(['clang', '-std=c17', '-O2', '-Wall', '-Wextra', '-Werror',
                                '-ffunction-sections', '-fdata-sections', '-Wl,--gc-sections',
                                '-I', str(ROOT / 'src/kernel/include'), '-I', str(temp),
                                str(ROOT / 'tests/host/scheduler_priorities_test.c'),
                                str(ROOT / 'src/kernel/lib/fmt.c'), '-o', str(binary)], check=True)
                for _ in range(5):
                    subprocess.run([str(binary), '--benchmark'], check=True)

    def test_console_rows(self):
        out = ROOT / 'build/host'
        out.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='console-latency-', dir=out) as directory:
            binary = Path(directory) / 'console'
            font = Path(directory) / 'font.o'
            subprocess.run(['nasm', '-f', 'elf64', str(ROOT / 'src/kernel/arch/font.asm'), '-o', str(font)],
                           cwd=ROOT, check=True)
            subprocess.run(['clang', '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                            '-fsanitize=address,undefined', '-DCONSOLE_REAL_FONTS', '-Wl,-z,noexecstack',
                            '-I', str(ROOT / 'src/kernel/include'),
                            str(ROOT / 'tests/host/console_latency_test.c'), str(font), '-o', str(binary)], check=True)
            subprocess.run([str(binary)], check=True, env={**os.environ, 'ASAN_OPTIONS': 'detect_leaks=0'})
