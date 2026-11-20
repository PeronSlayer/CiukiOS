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
/* fx-gamecursor2: one host page for the CURSOR_ARGB copy. */
static uint8_t host_page[4096] __attribute__((aligned(4096)));
static unsigned pages_out;
#undef P2V
#define P2V(p) ((void)(p), (void *)host_page)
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
uint32_t pmm_alloc(void) { assert(!pages_out); pages_out++; return 4096; }
void pmm_free(uint32_t page) { assert(page==4096 && pages_out==1); pages_out--; }
/* fx-gamecursor2: the desktop's ARGB rows at user address 0x1000. */
static uint32_t user_pixels[32*64];
int copy_from_user(void *dst, uint32_t src, uint32_t n)
{
    if (src<0x1000 || src-0x1000>sizeof(user_pixels) || n>sizeof(user_pixels)-(src-0x1000)) return -EFAULT;
    memcpy(dst,(const uint8_t *)user_pixels+(src-0x1000),n); return 0;
}
static unsigned argb_calls; static uint32_t argb_seen[32*32], argb_w, argb_h; static int32_t argb_x, argb_y; static bool argb_show;
int fbdev_cursor_argb(uint32_t generation, int32_t x, int32_t y, uint32_t w, uint32_t h, bool show, const uint32_t *pixels)
{
    assert(generation==41 && pages_out==1);
    argb_calls++; argb_x=x; argb_y=y; argb_w=w; argb_h=h; argb_show=show; memcpy(argb_seen,pixels,w*h*4); return 0;
}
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
    /* fx-gamecursor2: CIUKI_ACCEL_CURSOR_ARGB under the same admission;
     * the rows are copied into one kernel page and handed to fbdev. */
    for (unsigned i=0;i<32*64;i++) user_pixels[i]=0x80000000u|i;
    struct ciuki_accel_request a={.size=sizeof(a),.operation=CIUKI_ACCEL_CURSOR_ARGB,.generation=41,
        .colour=CIUKI_CURSOR_ARGB_SHOW,.rect={0,0,-3,470,24,20}};
    a.write.pixels_lo=0x1000; a.write.stride=64*4;
    assert(!grant_accel(&desk,3,&a) && argb_calls==1 && argb_show && argb_x==-3 && argb_y==470 && argb_w==24 && argb_h==20);
    for (unsigned y=0;y<20;y++) for (unsigned x=0;x<24;x++) assert(argb_seen[y*24+x]==(0x80000000u|(y*64+x)));
    assert(!pages_out);
    /* the same refusals as the other cursor requests */
    a.generation=55; assert(grant_accel(&desk,3,&a)==-EBUSY); a.generation=41;
    assert(grant_accel(&other,3,&a)==-EACCES);
    lease_active=false; assert(grant_accel(&desk,3,&a)==-EBUSY); lease_active=true;
    display.grant_trusted=true; trusted_owner=8; console_trusted=true;
    assert(grant_accel(&desk,3,&a)==-EBUSY);
    display.grant_trusted=false; trusted_owner=0; console_trusted=false;
    /* malformed records: never copied, never drawn */
    struct ciuki_accel_request b=a; b.rect.width=33; assert(grant_accel(&desk,3,&b)==-EINVAL);
    b=a; b.rect.height=0; assert(grant_accel(&desk,3,&b)==-EINVAL);
    b=a; b.rect.src_x=1; assert(grant_accel(&desk,3,&b)==-EINVAL);
    b=a; b.write.stride=24*4-4; assert(grant_accel(&desk,3,&b)==-EINVAL);
    b=a; b.write.stride=4100; assert(grant_accel(&desk,3,&b)==-EINVAL);
    b=a; b.write.pixels_hi=1; assert(grant_accel(&desk,3,&b)==-EINVAL);
    b=a; b.write.clip_width=1; assert(grant_accel(&desk,3,&b)==-EINVAL);
    b=a; b.colour=2; assert(grant_accel(&desk,3,&b)==-EINVAL);
    b=a; b.write.pixels_lo=0x1000+sizeof(user_pixels)-64; assert(grant_accel(&desk,3,&b)==-EFAULT);
    b=a; b.write.pixels_lo=0xfffffff0u; assert(grant_accel(&desk,3,&b)==-EFAULT);
    assert(argb_calls==1 && !pages_out);
    /* not suspended: the request reaches fbdev, which answers outside a lease */
    fixture(); a.generation=41; assert(!grant_accel(&desk,3,&a) && argb_calls==2);
    assert(!presenting && !irq_depth);
    puts("PASS fx-gamecursor2 grant admission: CIUKI_ACCEL_CURSOR_ARGB under the same lease rules, rows copied into one kernel page, "
         "malformed records refused before any copy");
    puts("PASS fx-gamecursor grant admission: during a lease only the granting desktop's CURSOR_SET/MOVE/SHOW on the lease generation; "
         "every other request, generation, descriptor, process, trusted grant, concealed console and lease-less suspension refused");
    return 0;
}
