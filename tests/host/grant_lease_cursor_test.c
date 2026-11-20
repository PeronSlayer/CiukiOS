/* fx-gamecursor: production grant admission (proc/grants.c) while a present
 * lease suspends the desktop's display grant. Only the granting desktop's
 * CURSOR_SET/MOVE/SHOW on the lease's framebuffer generation pass; every
 * other display request, process, generation, trusted grant, concealed or
 * inactive console, and a suspension without a lease (DOS full screen)
 * stays -EBUSY/-EACCES. display_present_cursor_admit is modelled here; its
 * production rule is checked in display_present_modes_test.c.
 * Scheduler and IRQs adapted as in display_grant_handoff_test.c.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <ciuki/cpu.h>
#undef irq_save
#undef irq_restore
static unsigned irq_depth;
#define irq_save() (++irq_depth)
#define irq_restore(f) do { assert((f)==irq_depth); irq_depth--; } while (0)
#include "../../src/kernel/proc/grants.c"

volatile uint64_t g_ticks;
struct task *g_current;
void klog(const char *fmt, ...) { (void)fmt; }
void task_sleep_ms(uint32_t ms) { (void)ms; g_ticks++; }
static struct process desk={.pid=8,.state=PROC_LIVE}, other={.pid=9,.state=PROC_LIVE};
static void noop(struct proc_object *o) { (void)o; }
static struct desktop_description display={.object={.retain=noop,.release=noop},.kind=DESKTOP_DISPLAY,
    .owner=8,.maximum=PROT_WRITE,.grant_session=3};
static struct desktop_description input_grant={.object={.retain=noop,.release=noop},.kind=DESKTOP_INPUT,
    .owner=8,.maximum=PROT_READ,.grant_session=3};
struct desktop_description *desktop_fd(const struct process *p, int32_t fd)
{
    if (p==&desk && fd==3) return &display;
    if (p==&desk && fd==4) return &input_grant;
    if (p==&other && fd==3) return &display;   /* a descriptor it does not own */
    return 0;
}
struct proc_thread *proc_thread_for(const struct task *t) { (void)t; return 0; }
bool proc_signal_caught(struct proc_thread *t) { (void)t; return false; }
/* The lease (display_present.c): granted by desktop 8 on generation 41. */
static bool lease_active; static uint32_t lease_desktop=8, lease_generation=41;
bool display_present_cursor_admit(uint32_t d, uint32_t generation)
{ return lease_active && d==lease_desktop && generation==lease_generation; }
static unsigned requests; static unsigned last_operation;
int fbdev_accel_request(const struct ciuki_accel_request *q) { requests++; last_operation=q->operation; return 0; }
int fbdev_accel_info(uint32_t generation, struct ciuki_accel_info *out) { (void)generation; (void)out; return 0; }
/* grant_display_info's dependencies: never reached (refused first). */
static struct fb_device device;
const struct fb_device *fbdev_get(void) { assert(0); return &device; }
const struct resource *registry_get(unsigned handle) { (void)handle; assert(0); return 0; }
bool registry_valid(int handle, uint32_t generation) { (void)handle; (void)generation; assert(0); return false; }
/* accel_write's dependencies: never reached (a WRITE is refused first). */
int ua_pin(struct uaddr *u, struct ua_pin *pin, uint32_t base, uint32_t n, bool w)
{ (void)u; (void)pin; (void)base; (void)n; (void)w; assert(0); return -EFAULT; }
void ua_unpin(struct uaddr *u, struct ua_pin *pin) { (void)u; (void)pin; }
int ua_read(const struct uaddr *u, void *out, uint32_t base, uint32_t n)
{ (void)u; (void)out; (void)base; (void)n; assert(0); return -EFAULT; }
uint32_t pmm_alloc(void) { assert(0); return 0; }
void pmm_free(uint32_t page) { (void)page; }
int fbdev_accel_write_epoch(uint32_t generation, const struct fb_rect *dst, const struct fb_rect *limit,
                            void *rows, uint32_t stride, uint32_t epoch)
{ (void)generation; (void)dst; (void)limit; (void)rows; (void)stride; (void)epoch; assert(0); return -EIO; }

static int call(struct process *p, int32_t fd, unsigned operation, uint32_t generation)
{
    struct ciuki_accel_request q={.size=sizeof(q),.operation=operation,.generation=generation,.colour=1};
    unsigned before=requests;
    int e=grant_accel(p,fd,&q);
    assert(e ? requests==before : requests==before+1);
    return e;
}
static void fixture(void)
{
    grant_owner=8; presenting=trusted_presenting=0;
    display_suspended=console_trusted=neutral_pending=false;
    user_session=active_session=3; display.grant_trusted=false; display.owner=8; display.maximum=PROT_WRITE;
    lease_active=false; requests=0;
}
int main(void)
{
    const unsigned cursor[]={CIUKI_ACCEL_CURSOR_SET,CIUKI_ACCEL_CURSOR_MOVE,CIUKI_ACCEL_CURSOR_SHOW};
    const unsigned others[]={CIUKI_ACCEL_QUERY,CIUKI_ACCEL_COPY,CIUKI_ACCEL_FILL,CIUKI_ACCEL_PATTERN,CIUKI_ACCEL_WRITE,
        CIUKI_ACCEL_OFFSCREEN,CIUKI_ACCEL_CACHE_EPOCH,CIUKI_ACCEL_VBLANK,CIUKI_ACCEL_FLIP,CIUKI_ACCEL_REFRESH,
        CIUKI_ACCEL_COPY_MARK,CIUKI_ACCEL_WAIT_MARKER};
    /* Not suspended: every request reaches fbdev as before. */
    fixture();
    for (unsigned k=0;k<3;k++) assert(!call(&desk,3,cursor[k],55));
    assert(!call(&desk,3,CIUKI_ACCEL_FILL,55));
    /* A lease suspends the grant: the lease's desktop, the lease's generation, cursor requests only. */
    fixture(); display_suspended=true; lease_active=true;
    for (unsigned k=0;k<3;k++) { assert(!call(&desk,3,cursor[k],41)); assert(last_operation==cursor[k]); }
    for (unsigned k=0;k<sizeof(others)/sizeof(*others);k++) assert(call(&desk,3,others[k],41)==-EBUSY);
    for (unsigned k=0;k<3;k++) assert(call(&desk,3,cursor[k],55)==-EBUSY);        /* the desktop's own generation */
    assert(call(&desk,3,CIUKI_ACCEL_CURSOR_SET,0)==-EBUSY);
    /* a malformed record size is not a cursor request */
    { struct ciuki_accel_request q={.size=sizeof(q)-4,.operation=CIUKI_ACCEL_CURSOR_MOVE,.generation=41};
      unsigned before=requests; assert(grant_accel(&desk,3,&q)==-EBUSY && requests==before); }
    /* other descriptors and processes */
    assert(call(&desk,4,CIUKI_ACCEL_CURSOR_MOVE,41)==-EBADF);                     /* the input grant */
    assert(call(&desk,5,CIUKI_ACCEL_CURSOR_MOVE,41)==-EBADF);
    assert(call(&other,3,CIUKI_ACCEL_CURSOR_MOVE,41)==-EACCES);
    display.maximum=PROT_READ; assert(call(&desk,3,CIUKI_ACCEL_CURSOR_MOVE,41)==-EACCES); display.maximum=PROT_WRITE;
    /* a lease granted by another desktop (a later session's) */
    lease_desktop=7; assert(call(&desk,3,CIUKI_ACCEL_CURSOR_SHOW,41)==-EBUSY); lease_desktop=8;
    /* the trusted UI's grant never draws over a session's lease */
    display.grant_trusted=true; trusted_owner=8; console_trusted=true;
    assert(call(&desk,3,CIUKI_ACCEL_CURSOR_SHOW,41)==-EBUSY);
    display.grant_trusted=false; trusted_owner=0; console_trusted=false;
    /* concealed console, another session active: the session's domain refuses */
    console_trusted=true; assert(call(&desk,3,CIUKI_ACCEL_CURSOR_SHOW,41)==-EBUSY); console_trusted=false;
    active_session=4; assert(call(&desk,3,CIUKI_ACCEL_CURSOR_SHOW,41)==-EBUSY); active_session=3;
    /* a suspension without a lease (DOS full screen, lease transaction) */
    lease_active=false;
    for (unsigned k=0;k<3;k++) assert(call(&desk,3,cursor[k],41)==-EBUSY);
    /* the other display transports stay closed during a lease */
    lease_active=true;
    assert(grant_batch_authorized(&desk,&display)==-EBUSY);
    { struct ciuki_framebuffer_info fb; assert(grant_display_info(&desk,3,&fb)==-EBUSY); }
    { struct ciuki_accel_request q={.size=sizeof(q),.operation=CIUKI_ACCEL_QUERY,.generation=41}; struct ciuki_accel_info info;
      assert(grant_accel_info(&desk,3,&q,&info)==-EBUSY); }
    assert(!presenting && !irq_depth);
    puts("PASS fx-gamecursor grant admission: during a lease only the granting desktop's CURSOR_SET/MOVE/SHOW on the lease generation; "
         "every other request, generation, descriptor, process, trusted grant, concealed console and lease-less suspension refused");
    return 0;
}
