/* Complete Mesa 7.11.2 frontend/driver against the existing DDX's module.
 * Kept outside the X server vocabulary. SPDX-License-Identifier: MIT */
#define USE_MGL_NAMESPACE 1
#define _GNU_SOURCE 1
#define __user
#define GL_GLEXT_PROTOTYPES
#include <GL/gl.h>
#include <GL/glext.h>
#include "ciuki_mesa.h"
#include "dri_platform.h"
#include "via_context.h"
#include "main/context.h"
#include <pthread.h>
#include <time.h>
#include <errno.h>
#include <ciuki/abi.h>
#include "via_drm_replay.h"
#undef NDEBUG
#include <assert.h>
#include <stdlib.h>
#include <string.h>
static struct cm_context *context;
static void *shadow,*aperture;
static unsigned width,height;
static struct cm_display client_display;
static pthread_t lock_thread;
static unsigned lock_attempts,lock_acquired;
static struct via_context *waiting_context;
static unsigned holder_release,holder_done,holder_sleeps;
/* fx-chromerec Part 7: transient refusals injected into the holder's own
 * DRM_IOCTL_UNLOCK; the SDK must retry them like a contended acquire. */
static unsigned unlock_refusals,unlock_attempts;
static void *lock_holder(void *arg)
{
    struct via_context *v=arg;
    LOCK_HARDWARE(v);
    __atomic_store_n(&lock_acquired,1,__ATOMIC_RELEASE);
    while(!__atomic_load_n(&holder_release,__ATOMIC_ACQUIRE)) {
        struct timespec delay={.tv_nsec=1000000};nanosleep(&delay,NULL);
    }
    UNLOCK_HARDWARE(v);
    __atomic_store_n(&holder_done,1,__ATOMIC_RELEASE);
    return NULL;
}
void chrome_mesa_holder_start(void)
{
    assert(!waiting_context);
    waiting_context=VIA_CONTEXT(_mesa_get_current_context());assert(waiting_context);
    lock_acquired=holder_release=holder_done=holder_sleeps=0;
    assert(!pthread_create(&lock_thread,NULL,lock_holder,waiting_context));
    for(unsigned i=0;i<1000 && !__atomic_load_n(&lock_acquired,__ATOMIC_ACQUIRE);i++) {
        struct timespec delay={.tv_nsec=1000000};nanosleep(&delay,NULL);
    }
    assert(lock_acquired);
}
void chrome_mesa_holder_yield(void)
{
    assert(waiting_context);
    if (!(__atomic_load_n(&waiting_context->driHwLock->lock,__ATOMIC_ACQUIRE)&DRM_LOCK_CONT)) return;
    uc_replay_sleep_hook(NULL);
    holder_sleeps++;
    __atomic_store_n(&holder_release,1,__ATOMIC_RELEASE);
    for(unsigned i=0;i<1000 && !__atomic_load_n(&holder_done,__ATOMIC_ACQUIRE);i++) {
        struct timespec delay={.tv_nsec=1000000};nanosleep(&delay,NULL);
    }
    assert(holder_done);
}
void chrome_mesa_holder_finish(void)
{
    __atomic_store_n(&holder_release,1,__ATOMIC_RELEASE);
    assert(!pthread_join(lock_thread,NULL));waiting_context=NULL;
}
static int command(void *ctx,unsigned op,void *data,size_t bytes)
{
    (void)ctx;
    if(op==DRM_IOCTL_LOCK) __atomic_add_fetch(&lock_attempts,1,__ATOMIC_RELEASE);
    if(op==DRM_IOCTL_UNLOCK) {
        unlock_attempts++;
        if(unlock_refusals) return unlock_refusals--&1?-EAGAIN:-EBUSY;
    }
    return uc_replay_command(op,data,bytes);
}
static void *lock_waiter(void *arg)
{
    struct via_context *v=arg;
    LOCK_HARDWARE(v); /* Actual Mesa fast CAS -> viaGetLock -> SDK drmGetLock. */
    assert(v->sarea->ctxOwner==v->hHWContext && v->newEmitState==~0u);
    __atomic_store_n(&lock_acquired,1,__ATOMIC_RELEASE);
    UNLOCK_HARDWARE(v);
    return NULL;
}
void chrome_mesa_lock_start(void)
{
    assert(!waiting_context);
    waiting_context=VIA_CONTEXT(_mesa_get_current_context());assert(waiting_context);
    drm_ctx_t kernel={0};assert(!uc_replay_command(DRM_IOCTL_ADD_CTX,&kernel,sizeof(kernel)));
    assert(waiting_context->hHWContext==kernel.handle && kernel.handle!=1);
    lock_attempts=lock_acquired=0;
    assert(!pthread_create(&lock_thread,NULL,lock_waiter,waiting_context));
    for(unsigned i=0;i<1000 && !__atomic_load_n(&lock_attempts,__ATOMIC_ACQUIRE);i++) {
        struct timespec delay={.tv_nsec=1000000};nanosleep(&delay,NULL);
    }
    assert(__atomic_load_n(&lock_attempts,__ATOMIC_ACQUIRE));
    assert(!__atomic_load_n(&lock_acquired,__ATOMIC_ACQUIRE));
}
void chrome_mesa_lock_pending(void)
{ assert(waiting_context && !__atomic_load_n(&lock_acquired,__ATOMIC_ACQUIRE)); }
void chrome_mesa_lock_finish(void)
{
    assert(waiting_context && !pthread_join(lock_thread,NULL));waiting_context=NULL;
    assert(lock_acquired);
    puts("r2 SDK LOCK_HARDWARE acquired only after recovery unlock PASS");
}
/* fx-chromerec Part 7, r4 finding 1: the live Mesa context takes the lock
 * on the userspace fast path, a waiter publishes CONT, and the original
 * UNLOCK_HARDWARE (libdrm DRM_UNLOCK, whose drmUnlock result Mesa ignores)
 * falls to the kernel. Two transient refusals of that release (-EAGAIN,
 * -EBUSY) must be retried by SDK drmUnlock until the word is the holder's
 * context again; a single attempt would leave the lock held for ever. */
void chrome_mesa_unlock_retry(void)
{
    struct via_context *v=VIA_CONTEXT(_mesa_get_current_context());assert(v && context);
    volatile unsigned *word=&v->driHwLock->lock;
    LOCK_HARDWARE(v);
    assert(*word==(DRM_LOCK_HELD|v->hHWContext));
    __atomic_or_fetch(word,DRM_LOCK_CONT,__ATOMIC_ACQ_REL);
    unlock_refusals=2;unlock_attempts=0;
    UNLOCK_HARDWARE(v);
    assert(!unlock_refusals && unlock_attempts==3 && *word==v->hHWContext);
    unlock_attempts=0;
    puts("chromerec r4 finding 1: Mesa UNLOCK_HARDWARE with CONT published; SDK drmUnlock retried -EAGAIN and -EBUSY, word back to the holder's context PASS");
}
void chrome_mesa_begin(struct uc_via_device *device,const struct uc_mesa_config *c)
{
    assert(device && !context);uc_replay_client_open(c);
    shadow=calloc(1,8u<<20);aperture=calloc(1,8192u*c->height*5);assert(shadow && aperture);
    struct cm_display d={.driver=5,.chipset=c->chipset,.width=c->width,.height=c->height,
        .color_bits=c->color_bits,.depth_bits=c->depth_bits,.double_buffer=1,
        .alpha_bits=c->color_bits==32?8:0,.stencil_bits=c->depth_bits==24?8:0,
        .front=c->front,.back=c->back,.depth=c->depth,.color_pitch=c->color_pitch,.depth_pitch=c->depth_pitch,
        .texture=c->texture,.texture_bytes=c->texture_bytes,.framebuffer=shadow,.framebuffer_bytes=8u<<20,
        .aperture=aperture,.aperture_bytes=8192u*c->height*5,.aperture_pitch=8192,.ioctl=command};
    client_display=d;context=cm_create(&d,NULL);assert(context);width=c->width;height=c->height;
}
void chrome_mesa_draw(void)
{
    assert(context);glViewport(0,0,width,height);glEnable(GL_DEPTH_TEST);glDepthFunc(GL_LEQUAL);
    glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
    glBegin(GL_TRIANGLES);glColor4f(1,.5,.25,1);
    glVertex3f(-.5,-.5,0);glVertex3f(.5,-.5,0);glVertex3f(-.5,.5,0);glEnd();glFinish();
    assert(glGetError()==GL_NO_ERROR);
    struct cm_cost cost;cm_get_cost(context,&cost);
    assert(!cost.error && !cost.fallback_mask && !cost.software_spans && cost.draws && cost.submissions);
    assert(!cm_swap(context));
}
void chrome_mesa_end(void)
{
    struct via_context *v=VIA_CONTEXT(_mesa_get_current_context());assert(v);
    volatile unsigned *word=&v->driHwLock->lock;
    assert(context);cm_destroy(context);context=NULL;
    /* A killed process does not run Mesa destructors. After releasing this
     * fixture's userspace allocations, take the production SDK slow lock on
     * the same real client file, then run its kernel process-exit close. */
    struct cm_dri_device platform={.display=&client_display,.command=command,
        .lock=word,.kernel_lock=1};
    int fd=cm_dri_open(&platform);assert(fd>=0);
    drm_ctx_t kernel={0};assert(!uc_replay_command(DRM_IOCTL_ADD_CTX,&kernel,sizeof(kernel)));
    assert(!drmGetLock(fd,kernel.handle,0) && (*word&DRM_LOCK_HELD));
    uc_replay_client_close();cm_dri_close(fd);
    assert(!(*word&DRM_LOCK_HELD));
    free(shadow);free(aperture);shadow=aperture=NULL;
}
void chrome_mesa_prepare_loss(void)
{
    assert(context);cm_destroy(context);context=NULL;
}
void chrome_mesa_lost_end(void)
{
    assert(!context); /* original DRM file survives logical-context teardown */
    uc_replay_client_close();
    free(shadow);free(aperture);shadow=aperture=NULL;
}
