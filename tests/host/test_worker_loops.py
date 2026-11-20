"""fx-sessionr2: kernel worker loops never pass without a scheduling point.

The kernel is not preemptible (arch/trap.c reschedules only on the way back
to user mode) and kwait_wait_until returns without schedule() while its
predicate holds. fx-shutdownfix found PID 1 re-running its pass for ever;
the class audit (build/codex/sessionr2-report.md) found four more loops.
The pager and vm-cdaudio predicates are exercised by pager_test.c and
vm/cdaudio_test.c; these two loops run only in the kernel (FS_HOST and
LWIP_HOST build them out), so their scheduling points are pinned here."""
from pathlib import Path
import re
import unittest

ROOT = Path(__file__).resolve().parents[2]


def body(path, signature):
    text = (ROOT / path).read_text()
    start = text.index(signature)
    depth, i = 0, text.index('{', start)
    for j in range(i, len(text)):
        depth += {'{': 1, '}': -1}.get(text[j], 0)
        if depth == 0:
            return text[i:j + 1]
    raise AssertionError('unterminated ' + signature)


class WorkerLoopTests(unittest.TestCase):
    def test_storage_writer_sleeps_on_busy_writeback(self):
        b = body('src/kernel/fs/mount.c', 'static void storage_timer(void *arg)')
        self.assertRegex(b, r'storage_writeback\(s,fs_now_ms\(\)\)==-FS_EBUSY[^;]*\)\s*task_sleep_ms\(1\);')

    def test_ipx_port_busy_sleeps(self):
        b = body('src/kernel/net/lwip/sockets.c', 'static int attempt_ipx(struct request *r)')
        self.assertIn('cu_sleep(1);', b)
        self.assertNotIn('cu_yield', b)
        text = (ROOT / 'src/kernel/net/lwip/sockets.c').read_text()
        self.assertEqual(len(re.findall(r'IPX_PORT_BUSY\) \{[^}]*cu_yield', text)), 0)

    def test_pager_workers_block_without_progress(self):
        b = body('src/kernel/core/pager.c', 'static void manager_worker(void *arg)')
        self.assertIn('if (!pager_manager_step(now_ms())) task_sleep_ms(10);', b)
        b = body('src/kernel/core/pager.c', 'static void pageout_worker(void *arg)')
        self.assertIn('task_sleep_ms(1)', b)

    def test_pid1_step_ends_at_a_scheduling_point(self):
        b = body('src/kernel/proc/process.c', 'void supervisor_step(void)')
        self.assertIn('task_sleep_ms(1);', b)
        self.assertGreaterEqual(b.count('schedule();'), 2)


if __name__ == '__main__':
    unittest.main()
