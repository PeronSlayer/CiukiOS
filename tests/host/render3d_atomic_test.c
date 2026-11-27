/* fx-hlpanic: the production metadata QUERY paths of core/render3d_transport.c
 * and the production native hook (drivers/video/render3d_native.c) against
 * the production sync.c checks (render3d_atomic_sync.c).
 *
 * The bound owner's admission answer (render3d_backend.admission_pending)
 * ends, in both owners, in fbdev_render3d_mode_refused, which takes the fbdev
 * presenter kmutex (savage3d_owner_admission_pending and
 * uc3d_owner_admission_pending: "return !(fbdev_render3d_mode_refused &&
 * fbdev_render3d_mode_refused(generation))"; drivers/fbdev.c:
 * "kmutex_lock(&presenter); ... presenter_unlock();"). owner_pending below
 * is that tail with the real kmutex. On 710c8242e (upd12r) the transport
 * asked it inside irq_save sections (the cached QUERY's snapshot verdict, the
 * worker's QUERY completion, the end of the worker's poll): this binary then
 * stops with the trial machine's panic (T23 boot 73, Half-Life's
 * wglCreateContext right after its mode change), "sync: blocking operation
 * outside thread context". Scenarios: cached, completion, poll (argv[1]);
 * none runs them all.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ciuki/kernel.h>
#include <ciuki/desktop.h>
#include <ciuki/display.h>
#include <ciuki/display_driver.h>
#include <ciuki/w32_core.h>
#define CIUKI_CPU_H
uint32_t host_eflags = 0x200;   /* IF; shared with render3d_atomic_sync.c */
static uint32_t irq_save(void) { uint32_t f = host_eflags; host_eflags = 0; return f; }
static void irq_restore(uint32_t f) { host_eflags = f; }
#ifdef CIUKI_RENDER3D_CORE_SOURCE
#include CIUKI_RENDER3D_CORE_SOURCE
#else
#include "../../src/kernel/core/render3d_transport.c"
#endif
#include "../../src/kernel/drivers/video/render3d_native.c"

static struct task caller_task = { .id = 147, .generation = 1, .state = T_RUNNING, .name = "hl.exe" };
static struct task worker_task = { .id = 38, .generation = 1, .state = T_BLOCKED, .name = "display-worker" };
struct task *g_current = &caller_task;
static struct process process = { .pid = 56, .state = PROC_LIVE };
static struct proc_thread thread = { .process = &process };
static struct fb_device device = { .present = true, .generation = 44412 };
static unsigned char user_memory[sizeof(struct ciuki_r3d_caps)];

/* ---- the bound owner (render3d_native.c reads it through the driver) ---- */
static struct kmutex presenter;          /* drivers/fbdev.c's presenter */
static bool owner_busy;                  /* probing, own revalidation or 2D activation */
static bool busy_at_attach;              /* a 2D activation starts during the poll */
static unsigned owner_calls, owner_atomic, presenter_locks;
/* drivers/fbdev.c: the refused verdict is read under the presenter. */
bool fbdev_render3d_mode_refused(uint32_t generation)
{
    kmutex_lock(&presenter);
    presenter_locks++;
    bool refused = false;   /* a 2D activation in progress refuses nothing */
    (void)generation;
    kmutex_unlock(&presenter);
    return refused;
}
/* The owners' tail (savage3d_owner_admission_pending). */
static bool owner_pending(uint32_t generation)
{
    owner_calls++;
    if (!(host_eflags & 0x200)) owner_atomic++;
    if (!owner_busy || generation != device.generation) return false;
    return !fbdev_render3d_mode_refused(generation);
}
static int owner_prepare(uint32_t generation) { (void)generation; return -ENODEV; }
static int owner_attach(struct render3d_service *s, const struct render3d_host *h, uint32_t generation)
{
    (void)s; (void)h; (void)generation;
    if (busy_at_attach) { busy_at_attach = false; owner_busy = true; }
    return -ENODEV;   /* no hardware admitted: the software service answers */
}
static const struct render3d_backend owner_backend = {
    .prepare = owner_prepare, .attach = owner_attach, .admission_pending = owner_pending,
};
static const struct render3d_backend *owner_backend_get(void) { return &owner_backend; }
static const struct render3d_family family = { .status = R3D_UNQUALIFIED, .backend = owner_backend_get };
static const struct display_driver driver = { .render3d = &family };
const struct display_driver *display_driver_bound(void) { return &driver; }

/* ---- the display worker, run synchronously in its own task ---- */
static unsigned polls;
static void worker_poll(void)
{
    struct task *caller = g_current;
    g_current = &worker_task; worker_task.state = T_RUNNING;
    polls++;
    w32_render3d_poll();
    worker_task.state = T_BLOCKED; g_current = caller;
}
int display_worker_start(void) { return 0; }
void display_worker_wake(void) { worker_poll(); }
struct task *display_worker_task(void) { return &worker_task; }

/* ---- host boundaries the transport needs ---- */
void *desktop_buffer_alloc(uint32_t n, enum mm_owner owner) { (void)owner; return calloc(1, (n + PAGE_SIZE - 1) & ~(PAGE_SIZE - 1)); }
void desktop_buffer_free(void *p, uint32_t n, enum mm_owner owner) { (void)n; (void)owner; free(p); }
struct process *proc_find(uint32_t pid) { return pid == process.pid ? &process : 0; }
const struct fb_device *fbdev_get(void) { return &device; }
int ua_read(const struct uaddr *u, void *out, uint32_t address, uint32_t n)
{
    (void)u;
    if (address != 1 || n > sizeof(user_memory)) return -EFAULT;
    memcpy(out, user_memory, n); return 0;
}
int ua_write(const struct uaddr *u, uint32_t address, const void *data, uint32_t n)
{
    (void)u;
    if (address != 1 || n > sizeof(user_memory)) return -EFAULT;
    memcpy(user_memory, data, n); return 0;
}
void task_sleep_ms(uint32_t ms) { (void)ms; fprintf(stderr, "unexpected sleep\n"); exit(5); }
int display_present_render3d(void *x, uint32_t p, const struct ciuki_w32_render3d_args *a, const void *v, uint32_t b)
{ (void)x; (void)p; (void)a; (void)v; (void)b; return -EOPNOTSUPP; }
int display_drawable_present(void *x, uint32_t p, struct ciuki_w32_render3d_args *a)
{ (void)x; (void)p; (void)a; return -EOPNOTSUPP; }

/* opengl32's metadata QUERY at wglCreateContext (gdi32 render3d.c). */
static struct ciuki_w32_render3d_args query(void)
{
    return (struct ciuki_w32_render3d_args){ .action = CIUKI_R3D_QUERY, .address = 1,
        .bytes = sizeof(struct ciuki_r3d_caps), .kind = CIUKI_R3D_D16, .format = CIUKI_R3D_ARGB8888,
        .width = 640, .height = 480 };
}
static struct ciuki_w32_render3d_args ask(void)
{
    struct ciuki_w32_render3d_args a = query();
    memset(user_memory, 0xa5, sizeof(user_memory));
    w32_render3d_call(&thread, &a);
    assert(host_eflags & 0x200);
    return a;
}
static bool answered_unqualified(const struct ciuki_w32_render3d_args *a)
{
    struct ciuki_r3d_caps c;
    memcpy(&c, user_memory, sizeof(c));
    return !a->error && a->result && c.version && !c.features && c.generation == device.generation;
}
static bool answered_busy(const struct ciuki_w32_render3d_args *a)
{
    return a->error == EBUSY && !a->result && user_memory[0] == 0xa5;
}
static void settled(void)
{
    /* The admission ends; the worker's next poll publishes its answer. */
    owner_busy = false;
    worker_poll();
    struct ciuki_w32_render3d_args a = ask();
    assert(answered_unqualified(&a));
    assert(!presenter.owner && !owner_atomic && caller_task.state == T_RUNNING);
}

/* The worker's QUERY completion (the trial's first query of the new mode:
 * no snapshot of this generation yet, the job runs on the worker). */
static void completion(void)
{
    device.generation++;
    owner_busy = true;
    unsigned locks = presenter_locks;
    struct ciuki_w32_render3d_args a = ask();
    assert(answered_busy(&a) && presenter_locks > locks);
    settled();
    puts("PASS fx-hlpanic completion: the worker's zero-feature QUERY reply asks the owner with interrupts enabled (presenter kmutex taken, no panic), EBUSY while the admission runs, unqualified once published");
}
/* The cached QUERY (a snapshot of this generation, no worker in flight). */
static void cached(void)
{
    device.generation++;
    owner_busy = false;
    struct ciuki_w32_render3d_args a = ask();   /* the worker publishes a snapshot */
    assert(answered_unqualified(&a));
    unsigned polled = polls, locks = presenter_locks;
    owner_busy = true;                         /* the lease's 2D activation reports */
    a = ask();
    assert(answered_busy(&a) && polls == polled && presenter_locks > locks);
    settled();
    puts("PASS fx-hlpanic cached: the cached zero-feature snapshot asks the owner outside its irq_save section, answers EBUSY from one section, unqualified once published");
}
/* The end of the worker's poll: an admission that starts during the poll
 * (attach sees the 2D activation begin) is asked before the tag section. */
static void poll_end(void)
{
    device.generation++;
    owner_busy = false;
    struct ciuki_w32_render3d_args a = ask();
    assert(answered_unqualified(&a));
    busy_at_attach = true;
    unsigned locks = presenter_locks;
    worker_poll();
    assert(owner_busy && !busy_at_attach && presenter_locks > locks);
    a = ask();
    assert(answered_busy(&a));
    settled();
    puts("PASS fx-hlpanic poll: an admission found in progress at the end of a poll keeps the tag; the owner is asked before the section");
}

int main(int argc, char **argv)
{
    kmutex_init(&presenter);
    const char *only = argc > 1 ? argv[1] : "";
    if (!*only || !strcmp(only, "completion")) completion();
    if (!*only || !strcmp(only, "cached")) cached();
    if (!*only || !strcmp(only, "poll")) poll_end();
    assert(!owner_atomic && owner_calls && !presenter.owner && host_eflags == 0x200);
    printf("PASS fx-hlpanic: %u owner answers, all with interrupts enabled; presenter taken %u times in thread context\n",
           owner_calls, presenter_locks);
    return 0;
}

/* Isolated native-hook fixture: no module is being removed here. */
bool display_driver_enter(struct display_binding_ref *ref) { *ref=(struct display_binding_ref){0}; return true; }
void display_driver_leave(const struct display_binding_ref *ref) { (void)ref; }
