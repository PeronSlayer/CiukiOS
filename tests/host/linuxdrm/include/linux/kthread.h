/* SPDX-License-Identifier: GPL-2.0-only
 * fx-gpuplat round 2, host tests only: the shared DRM layer runs one
 * operation at a time on one thread (include/ciuki_linuxdrm.h), so the
 * vendored dma-buf selftests that race kernel threads against each other
 * (st-dma-fence.c race_signal_callback; st-dma-fence-chain.c find_race,
 * wait_forward, wait_backward, wait_random) are excluded by the
 * selftests' own st_filter (linuxdrm_runner.c) and reported as not run.
 * kthread_run refuses (-EINTR: "not run" in selftest.c __subtests) with a
 * record, should any other caller appear. */
#ifndef CIUKI_LINUXDRM_TEST_KTHREAD_H
#define CIUKI_LINUXDRM_TEST_KTHREAD_H
#include <ciuki_linuxdrm.h>
struct task_struct *ciuki_test_kthread_refused(const char *name);
#define kthread_run(fn, data, namefmt, ...) ((void)(fn), (void)(data), ciuki_test_kthread_refused(namefmt))
#define kthread_create(fn, data, namefmt, ...) kthread_run(fn, data, namefmt)
#define kthread_should_stop() true
#define kthread_stop(t) ((void)(t), 0)
#define yield_to(t, preempt) ((void)(t), (void)(preempt), 0)
struct kthread_worker;
#endif
