/* SPDX-License-Identifier: GPL-2.0-only
 * fx-gpuplat round 2, host tests only: runs the vendored Linux v6.1.100
 * test suites against the host build of the shared DRM layer, each case
 * as one layer operation (linuxdrm_call):
 * - KUnit: drivers/gpu/drm/tests/drm_mm_test.c (kunit/test.h subset);
 * - lib/test_xarray.c (module_init xarray_checks: every XA_BUG_ON counted);
 * - drivers/dma-buf selftests (selftest.c: sanitycheck, dma_fence,
 *   dma_fence_chain, dma_fence_unwrap, dma_resv), with the selftests'
 *   own st_filter excluding the subtests that race kernel threads.
 * Results are printed in KTAP-like lines and returned to the host main. */
#include <ciuki_linuxdrm.h>
#include <kunit/test.h>
#include "linuxdrm.h"

extern struct kunit_suite *const ciuki_kunit_suite_drm_mm_test;
int ldrm_init_test_xarray(void);
int ldrm_init_selftest(void);
void ciuki_selftest_filter(char *);

/* lib/bitmap.c bitmap_print_to_pagebuf, used only by prime_numbers.c's
 * debug dump: the list form ("0-3,5"), the hexadecimal form otherwise. */
int bitmap_print_to_pagebuf(bool list, char *buf, const unsigned long *maskp, int nmaskbits)
{
    int len = 0;
    for (int i = 0; i < nmaskbits && len < 4000; i++)
        if (test_bit(i, maskp)) len += scnprintf(buf + len, 4096 - len, list ? "%d," : "%x,", i);
    if (len) buf[len - 1] = '\n';
    return len;
}

/* ---- KUnit -------------------------------------------------------------- */
static void *kunit_abort[5];
static struct kunit *kunit_current;

static void __attribute__((noreturn)) kunit_abort_case(void)
{
    __builtin_longjmp(kunit_abort, 1);
}

void ciuki_kunit_fail(struct kunit *test, const char *file, int line, int abort, const char *fmt, ...)
{
    char msg[200];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof(msg), fmt, ap);
    va_end(ap);
    const char *base = file;
    for (const char *p = file; *p; p++) if (*p == '/') base = p + 1;
    printk("    # %s: FAIL %s:%d: %s\n", test->name, base, line, msg);
    test->status = 1;
    test->failures++;
    if (abort && test == kunit_current) kunit_abort_case();
}

struct case_run { struct kunit_suite *suite; struct kunit_case *c; struct kunit test; };

static int run_case(void *p)
{
    struct case_run *r = p;
    kunit_current = &r->test;
    if (!__builtin_setjmp(kunit_abort)) {
        if (r->suite->init && r->suite->init(&r->test)) {
            printk("    # %s: init failed\n", r->c->name);
            r->test.status = 1;
        } else {
            r->c->run_case(&r->test);
        }
    }
    kunit_current = NULL;
    if (r->suite->exit) r->suite->exit(&r->test);
    return 0;
}

int ciuki_run_kunit(unsigned *passed, unsigned *failed)
{
    struct kunit_suite *suite = ciuki_kunit_suite_drm_mm_test;
    unsigned n = 0;
    *passed = *failed = 0;
    for (struct kunit_case *c = suite->test_cases; c->run_case; c++) n++;
    printk("KTAP version 1\n");
    printk("# Subtest: %s\n", suite->name);
    printk("1..%u\n", n);
    unsigned i = 0;
    for (struct kunit_case *c = suite->test_cases; c->run_case; c++) {
        struct case_run r = { suite, c, { .name = c->name } };
        int e = linuxdrm_call(run_case, &r);
        i++;
        if (e || r.test.status) {
            printk("not ok %u %s (%d)\n", i, c->name, e);
            ++*failed;
        } else {
            printk("ok %u %s\n", i, c->name);
            ++*passed;
        }
    }
    return *failed ? -1 : 0;
}

/* ---- lib/test_xarray.c ---------------------------------------------------- */
static int xarray_entry(void *p) { (void)p; return ldrm_init_test_xarray(); }
int ciuki_run_xarray(void) { return linuxdrm_call(xarray_entry, NULL); }

/* ---- drivers/dma-buf selftests -------------------------------------------- */
static char dmabuf_filter[] =
    "!dma_fence/race_signal_callback,!dma_fence_chain/find_race,!dma_fence_chain/wait_forward,"
    "!dma_fence_chain/wait_backward,!dma_fence_chain/wait_random";
static unsigned kthreads_refused;

struct task_struct *ciuki_test_kthread_refused(const char *name)
{
    kthreads_refused++;
    printk("selftest: kernel thread '%s' not available (single-threaded layer): subtest not run\n", name);
    return ERR_PTR(-EINTR);
}

static int dmabuf_entry(void *p) { (void)p; return ldrm_init_selftest(); }
int ciuki_run_dmabuf(unsigned *refused)
{
    ciuki_selftest_filter(dmabuf_filter);
    int e = linuxdrm_call(dmabuf_entry, NULL);
    *refused = kthreads_refused;
    return e;
}
const char *ciuki_dmabuf_filter(void) { return dmabuf_filter; }

/* Round 12: queue identity, explicit deferral before entry, and nested
 * flushes. The prefix and nested item must execute exactly once. */
static unsigned work_runs[4], work_prefix, nested_runs;
static struct mutex work_mutex;
static struct work_struct builtin_work[4], blocked_work, nested_work, completion_work;
static bool work_completed;
static unsigned requeue_runs;
static struct work_struct requeue_work;
static void requeue_fn(struct work_struct *w)
{ if (++requeue_runs==1) queue_work(system_wq,w); }
static void builtin_fn(struct work_struct *w)
{ for (unsigned i=0;i<4;i++) if (w==&builtin_work[i]) work_runs[i]++; }
static void nested_fn(struct work_struct *w) { (void)w; nested_runs++; }
static void completion_fn(struct work_struct *w) { (void)w; work_completed=true; }
static void blocked_fn(struct work_struct *w)
{
    (void)w;
    work_prefix++;
    void *p=kmalloc(32,GFP_KERNEL);
    flush_work(&nested_work);
    mutex_lock(&work_mutex);
    mutex_unlock(&work_mutex);
    kfree(p);
}
static int workqueue_fn(void *arg)
{
    (void)arg;
    struct workqueue_struct *queues[]={system_wq,system_unbound_wq,system_long_wq,system_highpri_wq};
    for (unsigned i=0;i<4;i++) {
        for (unsigned j=0;j<i;j++) if (queues[i]==queues[j]) return -EINVAL;
        INIT_WORK(&builtin_work[i],builtin_fn);
        queue_work(queues[i],&builtin_work[i]);
    }
    flush_workqueue(system_highpri_wq);
    if (work_runs[0] || work_runs[1] || work_runs[2] || work_runs[3]!=1) return -EINVAL;
    for (unsigned i=0;i<3;i++) flush_workqueue(queues[i]);
    for (unsigned i=0;i<4;i++) if (work_runs[i]!=1) return -EINVAL;
    INIT_WORK(&requeue_work,requeue_fn);
    queue_work(system_wq,&requeue_work);
    flush_workqueue(system_wq);
    if (requeue_runs!=1 || !work_pending(&requeue_work)) return -EINVAL;
    flush_workqueue(system_wq);
    if (requeue_runs!=2 || work_pending(&requeue_work)) return -EINVAL;
    INIT_WORK(&blocked_work,blocked_fn);
    INIT_WORK(&nested_work,nested_fn);
    INIT_WORK(&completion_work,completion_fn);
    ldrm_work_after_locks(&blocked_work);
    mutex_init(&work_mutex);
    mutex_lock(&work_mutex);
    queue_work(system_wq,&blocked_work);
    queue_work(system_unbound_wq,&completion_work);
    queue_work(system_long_wq,&nested_work);
    /* Linux's sleeping worker could block on work_mutex; this single
     * executor defers the explicitly marked item before its prefix. */
    for (unsigned i=0;i<4 && !work_completed;i++) schedule();
    if (!work_completed || work_prefix) return -EINVAL;
    mutex_unlock(&work_mutex);
    flush_work(&blocked_work);
    if (work_prefix!=1 || nested_runs!=1) return -EINVAL;
    return 0;
}
int ciuki_workqueue_tests(void) { return linuxdrm_call(workqueue_fn,NULL); }
