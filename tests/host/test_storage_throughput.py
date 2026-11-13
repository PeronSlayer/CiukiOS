"""Replay the production storage task with a fake clock and storage sinks."""
import os
import re
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


class StorageTaskTests(unittest.TestCase):
    def test_log_and_writeback_run_in_storage_task(self):
        if not shutil.which('clang'):
            self.skipTest('clang unavailable')
        source = (ROOT / 'src/kernel/fs/mount.c').read_text()
        begin = source.index('static void storage_timer(void *arg)\n')
        end = source.index('\n/* f9-02: a published destination needs the writer', begin)
        # dec1/G29d: the start-log task follows the timer; it is not part of the slice.
        startup = source.find('\n/* G29d: program starts reach CIUKIST.LOG', begin)
        if 0 <= startup < end: end = startup
        # Compile the exact function. All substitutions are outside it at
        # the scheduler/clock/log/cache boundary; no modeled work loop.
        function = source[begin:end]
        prefix = r'''
#include <ciuki/storage.h>
#include <ciuki/bootlog.h>
#include <ciuki/blackbox.h>
#pragma weak blackbox_flush /* as in mount.c: absent on the host, so the timer skips it */
#include <ciuki/bootstat.h>
#pragma weak bootstat_service /* G14, as in mount.c: absent here */
#include <assert.h>
#include <setjmp.h>
static struct storage s;
static uint32_t last_log;
static unsigned steps, drains, writebacks, due_checks, boot_services;
static uint32_t clock_ms;
static bool written;
static jmp_buf exited;
static uint32_t fixture_now(void) { return clock_ms; }
#define fs_now_ms fixture_now
void cache_writer_wait(struct block_cache *cache, uint32_t ms) {
    const uint32_t times[]={10,100,1010,5000,5100};
    assert(cache==&s.cache && ms==10 && steps<5);
    clock_ms=times[steps++];
    if (steps==5) s.stopped=true;
}
static void task_exit(int status) { assert(status==0); longjmp(exited,1); }
bool bootlog_due(uint32_t now) {
    due_checks++;
    return !last_log || (uint32_t)(now-last_log)>=BOOTLOG_DRAIN_MS;
}
int bootlog_drain(void) {
    assert(!s.stopped);
    assert(clock_ms==10 || clock_ms==1010 || clock_ms==5000);
    drains++; last_log=clock_ms; clock_ms+=50; /* sleeping transfer, no shared work callback */
    return 0;
}
bool cache_writeback_due(const struct block_cache *c, uint32_t now) {
    assert(c==&s.cache);
    return !written && now>=5000;
}
void klog(const char *fmt, ...) { (void)fmt; } /* fx-23 writer_busy line */
unsigned storage_hold_watch(struct storage *arg, uint32_t now) { (void)arg; (void)now; return 0; } /* fx-23 */
unsigned storage_census_service(struct storage *arg, uint32_t now) { (void)arg; (void)now; return 0; } /* fx-17b */
void storage_boot_services_service(struct storage *arg) { assert(arg==&s); boot_services++; } /* fx-diskmgmt2: its own writer turn each pass */
/* T23 2ca3b0b6: the progress stamp cpustat reads (mount.c); each pass is
 * stamped at its start and at every stage, the task at start and exit. */
static unsigned progress_start, progress_stop, progress_idle, progress_bootlog;
void storage_writer_progress(struct storage *arg, const char *stage) {
    assert(arg==&s);
    progress_start+=!strcmp(stage,"start"); progress_stop+=!strcmp(stage,"stop");
    progress_idle+=!strcmp(stage,"idle"); progress_bootlog+=!strcmp(stage,"bootlog");
}
int storage_writeback(struct storage *arg, uint32_t now) {
    assert(arg==&s && !s.stopped);
    assert(now==60 || now==100 || now==1060 || now==5050);
    writebacks++;
    if (now>=5000) written=true;
    return 0;
}
'''
        suffix = r'''
int main(void) {
    if (!setjmp(exited)) storage_timer(&s);
    assert(steps==5 && due_checks==5 && boot_services==5 && drains==3 && writebacks==4 && written);
    assert(last_log==5000);
    assert(progress_start==1 && progress_idle==5 && progress_bootlog>=drains && progress_stop==1);
    return 0;
}
'''
        scratch = ROOT / 'build/host/storage-task'
        scratch.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(dir=scratch) as temp:
            temp = Path(temp)
            path = temp / 'storage-task.c'
            path.write_text(prefix + function + suffix)
            env = dict(os.environ, ASAN_OPTIONS='detect_leaks=0:halt_on_error=1',
                       UBSAN_OPTIONS='halt_on_error=1:print_stacktrace=1')
            subprocess.run(['clang', '-DFS_HOST', '-D_POSIX_C_SOURCE=200809L',
                            '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                            '-fsanitize=address,undefined', '-pthread',
                            '-I' + str(ROOT / 'src/kernel/include'), str(path),
                            '-o', str(temp / 'storage-task')], check=True, env=env)
            subprocess.run([str(temp / 'storage-task')], check=True, env=env)

    def test_private_read_watchdog(self):
        source = (ROOT / 'src/kernel/fs/mount.c').read_text()
        begin = source.index('static unsigned storage_read_stall_poll(')
        end = source.index('\nunsigned storage_stall_poll(', begin)
        outer_end = source.index('\n#endif\nint storage_writeback(', end)
        function = source[begin:end] + source[end:outer_end]
        prefix = r'''
#define CIUKI_CPU_H
#include <ciuki/storage.h>
#include <ciuki/task.h>
#include <ciuki/kernel.h>
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
static struct storage store;
struct storage system_storage;
static struct task reader,peer;
static struct task *writer_task;
static uint32_t writer_beat,writer_passes;
static const char *writer_stage="idle";
static struct vfs_read_watch rows[VFS_READ_WATCH_RECORDS];
volatile uint64_t g_ticks;
static unsigned snapshots,records,requests,irq_depth;
static unsigned due_checks;
static bool advance_clock,start_writer;
static int available;
static char last[256];
static uint32_t irq_save(void) { return irq_depth++; }
static void irq_restore(uint32_t flags) { assert(irq_depth==flags+1); irq_depth=flags; }
struct task *sched_tasks(void) { assert(irq_depth); return &reader; }
int vfs_read_watch_snapshot(struct vfs *v,uint32_t now,struct vfs_read_watch *out) {
    assert((v==&store.vfs || v==&system_storage.vfs) && now==g_ticks && !irq_depth); snapshots++;
    if (advance_clock) { g_ticks+=50; writer_beat=(uint32_t)g_ticks; }
    if (start_writer) writer_task=&peer;
    if (available>0) memcpy(out,rows,sizeof(rows));
    return available;
}
#pragma weak blackbox_flush_request
void blackbox_flush_request(void) { assert(!irq_depth); requests++; }
uint32_t fs_host_clock_ms(void) { return (uint32_t)g_ticks; }
bool storage_stall_due(uint32_t now,uint32_t beat,uint32_t *reported) {
    (void)reported; assert(now==g_ticks && beat==g_ticks); due_checks++; return false;
}
int storage_stall_describe(const struct storage *s,uint32_t now,const char *stage,uint32_t age,
                          unsigned passes,const char *wait,unsigned part,char *line,size_t size) {
    (void)s; (void)now; (void)stage; (void)age; (void)passes; (void)wait; (void)part; (void)line; (void)size;
    assert(0); return 0;
}
void klog_periodic(const char *fmt,...) {
    assert(!irq_depth); va_list args; va_start(args,fmt);
    int n=vsnprintf(last,sizeof(last),fmt,args); va_end(args);
    assert(n>0 && n<240); records++;
}
'''
        suffix = r'''
int main(void) {
    g_ticks=10000; available=-FS_EBUSY;
    assert(!storage_read_stall_poll(&store,g_ticks) && snapshots==1 && !records);
    available=0;
    assert(!storage_read_stall_poll(&store,g_ticks) && snapshots==2);
    reader.id=136; reader.state=T_READY; reader.ready_since=8000;
    strcpy(reader.name,"ciuki-shell");
    rows[0]=(struct vfs_read_watch){.owner={.task={.name="ciuki-shell",.id=136},
        .op="read",.site="ssh-log",.read_bytes=65536},.token=(uintptr_t)&reader,.ms=2000,.drive=2};
    available=1;
    assert(storage_read_stall_poll(&store,g_ticks)==1 && records==1 && requests==1);
    assert(strstr(last,"drive=C ms=2000 task=ciuki-shell#136") && strstr(last,"bytes=65536 state=ready ready_ms=2000 wait=none"));
    g_ticks=19999;
    assert(!storage_read_stall_poll(&store,g_ticks) && snapshots==3);
    g_ticks=20000; reader.state=T_BLOCKED; reader.depends_on=&peer; reader.depend_reason=FS_DEPEND_CACHE;
    peer.id=14; strcpy(peer.name,"storage-writer");
    assert(storage_read_stall_poll(&store,g_ticks)==1 && requests==2);
    assert(strstr(last,"state=blocked ready_ms=0 wait=cache:storage-writer#14"));
    g_ticks=30000; struct kwait lock={.owner=&peer}; reader.waiting_on=&lock;
    assert(storage_read_stall_poll(&store,g_ticks)==1 && strstr(last,"wait=lock:storage-writer#14"));
    /* The reader can finish and be reaped after the VFS snapshot. A token
     * no longer on the live list is never dereferenced. */
    rows[0].token=1; g_ticks=40000;
    assert(storage_read_stall_poll(&store,g_ticks)==1 && strstr(last,"state=gone ready_ms=0 wait=none"));
    rows[0].token=(uintptr_t)&reader; reader.generation=1; g_ticks=50000;
    assert(storage_read_stall_poll(&store,g_ticks)==1 && strstr(last,"state=gone ready_ms=0 wait=none"));
    /* Bounded output, including maximum-width identities and numbers. */
    memset(rows[0].owner.task.name,'n',15); rows[0].owner.task.id=UINT32_MAX;
    memset(rows[0].owner.op,'o',11); memset(rows[0].owner.site,'s',11);
    rows[0].owner.read_bytes=rows[0].ms=UINT32_MAX; rows[1]=rows[0]; available=2;
    g_ticks=60000;
    assert(storage_read_stall_poll(&store,g_ticks)==2 && records==7 && requests==6 && !irq_depth);
    /* A try-lock release can schedule the writer. Sample its pointer and
     * clock AFTER that turn, avoiding both a stale pointer and wrapped age. */
    g_ticks=100000; available=0; advance_clock=true; writer_task=&peer; system_storage.ready=true;
    assert(!storage_stall_poll((uint32_t)g_ticks) && due_checks==1);
    writer_task=0; start_writer=true;
    assert(!storage_stall_poll((uint32_t)g_ticks) && due_checks==2);
    puts("PASS fx-q1freeze live-read watchdog: nonblocking snapshot, healthy writer independent, 2 records/10 s, ready/lock/cache/gone evidence, bounded records");
    fflush(stdout);
    return 0;
}
'''
        base = ROOT / 'build/host/storage-task'
        base.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(dir=base) as scratch:
            scratch = Path(scratch)
            path = scratch / 'read-watch.c'
            path.write_text(prefix + function + suffix)
            binary = scratch / 'read-watch'
            command = ['clang', '-DFS_HOST', '-D_POSIX_C_SOURCE=200809L',
                       '-std=c17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                       '-fno-sanitize-recover=all', '-pthread',
                       '-I' + str(ROOT / 'src/kernel/include'), str(path),
                       str(ROOT / 'src/kernel/lib/fmt.c'), '-o', str(binary)]
            for sanitizer in ('undefined', 'address,undefined'):
                subprocess.run([*command, '-fsanitize=' + sanitizer], check=True)
                result = subprocess.run([str(binary)], capture_output=True, text=True)
                if ('LeakSanitizer has encountered a fatal error' in result.stderr and
                        'PASS fx-q1freeze live-read watchdog:' in result.stdout and
                        not any(marker in result.stderr for marker in
                                ('ERROR: AddressSanitizer', 'runtime error:', 'Assertion'))):
                    self.skipTest('UBSan watchdog passed; LSan unavailable under sandbox ptrace, leak detection remains enabled')
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                print(result.stdout.strip())

    def test_stall_poll_never_waits_for_storage(self):
        # T23 2ca3b0b6 review P1: the cpustat stall poll observes a stuck
        # storage writer or executor; nothing it calls may wait for either.
        source = (ROOT / 'src/kernel/fs/mount.c').read_text()
        begin = source.index('unsigned storage_stall_poll(uint32_t now)\n')
        end = source.index('\n}\n', begin)
        body = source[begin:end]
        for forbidden in ('blackbox_checkpoint', 'blackbox_flush(', 'klog(', 'vfs_', 'fs_lock_take',
                          'fs_event_wait', 'kwait_wait', 'task_sleep', 'blk_', 'cache_', 'storage_writeback'):
            self.assertNotIn(forbidden, body, forbidden)
        self.assertIn('klog_periodic(', body)
        self.assertIn('blackbox_flush_request()', body)
        begin = source.index('static unsigned storage_read_stall_poll(')
        body = source[begin:source.index('\nunsigned storage_stall_poll(', begin)]
        for forbidden in ('blackbox_checkpoint', 'blackbox_flush(', 'klog(', 'fs_lock_take',
                          'fs_event_wait', 'kwait_wait', 'task_sleep', 'blk_', 'cache_', 'storage_writeback'):
            self.assertNotIn(forbidden, body, forbidden)
        self.assertIn('vfs_read_watch_snapshot(', body)
        # The request is a counter and a wake (blackbox.c, kernel build).
        blackbox = (ROOT / 'src/kernel/core/blackbox.c').read_text()
        kernel = blackbox[blackbox.index('#else\nstatic struct task *flusher;'):]
        request = kernel[kernel.index('void blackbox_flush_request(void) {'):]
        request = request[:request.index('\n}\n')]
        for forbidden in ('checkpoint', 'flush_records', 'kwait_wait', 'task_sleep', 'fs_lock'):
            self.assertNotIn(forbidden, request, forbidden)
        self.assertIn('kwait_wake_all(&flusher_wait)', request)
        # Its records are protected boot-log lines, never budgeted statistics.
        bootlog = (ROOT / 'src/kernel/core/bootlog.c').read_text()
        table = bootlog[bootlog.index('statistic_periodic[]={'):]
        prefixes = re.findall(r'"([^"]+)"', table[:table.index('};')])
        for record in ('[storage] writer_stall ', '[storage] lock_wait ', '[storage] read_stall '):
            self.assertFalse(any(record.startswith(prefix) for prefix in prefixes), record)


if __name__ == '__main__':
    unittest.main()
