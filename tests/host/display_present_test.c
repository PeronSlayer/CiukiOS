#include "boot_buffers_fixture.h"
/* Production lease state machine, deterministic revocation schedules at every
 * sleeping/pinning/copy boundary. No firmware or framebuffer emulation claims.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <pthread.h>
#undef CLOCKS_PER_SEC
#undef WIFEXITED
#undef WEXITSTATUS
#undef WIFSIGNALED
#undef WTERMSIG
#include <ciuki/kernel.h>
#include <ciuki/display.h>
#include <ciuki/present_abi.h>
#ifdef MESA_PRESENT_FIXTURE
/* fx-u13integ2: the composed WGL replay never requests screen capture.
 * i686 links retain the control dispatch's capture branches; keep their
 * unrelated process/user-copy/framebuffer seams explicit and fail-fast. */
struct task *g_current;
struct proc_thread *proc_thread_for(const struct task *task) { (void)task; abort(); }
int copy_to_user(uint32_t dst,const void *src,uint32_t bytes)
{ (void)dst; (void)src; (void)bytes; abort(); }
int fbdev_capture_rows(uint32_t generation,unsigned first,unsigned rows,void *pixels,uint32_t capacity)
{ (void)generation; (void)first; (void)rows; (void)pixels; (void)capacity; abort(); }
#endif
#define CIUKI_CPU_H
static uint8_t page_memory[4096], capture_memory[640*480*4];
static unsigned capture_pages;
#define P2V(p) ((p)==8192 ? (void *)capture_memory : (void *)page_memory)
volatile uint64_t g_ticks;
struct ciuki_boot_info g_boot;
static struct process desktop={.pid=2,.state=PROC_LIVE}, game={.pid=3,.state=PROC_LIVE,.personality=PROC_WIN32};
/* f7-14: a native libdeskui client holds a channel with the desktop. */
static struct process native={.pid=5,.state=PROC_LIVE,.personality=PROC_NATIVE};
static bool channel_open=true;
static struct proc_thread dt={.process=&desktop}, gt={.process=&game}, nt={.process=&native};
static struct fb_device device={.present=true,.width=640,.height=480,.pitch=2560,.bpp=32,
    .red_size=8,.red_pos=16,.green_size=8,.green_pos=8,.blue_size=8,.generation=1,.mode_id=0x118};
static uint8_t user[640*480*4+4096],scanout[640*480*4];
static bool suspended,connected=true,grant_available=true,mode_fail,allocation_fail,pin_fail,read_fail;
static bool mode_fail_sticky;
static int transient_mode_error;
static unsigned allocations,pins,writes,returns,mode_calls,revoked_writes,mode_prepares;
static bool prepare_kill;
static unsigned gpu_presents;
static uint32_t native_frame[640*480];
static uint32_t fresh;
static void (*on_pin)(void),(*on_read)(void),(*on_yield)(void),(*on_sleep)(void),(*on_write)(void);
const struct fb_device *fbdev_get(void){return &device;}
static bool desktop_reaped; /* fx-sessionr2: the lease's desktop has exited and been reaped */
struct process *proc_find(uint32_t pid){return pid==desktop.pid?(desktop_reaped?NULL:&desktop):pid==game.pid?&game:pid==native.pid?&native:NULL;}
bool channel_connected(const struct process *a,const struct process *b){return a==&desktop&&b==&native&&channel_open;}
static uint32_t supervisor_desktop=2; /* fx-sessionr3: a later desktop can register */
uint32_t supervisor_desktop_pid(void){return supervisor_desktop;}
uint64_t deadline_after_ms(uint32_t n){return g_ticks+n;}
bool deadline_passed(uint64_t d){return g_ticks-d<(UINT64_C(1)<<63);}
bool grants_display_owner(const struct process *p){return p==&desktop&&grant_available;}
bool w32_service_desktop_client(struct process *p,uint32_t pid){assert(pid!=native.pid);return p==&desktop&&pid==game.pid&&connected;}
bool display_fullscreen_active(void){return false;}
int display_worker_start(void){return 0;}
void fbdev_cursor_hide(void){assert(suspended || desktop_reaped || !grant_available);}
int fbdev_present_black(void){assert(suspended);return 0;}
void display_present_returned(void){returns++;}
int display_set_for_present(struct process *p,uint16_t mode,bool delegated){
    assert(p==&desktop&&delegated);mode_calls++;
    if(transient_mode_error)return transient_mode_error;
    if(mode_fail || mode_fail_sticky){mode_fail=false;return -EIO;}
    if(prepare_kill){prepare_kill=false;game.state=PROC_STOPPING;}
    if(device.mode_id!=mode){device.mode_id=mode;device.generation++;}
    return 0;
}
/* fx-modeseam round 2: a lease holder's next mode (display.c); this fixture
 * models one mode setter for entries and switches. */
int display_switch_for_present(struct process *p,uint16_t mode)
{ return display_set_for_present(p,mode,true); }
static unsigned recovery_calls,kernel_returns;
int display_recover_for_present(struct process *p,uint16_t mode);
/* fx-q3front: the kernel's own lease return (display.c) */
int display_return_for_present(struct process *p,uint16_t mode,bool recover)
{ kernel_returns++; return recover ? display_recover_for_present(p,mode) : display_set_for_present(p,mode,true); }
int display_recover_for_present(struct process *p,uint16_t mode)
{ recovery_calls++; return mode_fail_sticky ? -EBUSY : display_set_for_present(p,mode,true); }
int display_recovery_query(struct ciuki_display_recovery *q)
{ q->state=CIUKI_DISPLAY_RECOVERY_NORMAL; return 0; }
static unsigned suspend_busy;
#ifdef MESA_PRESENT_FIXTURE
static void mesa_block_transition(void);
#endif
int grants_display_suspend(bool on){
#ifdef MESA_PRESENT_FIXTURE
    mesa_block_transition();
#endif
    if(on && suspend_busy){suspend_busy--;return -EBUSY;}assert(!on||!suspended);suspended=on;return 0;
}
gen_t gen_alloc(void){return ++fresh;}
static pthread_mutex_t host_mutex=PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t rendezvous=PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t changed=PTHREAD_COND_INITIALIZER;
static bool copy_entered,copy_release,revoke_attempted,revoke_done;
static pthread_t revoker;
static bool racing;
static _Thread_local bool revoking_thread;
void kmutex_lock(struct kmutex *m){
    if(racing && revoking_thread){
        assert(!pthread_mutex_lock(&rendezvous));revoke_attempted=true;
        assert(!pthread_cond_broadcast(&changed));assert(!pthread_mutex_unlock(&rendezvous));
    }
    assert(!pthread_mutex_lock(&host_mutex));assert(!m->owner);m->owner=(void *)1;
}
void kmutex_unlock(struct kmutex *m){assert(m->owner);m->owner=0;assert(!pthread_mutex_unlock(&host_mutex));}
/* fx-q3vise: the first frame of each grant is recorded once. */
static unsigned first_frames;static char first_frame_line[160];
static unsigned method_records;static char method_line[160];
/* fx-gtad3d round 3: the cause the watchdog names for a lease it ends. */
static unsigned revoke_causes;static char revoke_cause_line[160];
void klog(const char *fmt,...){
    if(strstr(fmt,"present_lease=revoke-cause")){
        va_list ap;va_start(ap,fmt);vsnprintf(revoke_cause_line,sizeof(revoke_cause_line),fmt,ap);va_end(ap);revoke_causes++;return;
    }
    if(strstr(fmt,"[3d] present method=")){
        va_list ap;va_start(ap,fmt);vsnprintf(method_line,sizeof(method_line),fmt,ap);va_end(ap);method_records++;return;
    }
    if(!strstr(fmt,"present_lease=first-frame"))return;
    va_list ap;va_start(ap,fmt);vsnprintf(first_frame_line,sizeof(first_frame_line),fmt,ap);va_end(ap);first_frames++;
}
uint32_t pmm_alloc(void){if(allocation_fail)return 0;assert(!allocations);allocations++;return 4096;}
uint32_t pmm_alloc_contig(uint32_t pages){if(allocation_fail)return 0;assert(!capture_pages && pages<=sizeof(capture_memory)/4096);capture_pages=pages;return 8192;}
void pmm_free(uint32_t p){if(p>=8192){assert(capture_pages);capture_pages--;}else{assert(p==4096&&allocations==1);allocations--;}}
int ua_pin(struct uaddr *u,struct ua_pin *pin,uint32_t base,uint32_t n,bool write){
    (void)u;(void)pin;(void)write;if(on_pin)on_pin();if(pin_fail||base>sizeof(user)||n>sizeof(user)-base)return -EFAULT;pins++;return 0;
}
void ua_unpin(struct uaddr *u,struct ua_pin *pin){(void)u;(void)pin;assert(pins);pins--;}
int ua_read(const struct uaddr *u,void *dst,uint32_t base,uint32_t n){
    (void)u;if(on_read)on_read();if(read_fail||base>sizeof(user)||n>sizeof(user)-base)return -EFAULT;memcpy(dst,user+base,n);return 0;
}
int copy_from_user(void *dst,uint32_t base,uint32_t n){return ua_read(NULL,dst,base,n);}
void kpreempt_point(void){if(on_yield)on_yield();}
void task_sleep_ms(uint32_t ms){g_ticks+=ms;if(on_sleep)on_sleep();}
/* fx-swpresent: one band of native rows per call, at most 32 KiB. */
int fbdev_present_native_rows(uint32_t generation,unsigned x,unsigned y,unsigned w,unsigned rows,const void *p,uint32_t stride){
    assert(generation==device.generation&&suspended&&x+w<=640&&y+rows<=480&&rows&&stride>=w*4&&w*4*rows<=32768);
    writes++;if(revoked_writes)assert(writes==revoked_writes);
    for(unsigned i=0;i<rows;i++)memcpy(scanout+(y+i)*device.pitch+x*4,(const uint8_t *)p+i*stride,w*4);
    if(on_write)on_write();return 0;
}
bool g_cpu_tsc;
uint64_t g_tsc_per_ms;
uint64_t framebuffer_cycles(void){return 0;}
void klog_periodic(const char *fmt,...){(void)fmt;}
/* fx-d3dsav round 2: the native provider's colormap load (display.c
 * display_present_gamma); the production lease presenter calls it for
 * W32_DISPLAY_GAMMA_HARDWARE. */
static unsigned hw_gamma_calls;
static int hw_gamma_result;
static uint8_t hw_gamma_bgr0[1024];
static uint8_t composed_palette[1024];
int display_present_palette(unsigned first,unsigned count,const uint8_t *bgr0,const char **path)
{
    assert(suspended && first==0 && count==256);
    memcpy(composed_palette,bgr0,sizeof(composed_palette));
    if (path) *path="fixture-dac";
    return 0;
}
int display_present_gamma(const uint8_t *bgr0,const char **path)
{
    hw_gamma_calls++;memcpy(hw_gamma_bgr0,bgr0,sizeof(hw_gamma_bgr0));
    if(path)*path="native-clut";
    return hw_gamma_result;
}
#include "../../src/kernel/core/display_present.c"
/* fx-sessionr2: the kernel's return of an orphaned lease (display.c). */
static unsigned orphan_calls; static int orphan_result; static uint16_t orphan_mode;
int display_return_orphaned(uint16_t mode)
{ orphan_calls++; orphan_mode=mode; if(!orphan_result && mode && device.mode_id!=mode){device.mode_id=mode;device.generation++;} return orphan_result; }
int ua_write(const struct uaddr *u,uint32_t dst,const void *src,uint32_t n){
    (void)u;assert(!lease_lock.owner);if(dst>sizeof(user)||n>sizeof(user)-dst)return -EFAULT;memcpy(user+dst,src,n);return 0;
}
#ifndef MESA_PRESENT_FIXTURE
int copy_to_user(uint32_t dst,const void *src,uint32_t n) { return ua_write(NULL,dst,src,n); }
#endif
int fbdev_resident_info(uint32_t generation,bool acquire,uint32_t *first,uint32_t *end,uint32_t *epoch)
{
    (void)acquire;
    assert(generation==device.generation && suspended);
    *first=device.height;*end=device.height*3;*epoch=1;return 0;
}
int fbdev_resident_command(uint32_t generation,uint32_t epoch,unsigned operation,const struct fb_rect *r,
                           int32_t x,int32_t y,uint32_t colour,void *rows,uint32_t pitch)
{
    (void)colour;(void)rows;(void)pitch;
    assert(generation==device.generation && epoch==1 && suspended && lease_lock.owner);
    /* fx-hlblack2: a new primary in the offscreen rows starts as a copy of
     * the screen (row 0); an offscreen allocation is cleared. */
    if (operation==CIUKI_PRESENT2D_COPY)
        assert(!r->x && !r->y && r->width==(int32_t)device.width && r->height==(int32_t)device.height &&
               !x && y>=(int32_t)device.height);
    else assert(operation==CIUKI_PRESENT2D_FILL);
    writes++;if(on_write)on_write();return 0;
}
int fbdev_capture(uint32_t generation,uint32_t *out,uint32_t n){
    assert(lease_lock.owner && !frame_running && generation==device.generation && n==sizeof(scanout));
    memcpy(out,scanout,device.width*device.height*(device.bpp/8));return 0;
}
static unsigned busy_scanouts;
int render3d_native_prepare(void)
{
    assert(suspended && transfer && !active && !lease_lock.owner);
    mode_prepares++;
    if (prepare_kill) { prepare_kill=false; game.state=PROC_STOPPING; }
    return -ENODEV; /* Clean 3D refusal preserves a software-capable lease. */
}
int render3d_scanout(struct render3d_service *s,uint32_t pid,const struct ciuki_w32_render3d_args *a,const struct fb_device *fb)
{
    assert((void *)s==(void *)1 && pid==game.pid && frame_running && lease_lock.owner && active);
    assert(a->generation==fb->generation && a->width==fb->width && a->height==fb->height);
    if (busy_scanouts) { busy_scanouts--; return -EBUSY; }
    gpu_presents++; memcpy(scanout,native_frame,sizeof(scanout)); return 0;
}
static struct ciuki_w32_display_args grant_args(void){return (struct ciuki_w32_display_args){
    .action=W32_DISPLAY_GRANT,.pid=3,.mode=0x111,.scale=2,
    .surface={320,200,320,64000,CIUKI_PRESENT_INDEX8}};}
static struct ciuki_w32_display_args holder_args(const struct ciuki_w32_display_args *g,unsigned action){
    return (struct ciuki_w32_display_args){.action=action,.pid=3,.token=g->token,.generation=g->generation};
}
static void compose_at_pin(void)
{
    on_pin=NULL;
    struct ciuki_w32_display_args q={.action=W32_DISPLAY_COMPOSE,.pid=holder,.token=token,.generation=fb_generation,.first=1};
    w32_display_call(&dt,&q);assert(!q.error && composing);
}
static void revoke_now(void){
    on_pin=on_read=on_yield=on_sleep=NULL;
    assert(display_present_revoke_kernel()==1);revoked_writes=writes;
}
static void die_now(void){on_yield=NULL;game.state=PROC_STOPPING;display_present_poll();revoked_writes=writes;}
static void complete(void){assert(!allocations&&!pins&&!frame_running&&!gt.cleanup&&!gt.operation);}
static void paused_copy(void){
    on_write=NULL;
    assert(!pthread_mutex_lock(&rendezvous));copy_entered=true;
    assert(!pthread_cond_broadcast(&changed));
    while(!copy_release)assert(!pthread_cond_wait(&changed,&rendezvous));
    assert(!pthread_mutex_unlock(&rendezvous));
}
/* fx-sessionr2: a restore whose desktop was reaped must end. The old revoke
 * answered -ESRCH and retried every second for ever, holding
 * display_present_active() and the closing session's console fence. */
static void orphan_tests(void)
{
    struct ciuki_w32_display_args a,q;
    /* 1. desktop reaped while the restore was failing: one kernel return. */
    a=grant_args();w32_display_call(&dt,&a);assert(!a.error && active);
    mode_fail_sticky=true;
    q=holder_args(&a,W32_DISPLAY_REVOKE);w32_display_call(&dt,&q);
    assert(q.error && restore_pending && suspended && display_present_active());
    mode_fail_sticky=false; desktop_reaped=true;
    unsigned before_returns=returns, before_kernel=kernel_returns;
    orphan_result=0; orphan_calls=0;
    g_ticks+=1000; display_present_poll();
    assert(orphan_calls==1 && kernel_returns==before_kernel && returns==before_returns);
    assert(!display_present_active() && !restore_pending && !suspended && !active && !holder);
    for(unsigned turn=0;turn<100;turn++){g_ticks+=1000;display_present_poll();}
    assert(orphan_calls==1);
    desktop_reaped=false; restore_attempts=0; complete();
    puts("PASS fx-sessionr2 orphan lease: a reaped desktop's restore returns through the kernel once and releases the fence");
    /* 2. fx-sessionr3 (review finding 3): the kernel return cannot prove a
     * neutral picture (hard and transient failures). The lease, the
     * suspended grants and so the closing session's fence stay: the screen
     * remains the kernel's and nobody draws over the game's last frame.
     * Retries every second three times, then every 5 s, for as long as it
     * takes; released only by a proven return. Old code: released after
     * three failed attempts (-EIO included), fence open. */
    const int failures[]={-EIO,-EBUSY};
    for(unsigned k=0;k<2;k++){
        a=grant_args();w32_display_call(&dt,&a);assert(!a.error && active);
        desktop_reaped=true; orphan_result=failures[k]; orphan_calls=0;
        display_present_poll();          /* holder's desktop gone: revoke */
        assert(orphan_calls==1 && display_present_active() && suspended && orphan_mode==0x118);
        for(unsigned turn=0;turn<4000;turn++)display_present_poll(); /* no tick: no retry */
        assert(orphan_calls==1);
        g_ticks+=1000; display_present_poll(); assert(orphan_calls==2 && display_present_active());
        g_ticks+=1000; display_present_poll(); assert(orphan_calls==3);
        assert(display_present_active() && restore_pending && suspended && !active);
        g_ticks+=1000; display_present_poll(); assert(orphan_calls==3);   /* slow cadence now */
        g_ticks+=4000; display_present_poll(); assert(orphan_calls==4);
        for(unsigned turn=0;turn<60;turn++){g_ticks+=1000;display_present_poll();}
        assert(orphan_calls==16 && display_present_active() && restore_pending && suspended);
        /* The kernel later proves a neutral picture: released once. */
        orphan_result=0; g_ticks+=5000; display_present_poll();
        assert(orphan_calls==17 && !display_present_active() && !restore_pending && !suspended && !active);
        for(unsigned turn=0;turn<100;turn++){g_ticks+=1000;display_present_poll();}
        assert(orphan_calls==17);
        desktop_reaped=false; restore_attempts=0; complete();
    }
    puts("PASS fx-sessionr3 orphan lease: hard and transient kernel return failures keep the lease and the fence (1 s, then 5 s retries) until a neutral picture is proven");
    /* 3. A later desktop registered meanwhile: the return never programs the
     * old desktop's saved mode under it (mode 0: no desktop mode). */
    a=grant_args();w32_display_call(&dt,&a);assert(!a.error && active);
    desktop_reaped=true; supervisor_desktop=9; orphan_result=0; orphan_calls=0; orphan_mode=0xffff;
    uint16_t before_mode=device.mode_id;
    display_present_poll();
    assert(orphan_calls==1 && orphan_mode==0 && device.mode_id==before_mode && !display_present_active());
    supervisor_desktop=2; desktop_reaped=false; restore_attempts=0; complete();
    puts("PASS fx-sessionr3 orphan lease: under a later desktop the kernel return targets no desktop mode (never the old saved mode)");
}
static void *race_frame(void *arg){w32_display_call(&gt,arg);return NULL;}
static void *race_revoke(void *arg){
    (void)arg;revoking_thread=true;
    assert(display_present_revoke_kernel()==1);
    assert(!pthread_mutex_lock(&rendezvous));revoke_done=true;
    assert(!pthread_cond_broadcast(&changed));assert(!pthread_mutex_unlock(&rendezvous));return NULL;
}
static void native_formats(void){
    uint8_t *expected=malloc(sizeof(scanout));assert(expected);
    for(unsigned format=1;format<=4;format++)for(unsigned n=1;n<=3;n++){
        struct ciuki_w32_display_args a=grant_args();a.scale=n;
        unsigned bytes=cvp_surface_bytes(format);
        a.surface=(struct ciuki_present_surface){7,5,7*bytes+3,(7*bytes+3)*5,format};
        for(unsigned i=0;i<a.surface.size;i++)user[i]=(uint8_t)(i*19);
        w32_display_call(&dt,&a);assert(!a.error);
        struct ciuki_present_gamma ramp;
        for(unsigned i=0;i<256;i++){ramp.red[i]=(uint16_t)((255-i)*257);ramp.green[i]=(uint16_t)(i*257);ramp.blue[i]=(uint16_t)(i*257);}
        memcpy(user+65000,&ramp,sizeof(ramp));
        struct ciuki_w32_display_args q=holder_args(&a,W32_DISPLAY_GAMMA);q.address=65000;
        w32_display_call(&gt,&q);assert(!q.error);
        unsigned recorded=first_frames;
        q=holder_args(&a,W32_DISPLAY_FRAME);w32_display_call(&gt,&q);assert(!q.error);
        assert(first_frames==recorded+1 && strstr(first_frame_line," path=copy"));
        q=holder_args(&a,W32_DISPLAY_FRAME);w32_display_call(&gt,&q);assert(!q.error && first_frames==recorded+1);
        cvp_format f={.width=640,.height=480,.pitch=2560,.bytes=4,.red_size=8,.red_pos=16,.green_size=8,.green_pos=8,.blue_size=8};
        assert(!cvp_surface_blit(&a.surface,user,palette,&ramp,&f,n,NULL,expected,sizeof(scanout)));
        assert(!memcmp(scanout,expected,sizeof(scanout)));
        assert(display_present_revoke_kernel()==1);complete();
    }
    free(expected);puts("PASS production frame tiling: four formats, three scales, gamma, asymmetric borders and tile boundaries");
}
/* fx-d3dsav round 2 (lead decision 4): a 32 bpp lease's ramp in the display
 * hardware. Accepted, CPU frames are no longer corrected in software (one
 * correction, in the colormap) and every later ramp of the lease goes to the
 * hardware; refused (EOPNOTSUPP: a 16 bpp or VBE lease) nothing changes; a
 * new grant starts with the mode's own colormap and software correction. */
static void hardware_gamma(void){
    uint8_t *expected=malloc(sizeof(scanout));assert(expected);
    struct ciuki_present_gamma identity,ramp;
    for(unsigned i=0;i<256;i++){
        identity.red[i]=identity.green[i]=identity.blue[i]=(uint16_t)(i*257);
        ramp.red[i]=(uint16_t)((255-i)*257);ramp.green[i]=(uint16_t)(i*128);ramp.blue[i]=(uint16_t)(i*257);
    }
    cvp_format f={.width=640,.height=480,.pitch=2560,.bytes=4,.red_size=8,.red_pos=16,.green_size=8,.green_pos=8,.blue_size=8};
    struct ciuki_w32_display_args a=grant_args();a.scale=1;
    a.surface=(struct ciuki_present_surface){7,5,7*4+3,(7*4+3)*5,CIUKI_PRESENT_XRGB8888};
    for(unsigned i=0;i<a.surface.size;i++)user[i]=(uint8_t)(i*23);
    w32_display_call(&dt,&a);assert(!a.error);
    memcpy(user+65000,&ramp,sizeof(ramp));
    struct ciuki_w32_display_args q=holder_args(&a,W32_DISPLAY_GAMMA);q.address=65000;q.first=W32_DISPLAY_GAMMA_HARDWARE;
    assert(ciuki_w32_display_record_valid(&q));
    hw_gamma_calls=0;hw_gamma_result=0;
    w32_display_call(&gt,&q);assert(!q.error && q.result==1 && hw_gamma_calls==1 && gamma_hw);
    for(unsigned i=0;i<256;i++)
        assert(hw_gamma_bgr0[i*4]==ramp.blue[i]>>8 && hw_gamma_bgr0[i*4+1]==ramp.green[i]>>8 &&
               hw_gamma_bgr0[i*4+2]==ramp.red[i]>>8 && !hw_gamma_bgr0[i*4+3]);
    q=holder_args(&a,W32_DISPLAY_FRAME);w32_display_call(&gt,&q);assert(!q.error);
    assert(!cvp_surface_blit(&a.surface,user,palette,&identity,&f,1,NULL,expected,sizeof(scanout)));
    assert(!memcmp(scanout,expected,sizeof(scanout))); /* not corrected twice */
    /* A software request of the same lease goes to the colormap as well. */
    q=holder_args(&a,W32_DISPLAY_GAMMA);q.address=65000;
    w32_display_call(&gt,&q);assert(!q.error && hw_gamma_calls==2);
    q=holder_args(&a,W32_DISPLAY_FRAME);w32_display_call(&gt,&q);assert(!q.error && !memcmp(scanout,expected,sizeof(scanout)));
    q=holder_args(&a,W32_DISPLAY_COMPOSE);q.first=W32_DISPLAY_BLACK;
    w32_display_call(&dt,&q);assert(!q.error && blacked && suspended && !composing);
    for(unsigned i=0;i<sizeof(hw_gamma_bgr0);i++)assert(!hw_gamma_bgr0[i]);
    assert(!display_present_cursor_admit(desktop.pid,a.generation));
    q=holder_args(&a,W32_DISPLAY_FRAME);w32_display_call(&gt,&q);assert(q.error==EAGAIN);
    q=holder_args(&a,W32_DISPLAY_COMPOSE);w32_display_call(&dt,&q);
    assert(!q.error && !blacked && suspended && hw_gamma_bgr0[2]==255 && hw_gamma_calls==4);
    puts("PASS fx-modeseam hardware gamma: bright zero entry blackened during hold, writers/cursor fenced, application ramp restored on resume");
    assert(display_present_revoke_kernel()==1);complete();
    /* A new grant: the mode's own colormap, software correction again. */
    a=grant_args();a.scale=1;a.surface=(struct ciuki_present_surface){7,5,7*4+3,(7*4+3)*5,CIUKI_PRESENT_XRGB8888};
    w32_display_call(&dt,&a);assert(!a.error && !gamma_hw);
    q=holder_args(&a,W32_DISPLAY_GAMMA);q.address=65000;
    w32_display_call(&gt,&q);assert(!q.error && hw_gamma_calls==4);
    q=holder_args(&a,W32_DISPLAY_FRAME);w32_display_call(&gt,&q);assert(!q.error);
    assert(!cvp_surface_blit(&a.surface,user,palette,&ramp,&f,1,NULL,expected,sizeof(scanout)));
    assert(!memcmp(scanout,expected,sizeof(scanout)));
    /* Refused by the provider: an error, the software ramp stays. */
    hw_gamma_result=-EOPNOTSUPP;
    q=holder_args(&a,W32_DISPLAY_GAMMA);q.address=65000;q.first=W32_DISPLAY_GAMMA_HARDWARE;
    w32_display_call(&gt,&q);assert(q.error==EOPNOTSUPP && !q.result && hw_gamma_calls==5 && !gamma_hw);
    q=holder_args(&a,W32_DISPLAY_FRAME);w32_display_call(&gt,&q);assert(!q.error && !memcmp(scanout,expected,sizeof(scanout)));
    hw_gamma_result=0;
    /* The record rule: FIRST is 0 or HARDWARE, COUNT is zero. */
    q=holder_args(&a,W32_DISPLAY_GAMMA);q.address=65000;q.first=2;assert(!ciuki_w32_display_record_valid(&q));
    q.first=W32_DISPLAY_GAMMA_HARDWARE;q.count=1;assert(!ciuki_w32_display_record_valid(&q));
    assert(display_present_revoke_kernel()==1);complete();
    free(expected);
    puts("PASS fx-d3dsav hardware lease gamma: colormap load, single correction, later ramps, grant reset, refusal, record rule");
}
static void race_case(bool resident_path){
    copy_entered=copy_release=revoke_attempted=revoke_done=false;
    struct ciuki_w32_display_args a=grant_args();
    if (resident_path) { a.scale=1;a.surface=(struct ciuki_present_surface){640,480,2560,sizeof(scanout),CIUKI_PRESENT_XRGB8888}; }
    w32_display_call(&dt,&a);assert(!a.error);
    struct ciuki_w32_display_args q=holder_args(&a,W32_DISPLAY_FRAME);
    if (resident_path) {
        struct ciuki_present2d surface={.size=sizeof(surface),.operation=CIUKI_PRESENT2D_CREATE,.width=640,.height=480};
        memcpy(user+64,&surface,sizeof(surface));
        q=holder_args(&a,W32_DISPLAY_SURFACE);q.pid=0;q.address=64;q.count=sizeof(surface);
        w32_display_call(&gt,&q);assert(!q.error);
        memcpy(&surface,user+64,sizeof(surface));surface.operation=CIUKI_PRESENT2D_FILL;
        memcpy(user+64,&surface,sizeof(surface));q.result=q.error=0;
    }
    on_write=paused_copy;pthread_t renderer;
    assert(!pthread_create(&renderer,NULL,race_frame,&q));
    assert(!pthread_mutex_lock(&rendezvous));
    while(!copy_entered)assert(!pthread_cond_wait(&changed,&rendezvous));
    racing=true;
    assert(!pthread_create(&revoker,NULL,race_revoke,NULL));
    while(!revoke_attempted)assert(!pthread_cond_wait(&changed,&rendezvous));
    assert(!revoke_done);copy_release=true;
    assert(!pthread_cond_broadcast(&changed));assert(!pthread_mutex_unlock(&rendezvous));
    assert(!pthread_join(revoker,NULL));unsigned count=writes;
    assert(!pthread_join(renderer,NULL));assert(writes==count);
    assert(!q.error||q.error==EACCES);racing=false;complete();
    puts(resident_path ? "PASS fx-hlaccel resident pthread revocation: revoke waits for the engine call, zero writes after same-mode return" :
         "PASS pthread revocation race: revoke waits for paused native write; zero writes after return");
}
static void race(void) { race_case(false);race_case(true); }
static void render3d_frames(void)
{
    uint32_t pixels[64*64];
    for (unsigned i=0;i<64*64;i++) pixels[i]=0xff123456;
    for (unsigned schedule=0;schedule<5;schedule++) {
        game.state=PROC_LIVE;revoked_writes=0;
        struct ciuki_w32_display_args a=grant_args();
        a.surface=(struct ciuki_present_surface){64,64,256,sizeof(pixels),CIUKI_PRESENT_XRGB8888};
        a.scale=1; w32_display_call(&dt,&a); assert(!a.error);
        struct ciuki_w32_render3d_args r={.token=a.token,.generation=a.generation,
            .width=64,.height=64,.pitch=256};
        unsigned before=writes;
        if (schedule==1) r.token++;
        if (schedule==2) on_yield=revoke_now;
        if (schedule==3) on_yield=die_now;
        if (schedule==4) r.pitch++;
        int e=display_present_render3d(0,3,&r,pixels,sizeof(pixels));
        if (!schedule) assert(!e && writes>before && !awaiting_first_frame && strstr(first_frame_line," path=render3d-copy"));
        else if (schedule==4) assert(e==-EOPNOTSUPP && writes==before);
        else assert(e==-EACCES);
        if (active) assert(display_present_revoke_kernel()==1);
        before=writes;
        assert(display_present_render3d(0,3,&r,pixels,sizeof(pixels))==-EACCES && writes==before);
        assert(!suspended && device.mode_id==0x118); complete();
    }
    game.state=PROC_LIVE;
    puts("PASS render3d common presenter: completed frame, token/layout refusal, mid-frame revoke/death, desktop restoration, zero writes after revoke");
}
static void render3d_native_frame(void)
{
    struct ciuki_w32_display_args g=grant_args(); g.scale=1;
    g.surface=(struct ciuki_present_surface){640,480,2560,sizeof(scanout),CIUKI_PRESENT_XRGB8888};
    w32_display_call(&dt,&g); assert(!g.error);
    for (unsigned i=0;i<640*480;i++) native_frame[i]=0xff123456;
    struct ciuki_w32_render3d_args a={.context=1,.resource=2,.width=640,.height=480,.pitch=2560,
        .token=g.token,.generation=g.generation};
    unsigned before=writes,gpu=gpu_presents,methods=method_records;
    assert(!display_present_render3d((void *)1,game.pid,&a,native_frame,sizeof(native_frame)));
    assert(gpu_presents==gpu+1 && writes==before && !memcmp(scanout,native_frame,sizeof(scanout)));
    /* fx-q3native item 3: one record per lease names the present method. */
    assert(method_records==methods+1 && strstr(method_line,"[3d] present method=blit reason=render3d-scanout"));
    struct ciuki_w32_display_args shot=holder_args(&g,W32_DISPLAY_CAPTURE);shot.address=4;shot.count=sizeof(scanout);
    w32_display_call(&dt,&shot);assert(!shot.error && writes==before && gpu_presents==gpu+1);
    for(unsigned i=0;i<640*480;i++)assert(((uint32_t *)(user+4))[i]==0x123456);
    assert(!capture_pages && !pins && !dt.cleanup);
    a.token++; assert(display_present_render3d((void *)1,game.pid,&a,native_frame,sizeof(native_frame))==-EACCES);
    assert(gpu_presents==gpu+1 && writes==before); a.token--;
    /* f7-15: a GPU-resident frame (NULL pixels) uses only the direct path;
     * a passing presenter conflict is retried outside the lease lock. */
    busy_scanouts=3; uint64_t ticks=g_ticks;
    assert(!display_present_render3d((void *)1,game.pid,&a,0,sizeof(native_frame)));
    assert(gpu_presents==gpu+2 && writes==before && !busy_scanouts && g_ticks==ticks+3 && !frame_running);
    gamma.red[0]=257; /* nonidentity gamma retains the canonical CPU path */
    assert(display_present_render3d((void *)1,game.pid,&a,0,sizeof(native_frame))==-EOPNOTSUPP);
    assert(gpu_presents==gpu+2 && writes==before && !frame_running);
    assert(!display_present_render3d((void *)1,game.pid,&a,native_frame,sizeof(native_frame)));
    assert(gpu_presents==gpu+2 && writes>before && !frame_running);
    assert(method_records==methods+1); /* one record per lease */
    assert(display_present_revoke_kernel()==1); complete();
    /* A new lease whose program set a non-identity device ramp (Quake III's
     * overbright bits) names the CPU copy and its reason. */
    g=grant_args(); g.scale=1;
    g.surface=(struct ciuki_present_surface){640,480,2560,sizeof(scanout),CIUKI_PRESENT_XRGB8888};
    w32_display_call(&dt,&g); assert(!g.error);
    a.token=g.token; a.generation=g.generation; gamma.red[0]=257;
    assert(display_present_render3d((void *)1,game.pid,&a,0,sizeof(native_frame))==-EOPNOTSUPP);
    assert(method_records==methods+2 && strstr(method_line,"[3d] present method=copy reason=gamma") &&
        strstr(method_line,"error=-95"));
    assert(!display_present_render3d((void *)1,game.pid,&a,native_frame,sizeof(native_frame)));
    assert(method_records==methods+2);
    assert(display_present_revoke_kernel()==1); complete();
    puts("render3d lease scanout: authority before GPU, no CPU upload on native identity frame, GPU-resident direct-only call, 3 transient EBUSY retried, gamma -> read-back CPU path, stale token refusal PASS");
}
static void screenshot_tests(void)
{
    struct ciuki_w32_display_args a=grant_args();
    assert(!active);w32_display_call(&dt,&a);assert(!a.error);
    struct ciuki_w32_display_args q=holder_args(&a,W32_DISPLAY_CAPTURE);
    w32_display_call(&dt,&q);assert(q.error==EAGAIN);
    struct ciuki_w32_display_args f=holder_args(&a,W32_DISPLAY_FRAME);
    q=holder_args(&a,W32_DISPLAY_PALETTE);q.first=0x37;q.count=1;
    uint32_t colour=0x123456;memcpy(user,&colour,4);w32_display_call(&gt,&q);assert(!q.error);
    memset(user,0x37,64000);w32_display_call(&gt,&f);assert(!f.error);
    unsigned before=writes;
    q=holder_args(&a,W32_DISPLAY_CAPTURE);w32_display_call(&gt,&q);assert(q.error==EPERM);
    q=holder_args(&a,W32_DISPLAY_CAPTURE);q.token++;w32_display_call(&dt,&q);assert(q.error==EACCES);
    q=holder_args(&a,W32_DISPLAY_CAPTURE);w32_display_call(&dt,&q);
    assert(!q.error && q.surface.width==640 && q.surface.height==480 && q.surface.size==sizeof(scanout));
    q=holder_args(&a,W32_DISPLAY_CAPTURE);q.address=4;q.count=sizeof(scanout)-1;
    w32_display_call(&dt,&q);assert(q.error==ENOSPC);
    frame_running=true;q=holder_args(&a,W32_DISPLAY_CAPTURE);w32_display_call(&dt,&q);assert(q.error==EAGAIN);frame_running=false;
    q=holder_args(&a,W32_DISPLAY_CAPTURE);q.address=4;q.count=sizeof(scanout);
    w32_display_call(&dt,&q);assert(!q.error && !memcmp(user+4,scanout,sizeof(scanout)));
    assert(((uint32_t *)(user+4))[40*640]==0x123456 && ((uint32_t *)(user+4))[0]==0);
    assert(!pins && !capture_pages && !dt.cleanup && writes==before && active);
    struct fb_device saved=device;
    device.bpp=16;device.pitch=1280;device.red_size=5;device.red_pos=11;device.green_size=6;device.green_pos=5;device.blue_size=5;
    uint16_t *raw=(void *)scanout;raw[0]=0xf800;raw[1]=0x07e0;raw[2]=0x0400;raw[640*480-1]=0x001f;
    q=holder_args(&a,W32_DISPLAY_CAPTURE);q.address=4;q.count=sizeof(scanout);w32_display_call(&dt,&q);assert(!q.error);
    uint32_t *rgb=(void *)(user+4);assert(rgb[0]==0xff0000 && rgb[1]==0x00ff00 && rgb[2]==0x008200 && rgb[640*480-1]==0x0000ff);
    device=saved;
    allocation_fail=true;q=holder_args(&a,W32_DISPLAY_CAPTURE);q.address=4;q.count=sizeof(scanout);
    w32_display_call(&dt,&q);assert(q.error==ENOMEM && !pins && !capture_pages);allocation_fail=false;
    on_pin=revoke_now;q=holder_args(&a,W32_DISPLAY_CAPTURE);q.address=4;q.count=sizeof(scanout);
    w32_display_call(&dt,&q);assert(q.error==EPERM && !pins && !capture_pages && !active);
    revoked_writes=0;
    puts("PASS fx-keys2 completed-primary capture pixels, authority, stale token, first/busy frame, capacity, allocation and revoke cleanup");
}
static void process_owner_exit_tests(void)
{
    for (unsigned native_owner=0;native_owner<2;native_owner++)
        for (unsigned path=0;path<3;path++) {
            struct process *owner=native_owner ? &native : &game;
            struct ciuki_w32_display_args a=grant_args();a.pid=owner->pid;
            owner->state=PROC_LIVE;w32_display_call(&dt,&a);assert(!a.error && holder==owner->pid);
            owner->raw_exit=0;owner->status=path==0 ? 0 : path==1 ? SIGKILL : SIGSEGV;
            owner->fault_vector=path==2 ? 14 : 0;owner->state=PROC_STOPPING;
            display_present_process_exit(owner);display_present_process_exit(owner);
            assert(!active && !holder && !desktop_pid && !suspended);
            owner->state=PROC_LIVE;
            /* B uses the other personality and a distinct process identity. */
            a=grant_args();a.pid=native_owner ? game.pid : native.pid;
            w32_display_call(&dt,&a);assert(!a.error && active && holder==a.pid);
            assert(display_present_revoke_kernel()==1);complete();
        }
    game.status=native.status=0;game.fault_vector=native.fault_vector=0;
    puts("PASS fx-t23lease kernel owners: native/Win32 normal/kill/fault release, idempotent exit and another PID grants");
}
static void composition_tests(void)
{
    for (unsigned exit_path=0;exit_path<2;exit_path++) {
        uint16_t old_mode=device.mode_id;
        struct ciuki_w32_display_args a=grant_args(),q;
        w32_display_call(&dt,&a);assert(!a.error && active && suspended);
        unsigned modes=mode_calls;
        q=holder_args(&a,W32_DISPLAY_COMPOSE);q.first=1;
        assert(ciuki_w32_display_record_valid(&q));
        q.first=W32_DISPLAY_BLACK;assert(ciuki_w32_display_record_valid(&q));
        q.first=3;assert(!ciuki_w32_display_record_valid(&q));q.first=1;
        q.address=1;assert(!ciuki_w32_display_record_valid(&q));q.address=0;
        w32_display_call(&gt,&q);assert(q.error==EPERM && !composing);
        q=holder_args(&a,W32_DISPLAY_COMPOSE);q.first=1;q.token++;
        w32_display_call(&dt,&q);assert(q.error==EACCES && !composing);
        frame_running=true;q=holder_args(&a,W32_DISPLAY_COMPOSE);q.first=1;
        w32_display_call(&dt,&q);assert(q.error==EBUSY && !composing);frame_running=false;
        dac_loading=true;q=holder_args(&a,W32_DISPLAY_COMPOSE);q.first=1;
        w32_display_call(&dt,&q);assert(q.error==EBUSY && !composing);dac_loading=false;
        q=holder_args(&a,W32_DISPLAY_COMPOSE);q.first=1;w32_display_call(&dt,&q);
        assert(!q.error && composing && active && !suspended && mode_calls==modes);
        assert(!display_present_holder(game.pid) && !display_present_cursor_admit(desktop.pid,a.generation));
        q=holder_args(&a,W32_DISPLAY_FRAME);w32_display_call(&gt,&q);
        assert(q.error==EAGAIN && active); /* paused, still owns the tuple */
        g_ticks+=11000;display_present_poll();assert(active); /* no first-frame expiry while composed */
        suspend_busy=1;q=holder_args(&a,W32_DISPLAY_COMPOSE);w32_display_call(&dt,&q);
        assert(q.error==EBUSY && composing && !suspended && active);
        q=holder_args(&a,W32_DISPLAY_COMPOSE);w32_display_call(&dt,&q);
        assert(!q.error && !composing && suspended && active && mode_calls==modes);
        assert(display_present_holder(game.pid) && whole_frame && token==a.token && fb_generation==a.generation);
        q=holder_args(&a,W32_DISPLAY_FRAME);w32_display_call(&gt,&q);assert(!q.error);
        q=holder_args(&a,W32_DISPLAY_COMPOSE);q.first=1;w32_display_call(&dt,&q);assert(!q.error);
        if (exit_path) {
            game.state=PROC_STOPPING;display_present_process_exit(&game);game.state=PROC_LIVE;
        } else {
            suspend_busy=1;q=holder_args(&a,W32_DISPLAY_REVOKE);w32_display_call(&dt,&q);
            assert(q.error==EBUSY && restore_pending && composing && !suspended && !transfer && device.mode_id==0x111);
            q=holder_args(&a,W32_DISPLAY_REVOKE);w32_display_call(&dt,&q);assert(!q.error);
        }
        assert(!active && !composing && !suspended && device.mode_id==old_mode);complete();
    }
    puts("PASS fx-u13glerror presenter: authenticated/busy compose, paused frames, same-tuple resume, reset and process exit restore");
    struct fb_device old=device;
    for (unsigned indexed=0;indexed<2;indexed++) {
        if (indexed) {
            device.bpp=8;device.pitch=640;
            device.red_size=3;device.red_pos=5;device.green_size=3;device.green_pos=2;device.blue_size=2;device.blue_pos=0;
        }
        struct ciuki_w32_display_args a=grant_args(),q;
        w32_display_call(&dt,&a);assert(!a.error);
        if (indexed) palette[17]=0x123456;
        else {
            struct ciuki_present_gamma *ramp=(void *)(user+65000);
            for (unsigned i=0;i<256;i++) ramp->red[i]=ramp->green[i]=ramp->blue[i]=(uint16_t)((255-i)*257);
            q=holder_args(&a,W32_DISPLAY_GAMMA);q.address=65000;q.first=W32_DISPLAY_GAMMA_HARDWARE;
            w32_display_call(&gt,&q);assert(!q.error);
        }
        q=holder_args(&a,W32_DISPLAY_COMPOSE);q.first=1;w32_display_call(&dt,&q);assert(!q.error);
        if (indexed) assert(dac_shown[17]==dac_entry_shown(composed_palette+17*4,6));
        else assert(hw_gamma_bgr0[0]==0 && hw_gamma_bgr0[1020]==255);
        assert(display_present_drm_live(game.pid,a.token,a.generation)); /* reap keeps the context */
        q=holder_args(&a,W32_DISPLAY_COMPOSE);w32_display_call(&dt,&q);assert(!q.error);
        if (indexed) assert(composed_palette[17*4]==0x56 && composed_palette[17*4+1]==0x34 && composed_palette[17*4+2]==0x12);
        else assert(hw_gamma_bgr0[0]==255 && hw_gamma_bgr0[1020]==0);
        assert(display_present_revoke_kernel()==1);complete();
        device=old;
    }
    puts("PASS fx-u13glerror composition preserves indexed palette and hardware gamma; DRM context remains live");
    struct ciuki_w32_display_args a=grant_args(),q;
    w32_display_call(&dt,&a);assert(!a.error);
    on_pin=compose_at_pin;
    q=holder_args(&a,W32_DISPLAY_GAMMA);q.address=65000;q.first=W32_DISPLAY_GAMMA_HARDWARE;
    w32_display_call(&gt,&q);assert(q.error==EAGAIN && composing && !pins && !allocations);
    q=holder_args(&a,W32_DISPLAY_COMPOSE);q.first=1;w32_display_call(&dt,&q);assert(!q.error);
    desktop_reaped=true;grant_available=false;display_present_poll();
    assert(!active && !composing && !suspended && !restore_pending);
    desktop_reaped=false;grant_available=true;
    puts("PASS fx-u13glerror composed desktop death returns the orphaned mode without waiting on its inactive grant");
}
/* fx-gtad3d round 3 (item 2): T23 boot 187 ended GTA III's lease with a
 * revoke nobody asked for, ten seconds after the grant, no frame having
 * reached it: the first-frame deadline. The record names that cause; a
 * frame in time, and a composed lease, keep it. */
static void revoke_cause_tests(void)
{
    struct ciuki_w32_display_args a,q;
    unsigned before=revoke_causes;
    a=grant_args();w32_display_call(&dt,&a);assert(!a.error && active && awaiting_first_frame);
    g_ticks+=9999;display_present_poll();assert(active && revoke_causes==before);
    g_ticks+=2;display_present_poll();
    assert(!active && revoke_causes==before+1 && strstr(revoke_cause_line,"cause=first-frame") &&
           strstr(revoke_cause_line,"granted_ms=10001"));
    complete();
    /* A frame before the deadline: no revoke at the deadline. */
    a=grant_args();w32_display_call(&dt,&a);assert(!a.error && active);
    q=holder_args(&a,W32_DISPLAY_FRAME);w32_display_call(&gt,&q);assert(!q.error && !awaiting_first_frame);
    g_ticks+=20000;display_present_poll();assert(active && revoke_causes==before+1);
    q=holder_args(&a,W32_DISPLAY_REVOKE);w32_display_call(&dt,&q);assert(!q.error && !active);
    assert(revoke_causes==before+1);   /* a requested revoke is not the watchdog's */
    complete();
    /* The desktop gone: named as such. */
    a=grant_args();w32_display_call(&dt,&a);assert(!a.error && active);
    desktop_reaped=true;orphan_result=0;display_present_poll();desktop_reaped=false;
    assert(!active && revoke_causes==before+2 && strstr(revoke_cause_line,"cause=desktop-exit"));
    restore_attempts=0;complete();
    puts("PASS fx-gtad3d revoke cause: the watchdog names first-frame (10 s without a frame), desktop-exit; requested revokes and leases with a frame are not recorded");
}
int main(void)
{
    memset(user,1,sizeof(user));
    struct ciuki_w32_display_args a=grant_args();connected=false;w32_display_call(&dt,&a);assert(a.error==EPERM&&!mode_calls);connected=true;
    a=grant_args();w32_display_call(&gt,&a);assert(a.error==EPERM&&!mode_calls);
    a=grant_args();mode_fail=true;w32_display_call(&dt,&a);assert(a.error==EIO&&!active&&!suspended);
    a=grant_args();prepare_kill=true;w32_display_call(&dt,&a);assert(a.error==ESRCH&&!active&&!suspended&&!mode_prepares);game.state=PROC_LIVE;
    strcpy(g_boot.test_request,"f5:q3-lease-eio run=1234abcd");
    g_boot.test_request_len=sizeof("f5:q3-lease-eio run=1234abcd")-1;
    g_boot.flags=CBI_F_SMBIOS_QEMU|CBI_F_TEST_REQUEST;
    unsigned before_modes=mode_calls;
    for (unsigned i=0;i<3;i++) {
        a=grant_args();w32_display_call(&dt,&a);
        assert(a.error==EIO && !a.result && !a.token && !a.generation);
        assert(!active && !transfer && !suspended && !frame_running);
        assert(device.mode_id==0x118 && mode_calls==before_modes && !writes);
        display_present_poll();complete();
    }
    g_boot.flags=CBI_F_TEST_REQUEST;assert(!supervisor_interactive_test(&g_boot));
    g_boot.flags=CBI_F_SMBIOS_QEMU;assert(!supervisor_interactive_test(&g_boot));
    g_boot.flags=CBI_F_SMBIOS_QEMU|CBI_F_TEST_REQUEST;
    g_boot.test_request_len--;assert(!supervisor_interactive_test(&g_boot));
    g_boot.flags=0;
    puts("PASS fx-q3hang three EIO grants: rollback, desktop resumed, no held lock/frame, runtime QEMU-only fault gating");
    a=grant_args();a.scale=3;w32_display_call(&dt,&a);assert(a.error==EOPNOTSUPP&&!active&&!suspended&&device.mode_id==0x118);
    struct ciuki_display_info modes={.mode_count=3};
    modes.modes[0]=(struct ciuki_display_mode){.id=0x115,.width=800,.height=600,.bpp=16,.pitch=1600,.linear=1};
    modes.modes[1]=(struct ciuki_display_mode){.id=0x111,.width=640,.height=480,.bpp=16,.pitch=1280,.linear=1};
    modes.modes[2]=(struct ciuki_display_mode){.id=0x112,.width=640,.height=480,.bpp=32,.pitch=2560,.linear=1};
    struct ciuki_present_surface request={640,480,0,0,CIUKI_PRESENT_XRGB8888};
    assert(ciuki_present_choose_mode(&modes,&request)==2);
    request.width=320;request.height=240;request.format=CIUKI_PRESENT_INDEX8;
    assert(ciuki_present_choose_mode(&modes,&request)==1);
    request.height=200;assert(ciuki_present_choose_mode(&modes,&request)==1);
    request.width=1024;assert(ciuki_present_choose_mode(&modes,&request)==-ENODEV);
    modes.mode_count=CIUKI_DISPLAY_MAX_MODES;
    modes.modes[100]=(struct ciuki_display_mode){.id=0x160,.width=1024,.height=768,.bpp=8,.pitch=1024,.linear=1};
    request=(struct ciuki_present_surface){1024,768,0,0,CIUKI_PRESENT_INDEX8};
    assert(ciuki_present_choose_mode(&modes,&request)==100);
    modes.mode_count=CIUKI_DISPLAY_MAX_MODES+1;
    assert(ciuki_present_choose_mode(&modes,&request)==-ENODEV);
    {   /* fx-ddrawfix: scaled indexed guest prefers the direct-colour mode of the same size */
        struct ciuki_display_info m8={.mode_count=3};
        m8.modes[0]=(struct ciuki_display_mode){.id=0x101,.width=640,.height=480,.bpp=8,.pitch=640,.linear=1};
        m8.modes[1]=(struct ciuki_display_mode){.id=0x100,.width=640,.height=400,.bpp=8,.pitch=640,.linear=1};
        m8.modes[2]=(struct ciuki_display_mode){.id=0x111,.width=640,.height=480,.bpp=16,.pitch=1280,.linear=1};
        struct ciuki_present_surface q={320,200,0,0,CIUKI_PRESENT_INDEX8};
        assert(ciuki_present_choose_mode(&m8,&q)==2);
        m8.mode_count=2; assert(ciuki_present_choose_mode(&m8,&q)==1);
    }
    uint32_t last=0;
    for(unsigned schedule=0;schedule<9;schedule++){
        game.state=PROC_LIVE;revoked_writes=0;
        a=grant_args();w32_display_call(&dt,&a);assert(!a.error&&a.result&&a.token>last&&active&&suspended);last=a.token;
        struct ciuki_w32_display_args q=holder_args(&a,W32_DISPLAY_PALETTE);q.first=1;q.count=1;q.address=65000;
        uint32_t red=0xff0000;memcpy(user+65000,&red,4);w32_display_call(&gt,&q);assert(!q.error);
        q=holder_args(&a,W32_DISPLAY_FRAME);q.token--;unsigned before=writes;w32_display_call(&gt,&q);assert(q.error==EACCES&&writes==before);
        q=holder_args(&a,W32_DISPLAY_FRAME);
        if(schedule==0)on_pin=revoke_now;
        if(schedule==1)on_read=revoke_now;
        if(schedule==2)on_yield=revoke_now;
        if(schedule==3){next_frame=(g_ticks+17)*UINT64_C(1000000);on_sleep=revoke_now;}
        if(schedule==4)on_yield=die_now;
        if(schedule==5)pin_fail=true;
        if(schedule==6)allocation_fail=true;
        if(schedule==7)read_fail=true;
        w32_display_call(&gt,&q);
        if(schedule<5)assert(q.error==EACCES);
        if(schedule==5||schedule==7)assert(q.error==EFAULT);
        if(schedule==6)assert(!q.error); /* fx-swpresent: frames allocate nothing */
        if(schedule==8){assert(!q.error);assert(scanout[40*2560+2]==255&&scanout[0]==0);}
        pin_fail=allocation_fail=read_fail=false;
        if(active)assert(display_present_revoke_kernel()==1);
        unsigned after=writes;q=holder_args(&a,W32_DISPLAY_FRAME);w32_display_call(&gt,&q);assert(q.error==EACCES&&writes==after);
        assert(!suspended&&!active&&device.mode_id==0x118);complete();
    }
    game.state=PROC_LIVE;revoked_writes=0;a=grant_args();w32_display_call(&dt,&a);assert(!a.error);
    struct ciuki_w32_display_args q=holder_args(&a,W32_DISPLAY_REVOKE);q.pid=3;
    w32_display_call(&gt,&q);assert(q.error==EPERM&&active);
    q=holder_args(&a,W32_DISPLAY_REVOKE);q.token--;w32_display_call(&dt,&q);assert(q.error==EACCES&&active);
    q=holder_args(&a,W32_DISPLAY_REVOKE);w32_display_call(&dt,&q);assert(!q.error&&!active);
    complete();
    a=grant_args();w32_display_call(&dt,&a);assert(!a.error);
    g_ticks+=9999;display_present_poll();assert(active);
    g_ticks++;display_present_poll();assert(!active&&!suspended);complete();
    a=grant_args();w32_display_call(&dt,&a);assert(!a.error);
    connected=false;display_present_poll();assert(!active&&!suspended);connected=true;complete();
    a=grant_args();w32_display_call(&dt,&a);assert(!a.error);
    q=holder_args(&a,W32_DISPLAY_FRAME);unsigned prior=writes;grant_available=false;
    w32_display_call(&gt,&q);assert(q.error==EACCES&&writes==prior);grant_available=true;
    assert(display_present_revoke_kernel()==1);complete();
    /* f7-14: a native desktop client is granted the same lease through its
     * channel, presents XRGB frames and loses it when the channel closes. */
    a=grant_args();a.pid=native.pid;a.surface=(struct ciuki_present_surface){100,100,400,40000,CIUKI_PRESENT_XRGB8888};
    channel_open=false;w32_display_call(&dt,&a);assert(a.error==EPERM&&!active);channel_open=true;
    a=grant_args();a.pid=native.pid;a.surface=(struct ciuki_present_surface){100,100,400,40000,CIUKI_PRESENT_XRGB8888};
    w32_display_call(&dt,&a);assert(!a.error&&active&&suspended);
    q=holder_args(&a,W32_DISPLAY_FRAME);q.pid=native.pid;q.address=0;prior=writes;
    w32_display_call(&gt,&q);assert(q.error==EACCES&&writes==prior); /* the Win32 client is not the holder */
    q=holder_args(&a,W32_DISPLAY_FRAME);q.pid=native.pid;q.address=0;w32_display_call(&nt,&q);assert(!q.error&&q.result&&writes>prior);
    channel_open=false;display_present_poll();assert(!active&&!suspended);channel_open=true;complete();
    native_formats();hardware_gamma();race();render3d_frames();printf("PASS production lease: revoke at pin/read/copy/pacing, death, stale tokens, authority, mode failure/rollback, cleanup; writes=%u returns=%u\n",writes,returns);
    render3d_native_frame();
    screenshot_tests();
    process_owner_exit_tests();
    /* Persistent hardware refusal: the watchdog and desktop share one
     * three-attempt recovery budget. Neither a new lease nor old-token
     * frames may enter while restoration remains incomplete. */
    a=grant_args();w32_display_call(&dt,&a);assert(!a.error);
    transient_mode_error=-ETIMEDOUT;
    unsigned transient_start=mode_calls;
    for(unsigned i=0;i<5;i++) {
        q=holder_args(&a,W32_DISPLAY_REVOKE);w32_display_call(&dt,&q);
        assert(q.error==ETIMEDOUT && restore_pending && !active && suspended && !restore_attempts);
        assert(mode_calls==transient_start+i+1);
        g_ticks+=50;
    }
    transient_mode_error=0;
    q=holder_args(&a,W32_DISPLAY_REVOKE);w32_display_call(&dt,&q);
    assert(!q.error && !restore_pending && !suspended);
    complete();a=grant_args();w32_display_call(&dt,&a);assert(!a.error);
    puts("PASS fx-hlmode: five transient restore refusals retry without spending the hardware recovery budget");
    mode_fail_sticky=true;unsigned attempts=mode_calls;
    q=holder_args(&a,W32_DISPLAY_REVOKE);w32_display_call(&dt,&q);
    assert(q.error==EIO && mode_calls==attempts+1 && restore_pending && suspended);
    for(unsigned turn=0;turn<4000;turn++)display_present_poll();
    assert(mode_calls==attempts+1);
    g_ticks+=50;display_present_poll();assert(mode_calls==attempts+2);
    g_ticks+=100;display_present_poll();assert(mode_calls==attempts+3);
    for(unsigned turn=0;turn<4000;turn++){g_ticks++;display_present_poll();}
    assert(mode_calls==attempts+3 && display_present_active() && suspended && !active);
    q=holder_args(&a,W32_DISPLAY_FRAME);w32_display_call(&gt,&q);assert(q.error==EACCES);
    q=grant_args();w32_display_call(&dt,&q);assert(q.error==EBUSY);
    assert(display_present_revoke_kernel()==-EAGAIN && mode_calls==attempts+3 && recovery_calls==5);
    mode_fail_sticky=false; g_ticks+=1000; display_present_poll();
    assert(!display_present_active() && !suspended && recovery_calls==6);
    complete();
    puts("PASS fx-displayfallback: three shared restore attempts, bounded recovery cadence, invalid frames fenced, late writer completion resumes desktop");
    /* fx-q3front: Ctrl+Alt+Delete (keyboard IRQ count) ends a full-screen
     * lease at the display worker's next poll, through the kernel return. */
    a=grant_args();w32_display_call(&dt,&a);assert(!a.error && active);
    unsigned returns_before=kernel_returns;
    display_present_poll();assert(active && kernel_returns==returns_before);
    display_present_attention();display_present_poll();
    assert(!active && !display_present_active() && !suspended && kernel_returns==returns_before+1);
    display_present_poll();assert(kernel_returns==returns_before+1);
    complete();
    puts("PASS fx-q3front: secure attention revokes the full-screen lease from the display worker");
    /* fx-ddraw8: the holder faults (its process stays live behind the crash
     * dialog): the next poll returns the lease. Another PID's fault, or one
     * recorded with no lease, changes nothing and is not kept. */
    a=grant_args();w32_display_call(&dt,&a);assert(!a.error && active);
    returns_before=kernel_returns;
    display_present_holder_fault(game.pid+100);display_present_poll();assert(active);
    display_present_holder_fault(game.pid);assert(active && game.state==PROC_LIVE);
    display_present_poll();
    assert(!active && !display_present_active() && !suspended && kernel_returns==returns_before+1);
    display_present_holder_fault(game.pid);display_present_poll();assert(kernel_returns==returns_before+1);
    complete();
    a=grant_args();w32_display_call(&dt,&a);assert(!a.error && active);
    display_present_poll();assert(active);
    assert(display_present_revoke_kernel()==1);complete();
    puts("PASS fx-ddraw8: a faulted lease holder (process still live behind its crash dialog) loses the lease at the next poll");
    revoke_cause_tests();
    orphan_tests();
    composition_tests();
    return 0;
}
#ifdef DESKTOP_ADAPTER_FIXTURE
/* Export the very same f5-08 fixture to the desktop translation units. */
uint32_t desk_w32_record(void *record,uint32_t bytes)
{
    assert(bytes==sizeof(struct ciuki_w32_display_args));struct ciuki_w32_display_args *a=record;
    if(a->action==W32_DISPLAY_FRAME){
        assert(a->address && a->address>sizeof(user));memcpy(user,(const void *)(uintptr_t)a->address,64000);a->address=0;
        return w32_display_call(&gt,a);
    }
    return w32_display_call(&dt,a);
}
int presenter_desktop_info(int fd,struct ciuki_framebuffer_info *out)
{(void)fd;if(suspended)return -EBUSY;*out=(struct ciuki_framebuffer_info){.generation=device.generation,.width=800,.height=600};return 0;}
void presenter_adapter_init(void)
{assert(!active);game.pid=42;game.state=PROC_LIVE;connected=grant_available=true;revoked_writes=0;}
void presenter_adapter_failure(int kind)
{if(kind==1)mode_fail=true;else if(kind==2)connected=false;}
void presenter_adapter_advance(unsigned ms){g_ticks+=ms;}
unsigned presenter_adapter_mode_calls(void){return mode_calls;}
int presenter_adapter_suspended(void){return suspended;}
void presenter_adapter_timeout(void){g_ticks+=10000;display_present_poll();}
void presenter_adapter_frame(void)
{
    struct ciuki_w32_display_args a={.action=W32_DISPLAY_FRAME,.token=token,.generation=fb_generation};
    w32_display_call(&gt,&a);assert(!a.error && !awaiting_first_frame);
}
#endif
#ifdef MESA_PRESENT_FIXTURE
/* Real WGL/Mesa uses this production lease controller; only mode/MMIO and
 * process/user-memory services above are host seams. */
void mesa_presenter_begin(uint32_t *out_token,uint32_t *out_generation)
{
    assert(!active); game.pid=10; game.state=PROC_LIVE;
    device.generation=*out_generation;
    struct ciuki_w32_display_args a={.action=W32_DISPLAY_GRANT,.pid=10,.mode=device.mode_id,.scale=1,
        .surface={640,480,2560,sizeof(scanout),CIUKI_PRESENT_XRGB8888}};
    w32_display_call(&dt,&a); assert(!a.error && active);
    *out_token=a.token; *out_generation=a.generation;
}
void mesa_presenter_compose(int pause)
{
    struct ciuki_w32_display_args a={.action=W32_DISPLAY_COMPOSE,.pid=10,.token=token,
        .generation=fb_generation,.first=(uint32_t)pause};
    w32_display_call(&dt,&a); assert(!a.error && composing==!!pause);
}
int mesa_presenter_control(void *opaque,struct ciuki_w32_render3d_args *a,void *data,
    int (*dispatch)(void *,uint32_t,struct ciuki_w32_render3d_args *,void *,uint32_t,const struct fb_device *))
{ return display_present_drm_control(opaque,10,a,data,a->bytes,dispatch); }
void mesa_presenter_end(void)
{ assert(display_present_revoke_kernel()==1); complete(); }
/* A real transition (transfer) or DRM frame (frame_running) stops outside
 * lease_lock. CLOSE must observe the transient refusal before it can finish. */
static pthread_mutex_t mesa_block_lock=PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t mesa_block_changed=PTHREAD_COND_INITIALIZER;
static pthread_t mesa_block_thread;
static int mesa_block_enabled,mesa_block_frame,mesa_block_entered,mesa_block_release;
static void mesa_block_wait(void)
{
    assert(!pthread_mutex_lock(&mesa_block_lock));
    mesa_block_entered=1; assert(!pthread_cond_broadcast(&mesa_block_changed));
    while(!mesa_block_release) assert(!pthread_cond_wait(&mesa_block_changed,&mesa_block_lock));
    assert(!pthread_mutex_unlock(&mesa_block_lock));
}
static void mesa_block_transition(void)
{ if(mesa_block_enabled && !mesa_block_frame) mesa_block_wait(); }
static int mesa_block_dispatch(void *p,uint32_t pid,struct ciuki_w32_render3d_args *a,void *data,uint32_t bytes,const struct fb_device *fb)
{ (void)p;(void)pid;(void)a;(void)data;(void)bytes;(void)fb; mesa_block_wait(); return 0; }
static void *mesa_block_run(void *p)
{
    (void)p;
    if(!mesa_block_frame) mesa_presenter_compose(1);
    else {
        struct ciuki_w32_render3d_args a={.kind=CIUKI_DRM_AGES,.token=token,
            .generation=fb_generation,.width=640,.height=480};
        assert(!mesa_presenter_control(NULL,&a,NULL,mesa_block_dispatch));
    }
    return NULL;
}
void mesa_presenter_block_begin(int frame)
{
    mesa_block_enabled=1; mesa_block_frame=frame; mesa_block_entered=mesa_block_release=0;
    assert(!pthread_create(&mesa_block_thread,NULL,mesa_block_run,NULL));
    assert(!pthread_mutex_lock(&mesa_block_lock));
    while(!mesa_block_entered) assert(!pthread_cond_wait(&mesa_block_changed,&mesa_block_lock));
    assert(!pthread_mutex_unlock(&mesa_block_lock));
}
void mesa_presenter_close_refused(int error)
{
    assert(error==(mesa_block_frame ? -EBUSY : -EAGAIN));
    assert(!pthread_mutex_lock(&mesa_block_lock));
    assert(mesa_block_entered && !mesa_block_release);
    mesa_block_release=1; assert(!pthread_cond_broadcast(&mesa_block_changed));
    assert(!pthread_mutex_unlock(&mesa_block_lock));
    assert(!pthread_join(mesa_block_thread,NULL)); mesa_block_enabled=0;
}
#endif
