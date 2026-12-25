/* Production admission orchestration on a controllable module boundary.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <errno.h>
#include <string.h>
#include <stdio.h>
#include <ciuki/kernel.h>
#include <ciuki/task.h>
#include "../../src/kernel/drivers/video/intel2d/i915/i915_port.h"
static struct {
    struct i915_port *port;
    void *service;
    uint32_t generation,qualified_generation,attempted_generation;
    int probe_error;
    bool probing,lost,probed,qualified,persistent;
} platform;
static struct task *probe_task, task;
static uint32_t queued_generation, current_generation=1;
static bool probe_finished, pin, memory_failure;
static unsigned loads,unloads,selftests,pins,unpins,starts,reaps,records;
static int load_error,selftest_error,stop_error,pin_error;
static unsigned persistent_probes, reservations;
static int persistent_error;
static void (*queued_fn)(void *);
static void *queued_arg;
void klog(const char *fmt,...) { (void)fmt;records++; }
static bool qualified(void *device,uint32_t generation)
{ (void)device;return platform.qualified && !platform.lost && platform.qualified_generation==generation; }
bool fbdev_render3d_mode_refused(uint32_t generation) { return generation!=current_generation; }
int fbdev_render3d_prepare(uint32_t generation)
{
    if (pin_error) return pin_error;
    if (generation!=current_generation) return -ENODEV;
    assert(!pin);pin=true;pins++;return 0;
}
void fbdev_render3d_prepared(void) { assert(pin);pin=false;unpins++; }
uint32_t pmm_total_usable(void) { return 32768; }
static int module_load(void)
{ assert(pin);loads++;if (!load_error) platform.port=(void *)&platform;return load_error; }
static int module_unload(void)
{ assert(pin);unloads++;if (!stop_error) platform.port=NULL;return stop_error; }
static void lose(const char *why) { (void)why;platform.lost=true;platform.qualified=false; }
int i915_port_selftest(struct i915_port *p,uint32_t pid,uint32_t color)
{ (void)p;(void)pid;(void)color;assert(pin);selftests++;return selftest_error; }
void i915_port_stats(const struct i915_port *p,struct i915_port_stats *out)
{ (void)p;memset(out,0,sizeof(*out)); }
struct task *task_create_kernel(const char *name,void (*fn)(void *),void *arg,enum task_prio prio)
{
    assert(!strcmp(name,"i915-probe") && prio==P_IDLE);
    if (memory_failure) return NULL;
    queued_fn=fn;queued_arg=arg;task.state=T_READY;return &task;
}
void task_start(struct task *t) { assert(t==&task);starts++; }
void task_reap(struct task *t) { assert(t==&task && t->state==T_ZOMBIE);reaps++; }
static int kms_probe_locked(void *arg)
{ (void)arg; assert(platform.persistent && platform.port && !pin); persistent_probes++; return persistent_error; }
int w32_render3d_locked(int (*fn)(void *),void *arg) { reservations++; return fn(arg); }
/* fx-intelops rounds 10-11: the stopped X server's front view that a desktop
 * frame or the unbind releases (i915_uxa.inc; no X server in this fixture). */
static struct { const void *view; void *server; } uxa;
static unsigned view_releases;
static void uxa_view_release(void) { view_releases++; uxa.view=NULL; }
int w32_render3d_try_locked(int (*fn)(void *),void *arg) { return fn(arg); }
int intel_i915_probe(uint32_t);
int intel_i915_unbind_ready(void);
#include "i915_prepare.inc"
#include "i915_admission.inc"
static void run_worker(void) { assert(queued_fn);queued_fn(queued_arg);task.state=T_ZOMBIE; }
int main(void)
{
    assert(admission_pending(1) && !loads && !records); /* QUERY is read-only */
    intel_i915_desktop_presented(1);
    assert(starts==1 && !loads && admission_pending(1));
    run_worker();
    assert(qualified(NULL,1) && loads==1 && selftests==1 && unloads==1 && pins==unpins);
    intel_i915_desktop_presented(1);
    assert(reaps==1 && !probe_task && !prepare(1) && loads==1);
    platform.qualified=false; /* a live quarantine withdrew earlier admission */
    assert(prepare(1)==-ENODEV && !admission_pending(1) && loads==1);
    /* Busy presenter is transient, so a later OPEN still attempts bring-up. */
    current_generation=2;platform.probing=true;
    assert(prepare(2)==-EBUSY && loads==1);
    platform.probing=false;pin_error=-EBUSY;
    assert(prepare(2)==-EBUSY && admission_pending(2) && loads==1);
    pin_error=0;memory_failure=true;
    intel_i915_desktop_presented(2);
    assert(!probe_task && !prepare(2) && qualified(NULL,2));
    /* Functional refusal: recorded once, never admitted by retrying a QUERY/OPEN. */
    current_generation=3;load_error=-ENODEV;
    assert(prepare(3)==-ENODEV && !admission_pending(3) && !qualified(NULL,3));
    unsigned attempted=loads;
    assert(prepare(3)==-ENODEV && loads==attempted);
    /* KMS has already bound the module: no second load/unload or transient
     * presenter pin. DOS/DDX contention remains retryable. */
    current_generation=4; platform.persistent=true; platform.port=(void *)&platform;
    unsigned before_loads=loads,before_unloads=unloads,before_pins=pins;
    persistent_error=-EBUSY;
    assert(prepare(4)==-EBUSY && admission_pending(4) && !platform.probing);
    persistent_error=0;
    assert(!prepare(4) && qualified(NULL,4) && persistent_probes==2 && reservations==2);
    assert(loads==before_loads && unloads==before_unloads && pins==before_pins && pins==unpins);
    assert(!prepare(4) && persistent_probes==2);
    platform.persistent=false; platform.port=NULL;
    /* A live hang and an unproved stop retain the writer for this boot. */
    load_error=0;selftest_error=-ETIMEDOUT;stop_error=-EBUSY;current_generation=5;
    assert(prepare(5)==-ETIMEDOUT && platform.lost && platform.port && pins==unpins);
    attempted=loads;current_generation=6;
    assert(prepare(6)==-ENODEV && !admission_pending(6) && loads==attempted);
    /* Round 11 (review r4 finding 3): no desktop frame follows an unbind.
     * unbind_ready refuses while the probe worker runs module code, then
     * reaps its zombie itself; with no X view left it answers 0. */
    platform.lost=false;platform.port=NULL;selftest_error=0;stop_error=0;memory_failure=false;current_generation=7;
    assert(admission_pending(7));
    intel_i915_desktop_presented(7);
    unsigned reaped=reaps;
    assert(probe_task && intel_i915_unbind_ready()==-EBUSY && reaps==reaped);
    run_worker();
    assert(!intel_i915_unbind_ready() && reaps==reaped+1 && !probe_task && !view_releases);
    assert(!intel_i915_unbind_ready() && reaps==reaped+1);
    puts("PASS Intel admission: ordinary idle worker/first OPEN, read-only QUERY, generation pins, refusal caching, live hang retained, "
         "unbind waits for the probe worker and reaps it");
    return 0;
}
