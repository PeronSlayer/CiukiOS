/* SPDX-License-Identifier: MIT
 * Production WGL stdcall front end -> shared Mesa -> copied DRM -> verifier.
 * Display lease and actual MMIO are mocked; no hardware timing is inferred. */
#include "sdk/win32/opengl32/internal.h"
#include "sdk/win32/opengl32/mesa.h"
#undef NDEBUG
#include <assert.h>
#include <ciuki/w32_diagnostics.h>
#include <ciuki/present_abi.h>
#define GL_TEXTURE1_ARB (GL_TEXTURE0_ARB+1)
#include "tests/host/win32/gdi32/support.h"
#include "mesa_unichrome_mock.h"
#include "src/kernel/drivers/video/drm/drm.h"
#include "src/kernel/drivers/video/render3d.h"
#include <ciuki/fbdev.h>
#include "tests/host/drm_transport_model.h" 
#include "src/kernel/drivers/video/drm/shared_map.h"
#include "tests/host/drm_shared_map_host.h"
#include <pthread.h>
#include <time.h>
#include "drm_sarea.h" /* fx-chromefin part 16: the loader's SAREA layout */
/* fx-chromefin part 14: the lost-device records (opengl32 mesa.c follow). */
static unsigned lost_records,rebound_records;
static void lost_diag(const char *line) {
    if(!strncmp(line,"[gl] mesa phase=lost ",21)) lost_records++;
    if(!strncmp(line,"[gl] mesa phase=rebound ",24)) rebound_records++;
}
#define WINDOW_MODEL_DIAG_HOOK lost_diag
#include "mesa_window_refusal.h" /* fx-d3dsav round 5 */
static struct {
    struct uc_mock gpu;
    struct render3d_service *service;
    unsigned uploads,uploaded,reads,presents,opens,closes;
    unsigned token,generation;
    int qualified,no_lease;
    unsigned bpp,queries;   /* fx-gpuhist round 25: the desktop depth (32, or 16 in the desktop16 run) */
    HDC dc;
    unsigned char *texture;
    /* fx-chromefin part 16: the pause (EAGAIN answers to this many CONTROL
     * requests, as display_present_drm_control's admission while the lease
     * composes), the error the first UPLOAD after the next OPEN answers (the
     * reopen's replay), the texture offset the next OPEN answers in excess
     * (another layout on the same tuple), the requests that reached the
     * kernel, and the copied module's live ALLOCMEM blocks. */
    unsigned pause_controls,requests,allocmems;
    int arm_replay_error,transfer_error;unsigned replay_errors;
    uint32_t open_texture_shift;
    struct uc_block { uint32_t index,size,offset; } blocks[64];
    unsigned live_blocks;uint64_t live_bytes;
    /* fx-chromefin part 17 (review r8): pause_freemem: EAGAIN answers to this
     * many FREEMEM controls (admission refuses before the dispatch);
     * composing: the lease composes, every CONTROL and AGES answers EAGAIN
     * (display_present.c admission); unmap_eacces: the next UNMAP runs and is
     * then answered EACCES (display_present_drm_control checks the lease
     * again after the dispatch and finds it no longer valid); freemems: the
     * FREEMEMs the kernel served. */
    unsigned pause_freemem,freemem_pauses,composed_refusals,freemems,freemem_refused;
    /* FREEMEMs the kernel served for one block (its index and size: the
     * kernel's idr_alloc gives a freed index to the next block, e.g. Mesa's
     * 512 KiB viaIsTexMemLow probe). */
    uint32_t watch_index,watch_size;unsigned watch_frees;
    int composing,unmap_eacces;unsigned unmap_refused,unmap_requests;
    /* The production SAREA path (drm/shared_map.c): MAP/UNMAP answered by
     * the current client's record, as unichrome/mesa_owner.c client_wire. */
    int shared_map;
    struct drm_shared_map *sarea_map;
    /* fx-recland: the module file's DRM core requests (module_core); the
     * master's context, how many more LOCKs find it holding the word before
     * it frees it, and the LOCKs answered EAGAIN for another holder. */
    unsigned kernel_contexts,kernel_locks,kernel_unlocks;
    uint32_t master_context;unsigned master_holds,lock_contended;
    /* fx-recland Part 2: the last ADD_CTX answer and granted LOCK's context,
     * the resume's AGES requests (sdk/mesa/device.c resume), and open_busy:
     * every OPEN answers EBUSY (a lease still activating: the device stays
     * lost, cm_device_follow returns 0). */
    uint32_t add_ctx_answer,lock_context;unsigned ages;int open_busy;
} model;
static void track_blocks(unsigned command,const uint32_t *w) {
    if(command==DRM_VIA_ALLOCMEM) {
        assert(model.live_blocks<64);
        model.blocks[model.live_blocks].index=w[2];model.blocks[model.live_blocks].size=w[1];
        model.blocks[model.live_blocks].offset=w[3];
        model.live_blocks++;model.live_bytes+=w[1];
        if(w[1]!=512u*1024u) model.allocmems++;   /* not via_tex.c viaIsTexMemLow's probe (allocated, freed at once) */
    } else if(command==DRM_VIA_FREEMEM) {
        model.freemems++;
        for(unsigned i=0;i<model.live_blocks;i++) if(model.blocks[i].index==w[2]) {
            if(model.watch_index && w[2]==model.watch_index && model.blocks[i].size==model.watch_size) model.watch_frees++;
            model.live_bytes-=model.blocks[i].size;model.blocks[i]=model.blocks[--model.live_blocks];return;
        }
        assert(!"FREEMEM of an index the client does not hold");
    }
}
static int map_control(unsigned command,void *record,uint32_t bytes) {
    if(!model.sarea_map) model.sarea_map=drm_shared_map_create(SHM_HOST_SAREA,8192);
    if(!model.sarea_map) return -ENOMEM;
    return drm_shared_map_control(model.sarea_map,drm_client_pid(model.service),command,record,bytes);
}
/* fx-recland: a client with a mapped SAREA holds a VIA module file
 * (unichrome/mesa_owner.c client_wire maps only for m->file), and that
 * file's uc_via_wire answers fx-chromerec Part 7's three DRM core requests
 * (via_drm/module.c): ADD_CTX returns the file's one context, LOCK and
 * UNLOCK take and free the hardware lock word of the module's SAREA
 * (uc_via_native_lock/unlock; _DRM_LOCK_HELD 0x80000000, _DRM_LOCK_CONT
 * 0x40000000). The loader sends them on a mapped SAREA
 * (sdk/mesa/drivers/unichrome/unichrome.c, dri_platform.c kernel_lock). */
static int module_core(unsigned command,void *record,uint32_t bytes) {
    if(!record || bytes!=8) return -EINVAL;
    uint32_t w[2];memcpy(w,record,sizeof(w));
    volatile uint32_t *lock=(volatile uint32_t *)(void *)shm_host_frame(SHM_HOST_SAREA_FRAME);
    uint32_t context=model.opens;   /* one context per file open */
    if(command==DRM_IOCTL_ADD_CTX) {
        if(w[1]) return -EINVAL;
        w[0]=context;memcpy(record,w,sizeof(w));model.kernel_contexts++;model.add_ctx_answer=context;return 0;
    }
    if(w[0]!=context) return -EINVAL;
    if(command==DRM_IOCTL_LOCK) {
        /* fx-recland Part 2: the word's updates are atomic, as the module's
         * (a holder of another thread frees it meanwhile). A non-master
         * caller never sleeps in the module: while any context holds the
         * word (its own identity too) it publishes _DRM_LOCK_CONT and
         * answers EAGAIN (uc_via_native_lock). CONT goes only on a held
         * word, compare-and-swap, as Linux v6.1.100 drm_lock.c:66-76
         * drm_lock_take. The master frees it after master_holds such
         * answers (drm_legacy_lock_free: its context stays, unheld). */
        for(;;) {
            uint32_t old=__atomic_load_n(lock,__ATOMIC_ACQUIRE);
            if(old&0x80000000u) {
                if(model.master_context && (old&~0xc0000000u)==model.master_context && !model.master_holds) {
                    (void)__atomic_compare_exchange_n(lock,&old,model.master_context,0,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE);
                    continue;
                }
                if(!__atomic_compare_exchange_n(lock,&old,old|0x40000000u,0,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE)) continue;
                if(model.master_holds) model.master_holds--;
                model.lock_contended++;assert(model.lock_contended<100000);return -EAGAIN;
            }
            if(__atomic_compare_exchange_n(lock,&old,0x80000000u|context,0,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE)) break;
        }
        model.kernel_locks++;model.lock_context=w[0];return 0;
    }
    /* uc_via_native_unlock: only the holder's word (CONT ignored), back to
     * its context, unheld; a racing CONT publication retried once. */
    if(w[1]) return -EINVAL;
    for(unsigned attempt=0;attempt<2;attempt++) {
        uint32_t old=__atomic_load_n(lock,__ATOMIC_ACQUIRE);
        if((old&~0x40000000u)!=(0x80000000u|context)) return -EINVAL;
        if(__atomic_compare_exchange_n(lock,&old,context,0,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE)) {
            model.kernel_unlocks++;return 0;
        }
    }
    return -EAGAIN;
}
static int is_core(unsigned command) {
    return command==DRM_IOCTL_ADD_CTX || command==DRM_IOCTL_LOCK || command==DRM_IOCTL_UNLOCK;
}
static uint32_t control_out(uint32_t command,const void *record,uint32_t bytes) {
    if(model.shared_map && is_core(command)) return bytes==8 ? 8u : 0u;   /* the module's copied reply */
    if(command==CIUKI_DRM_IOCTL_MAP) return bytes==sizeof(struct ciuki_drm_map) ? bytes : 0;   /* as mesa_owner.c */
    return uc_mesa_reply_bytes(command,record,bytes);
}
static const struct ciuki_w32_compat empty_compat;
const struct ciuki_w32_compat *w32_shim_current(void) { return &empty_compat; }
int w32_strcmp(const char *a,const char *b) { return strcmp(a,b); }
void w32_diag(const char *event,const char *module,const char *detail) { (void)event;(void)module;(void)detail; }
#include "mesa_caps_extent.h" /* fx-gtad3d */
BOOL w32_user_gl_target(DWORD dc,DWORD *v) { if (caps_extent_target(dc, v)) return 1;
    if(dc!=model.dc) return 0;
    v[0]=640;v[1]=480;v[2]=7;v[3]=!window_model.on;return 1;
}
BOOL w32_user_gl_damage(DWORD dc) { if (window_model.on && dc == model.dc) window_model.damage++; return dc == model.dc; }
BOOL w32_user_display_mode(DWORD *v) { v[0]=640;v[1]=480;v[2]=model.bpp;return 1; }
extern DWORD W32API w32_gdi_gamma_presenter(BOOL);
/* q3gl16: USER's real lease tuple (8 words, surface format last). */
#include <w32/display_lease.h>
#include "mesa_open_sequence.h" /* fx-i740 round 6 */
int32_t w32_user_display_lease(uintptr_t window,DWORD w,DWORD h,DWORD bpp,struct dd_lease *l) {
    assert(window==7); *l=(struct dd_lease){!model.no_lease,model.token,model.generation,w,h,bpp,w*(bpp/8),bpp==32?1u:bpp==16?2u:4u /* CIUKI_PRESENT_* */};return 0;
}
void w32_user_display_release(uintptr_t window) { assert(window==7); }
int32_t gl_host_display_frame(struct ciuki_w32_display_args *a,const void *p) { (void)p;a->result=1;return 0; }
static bool qualified(void *ctx,uint32_t generation) { (void)ctx;return model.qualified && generation==model.generation; }
static int open_device(struct render3d_service *s,const struct ciuki_w32_render3d_args *a,struct ciuki_drm_info *i,void **p) {
    (void)s; assert(a->format==model.bpp && (a->levels==16 || a->levels==24));
    struct uc_mesa_config c=uc_layout();
    c.depth_bits=a->levels;c.depth_pitch=a->levels==16?1280:2560;
    /* fx-gpuhist round 25: the kernel owner's 16-bit layout (unichrome/mesa_owner.c: (640 * 2 + 31) & ~31). */
    if(model.bpp==16) { c.color_bits=16;c.color_pitch=1280; }
    if(a->kind==CIUKI_DRM_QUERY) {
        /* The capability QUERY (opengl32's 16-bit window branch names the family by it): no device, as mesa_owner.c;
         * fx-i740 round 6: also opengl32's first-device preselect QUERY, which plans the layout only).
         * fx-gtad3d: the layout open_device plans, at the requested extent and refused above the mode, as
         * unichrome/mesa_owner.c open_device answers a QUERY; WineD3D's capability context (Mesa device.c
         * cm_device_probe) builds its read-only screen from it. */
        if(!a->width || !a->height || a->width>640 || a->height>480) return -EOPNOTSUPP;
        *i=(struct ciuki_drm_info){.version=CIUKI_DRM_VERSION,.driver=5,.chipset=c.chipset,.generation=model.generation,
            .width=a->width,.height=a->height,.color_bits=c.color_bits,.depth_bits=c.depth_bits,.heap_first=c.heap_first,
            .heap_bytes=c.heap_bytes,.front=c.front,.back=c.back,.depth=c.depth,.color_pitch=c.color_pitch,
            .depth_pitch=c.depth_pitch,.texture=c.texture,.texture_bytes=c.texture_bytes,.aperture_pitch=8192};
        model.queries++;*p=NULL;return 0;
    }
    struct uc_mesa_host h={&model.gpu,uc_allocate,uc_deallocate,uc_submit};
    model.gpu.drm=uc_mesa_create(&h,&c); assert(model.gpu.drm);model.gpu.units=1;
    *i=(struct ciuki_drm_info){.version=CIUKI_DRM_VERSION,.driver=5,.chipset=c.chipset,.generation=model.generation,
        .width=640,.height=480,.color_bits=c.color_bits,.depth_bits=c.depth_bits,.heap_first=c.heap_first,.heap_bytes=c.heap_bytes,
        .front=c.front,.back=c.back,.depth=c.depth,.color_pitch=c.color_pitch,.depth_pitch=c.depth_pitch,
        .texture=c.texture+model.open_texture_shift,.texture_bytes=c.texture_bytes,.aperture_pitch=8192};
    if(model.arm_replay_error) { model.transfer_error=model.arm_replay_error;model.arm_replay_error=0; }
    model.live_blocks=0;model.live_bytes=0;   /* a new client: its own allocator */
    model.opens++; *p=&model.gpu;return 0;
}
static int close_device(void *p) {
    struct uc_mock *m=p;
    /* As unichrome/mesa_owner.c close_device: the client's SAREA record
     * first (a view its live process holds alone is revoked to zero pages). */
    if(model.sarea_map) { int e=drm_shared_map_close(model.sarea_map);if(e) return e;model.sarea_map=NULL; }
    uc_mesa_destroy(m->drm);m->drm=0;model.closes++;model.live_blocks=0;model.live_bytes=0;return 0;
}
static int command(void *p,struct ciuki_w32_render3d_args *a,void *data,uint32_t bytes) {
    struct uc_mock *m=p;
    if(model.shared_map && (a->resource==CIUKI_DRM_IOCTL_MAP || a->resource==CIUKI_DRM_IOCTL_UNMAP))
        return map_control(a->resource,data,bytes);
    if(model.shared_map && is_core(a->resource)) return module_core(a->resource,data,bytes);
    int e=uc_mesa_wire(m->drm,a->resource,data,bytes);
    if(!e && bytes==16 && data) track_blocks(a->resource,data);
    if(e && a->resource==DRM_VIA_FREEMEM) model.freemem_refused++;   /* part 17: an index this client does not hold */
    return e;
}
/* fx-q3cpu round 5: as unichrome/mesa_owner.c control_ref. */
static int command_ref(void *p,struct ciuki_w32_render3d_args *a,const struct drm_control_ref *r) {
    struct uc_mock *m=p;
    if(a->bytes && a->bytes!=sizeof(r->ioctl)) return -EINVAL;
    if(model.shared_map && (a->resource==CIUKI_DRM_IOCTL_MAP || a->resource==CIUKI_DRM_IOCTL_UNMAP))
        return map_control(a->resource,a->bytes ? r->argument : NULL,a->bytes ? r->argument_bytes : 0);
    if(model.shared_map && is_core(a->resource))
        return module_core(a->resource,a->bytes ? r->argument : NULL,a->bytes ? r->argument_bytes : 0);
    struct uc_mesa_user user={r->user->ctx,r->user->read,r->user->write};
    int e=uc_mesa_wire_ref(m->drm,a->resource,a->bytes ? r->argument : NULL,a->bytes ? r->argument_bytes : 0,
                           a->bytes ? r->ioctl.data_address : 0,a->bytes ? r->ioctl.data_bytes : 0,&user);
    if(!e && a->bytes && r->argument_bytes==16 && r->argument) track_blocks(a->resource,r->argument);
    if(e && a->resource==DRM_VIA_FREEMEM) model.freemem_refused++;   /* part 17 */
    return e;
}
static int transfer(void *p,uint32_t region,uint32_t at,void *data,uint32_t bytes,bool write) {
    (void)p;
    assert(region==CIUKI_DRM_TEXTURE && write); /* Captured Q3 frames never use CPU spans. */
    struct uc_mesa_config c=uc_layout(); assert(at<=c.texture_bytes && bytes<=c.texture_bytes-at);
    /* fx-chromefin part 16: the reopen's replay refused by the kernel
     * (uc3d_mesa_transfer's CPU deadline ETIMEDOUT, an engine fault EIO
     * from drain_checked, a dropped qualification EINVAL). */
    if(model.transfer_error) { int e=model.transfer_error;model.transfer_error=0;model.replay_errors++;return e; }
    memcpy(model.texture+at,data,bytes); model.uploads++;model.uploaded+=bytes;return 0;
}
static int present(void *p,const struct fb_device *fb) { (void)p;assert(fb->generation==model.generation);model.presents++;return 0; }
/* fx-gpuhist round 24: the kernel's windowed swap (unichrome/mesa_owner.c present_window ->
 * unichrome3d_backend.c uc3d_mesa_present_rects, one 2D copy per box): the client's front plane into the drawable's
 * boxes, admitted against the window and the screen. */
static unsigned window_copies;
/* fx-gpuhist round 25: on the 16 bpp desktop the copy runs on a fake RGB565 screen: each translated box
 * (drm_window_rects) moves the client's 16-bit plane (a pattern standing in for its front buffer) at cpp 2; the
 * register-level 16-bit engine copy runs in unichrome_window_present_test.c on the real owner. */
static uint16_t screen16[1024*768];
static uint16_t plane16(uint32_t x,uint32_t y) { return (uint16_t)(x*5u+y*11u+3u); }
static int present_window(void *p,const struct fb_device *fb,uint32_t plane,const struct render3d_window *w) {
    (void)p;
    assert(fb->generation==model.generation && fb->bpp==model.bpp && fb->width==1024 && plane==CIUKI_DRM_FRONT);
    assert(fb->pitch==1024*(model.bpp/8) && (model.bpp==32 || (fb->green_size==6 && fb->red_pos==11)));
    assert(w->x==100 && w->y==50 && w->count==2 && !drm_window_boxes_check(w,fb,640,480));
    if(model.bpp==16) {
        uint32_t rect[R3D_WINDOW_BOXES][6];unsigned n=drm_window_rects(w,rect);
        for(unsigned i=0;i<n;i++) for(uint32_t y=0;y<rect[i][5];y++) for(uint32_t x=0;x<rect[i][4];x++)
            screen16[(rect[i][3]+y)*1024+rect[i][2]+x]=plane16(rect[i][0]+x,rect[i][1]+y);
    }
    window_copies+=w->count;return 0;
}
/* fx-chromefin part 17: the index word of an ALLOCMEM/FREEMEM request (the
 * inline CONTROL record of a 64-bit build, the CONTROL_REF argument of a
 * 32-bit one: unichrome_wire.c). */
static uint32_t wire_index(const struct ciuki_w32_render3d_args *a,const void *data) {
    if(!data) return 0;
    if(a->kind==CIUKI_DRM_CONTROL && a->bytes==16) return ((const uint32_t *)data)[2];
    if(a->kind==CIUKI_DRM_CONTROL_REF && a->bytes==sizeof(struct ciuki_drm_ioctl_ref)) {
        const struct ciuki_drm_ioctl_ref *r=data;
        if(r->argument_bytes==16) return ((const uint32_t *)(uintptr_t)r->argument_address)[2];
    }
    return 0;
}
int gl_mesa_host_exchange(struct ciuki_w32_render3d_args *a,void *data) {
    open_sequence_note(a); /* fx-i740 round 6 */
    struct fb_device fb={.width=640,.height=480,.bpp=model.bpp,.pitch=640*(model.bpp/8),.generation=model.generation};
    if(model.bpp==16) { fb.red_size=5;fb.red_pos=11;fb.green_size=6;fb.green_pos=5;fb.blue_size=5; }
    int window_result; /* fx-d3dsav round 5; fx-gpuhist round 24: the window drawable's side */
    if (window_model_request(a,&fb,&window_result)) return window_result;
    int lease=(a->token==model.token && a->generation==model.generation) || window_model_lease(a);
    if(lease) model.requests++;
    if(lease && a->kind==CIUKI_DRM_AGES) model.ages++;   /* fx-recland Part 2: a resume's probe */
    if(lease && model.open_busy && a->kind==CIUKI_DRM_OPEN) return -EBUSY;   /* fx-recland Part 2 */
    int control=a->kind==CIUKI_DRM_CONTROL || a->kind==CIUKI_DRM_CONTROL_REF;
    /* fx-recland Part 2: the lock holder's DRM core UNLOCK is admitted by the
     * file's identity ahead of the lease (render3d_transport.c:1056
     * drm_holder_unlock; Linux drm_legacy_unlock is DRM_AUTH only), so a
     * composing lease never refuses it. */
    int holder_unlock=model.shared_map && control && a->resource==DRM_IOCTL_UNLOCK;
    /* fx-chromefin part 16: the lease composing (display_present.c admission). */
    if(lease && model.pause_controls && control && !holder_unlock) {
        model.pause_controls--;return -EAGAIN;
    }
    /* fx-chromefin part 17: a composed period refuses every lease-bound
     * request before the dispatch; the device sees CONTROLs, then only its
     * resume's AGES (sdk/mesa/device.c resume). */
    if(lease && model.composing && ((control && !holder_unlock) || a->kind==CIUKI_DRM_AGES)) { model.composed_refusals++;return -EAGAIN; }
    if(lease && model.pause_freemem && control && a->resource==DRM_VIA_FREEMEM &&
       (!model.watch_index || wire_index(a,data)==model.watch_index)) {
        model.pause_freemem--;model.freemem_pauses++;return -EAGAIN;
    }
    if(lease && control && a->resource==CIUKI_DRM_IOCTL_UNMAP) model.unmap_requests++;
    int e=drm_model_dispatch(model.service,10,a,data,&fb,lease);
    if(!e && lease && model.unmap_eacces && control && a->resource==CIUKI_DRM_IOCTL_UNMAP) {
        model.unmap_eacces=0;model.unmap_refused++;return -EACCES;   /* display_present.c:2177 */
    }
    return e;
}
static void triangle(void) {
    w32_glBegin(GL_TRIANGLES); w32_glColor4f(1,.5f,.25f,.5f);
    w32_glMultiTexCoord2fARB(GL_TEXTURE0_ARB,0,0);w32_glMultiTexCoord2fARB(GL_TEXTURE1_ARB,0,0);w32_glVertex3f(-.5f,-.5f,0);
    w32_glMultiTexCoord2fARB(GL_TEXTURE0_ARB,1,0);w32_glMultiTexCoord2fARB(GL_TEXTURE1_ARB,1,0);w32_glVertex3f(.5f,-.5f,0);
    w32_glMultiTexCoord2fARB(GL_TEXTURE0_ARB,0,1);w32_glMultiTexCoord2fARB(GL_TEXTURE1_ARB,0,1);w32_glVertex3f(-.5f,.5f,0);
    w32_glEnd();
}
/* fx-chromefin part 14: the lost-device path. A live full-screen UniChrome GL
 * client survives the kernel retiring its DRM client and draws again: an
 * accelerator recovery stop (the lease stays; the stop closes every client,
 * drm_close_excluded), a mode change (the stop, then a new display
 * generation of the same layout) and a lease revoke (no lease for a while,
 * then a new grant; drm_reap). The device follows the lease (sdk/mesa/
 * device.c cm_device_follow: its own lease reopened, or the new one) and the
 * family's rebound (sdk/mesa/drivers/unichrome/unichrome.c) gives back every
 * texture the old client's ALLOCMEM held. Each transition wipes the kernel's
 * texture memory (0xa5), as the desktop's reuse would. Afterwards the texture
 * the program kept and one it creates are sampled from disjoint allocations
 * of the new client holding their own texels; deleting both is refused by
 * nothing. Without the rebound Mesa's next flush ends the program (via_ioctl.c
 * viaCheckIdle aborts on the refused control); without the swap-out the new
 * texture's allocation lands on the old one; without the same-lease reopen a
 * recovery stop never draws again. */
#define LOST_SIDE 128u
#define LOST_BYTES (LOST_SIDE*LOST_SIDE*4u)
static GLuint lost_texture(unsigned char byte) {
    static unsigned char texels[LOST_BYTES]; memset(texels,byte,sizeof(texels));
    GLuint t=0;w32_glGenTextures(1,&t);w32_glBindTexture(GL_TEXTURE_2D,t);
    w32_glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);
    w32_glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
    w32_glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA,LOST_SIDE,LOST_SIDE,0,GL_RGBA,GL_UNSIGNED_BYTE,texels);
    assert(w32_glGetError()==GL_NO_ERROR);
    return t;
}
/* One frame sampling t on unit 0; the swap's result. */
static BOOL lost_frame(GLuint t) {
    w32_glViewport(0,0,640,480);w32_glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
    w32_glEnable(GL_TEXTURE_2D);w32_glBindTexture(GL_TEXTURE_2D,t);
    w32_glBegin(GL_TRIANGLES);w32_glColor4f(1,1,1,1);
    w32_glTexCoord2f(0,0);w32_glVertex3f(-.5f,-.5f,0);w32_glTexCoord2f(1,0);w32_glVertex3f(.5f,-.5f,0);
    w32_glTexCoord2f(0,1);w32_glVertex3f(-.5f,.5f,0);w32_glEnd();
    assert(w32_glGetError()==GL_NO_ERROR);
    return w32_gl_swap(model.dc);
}
/* HC_SubA_HTXnL0BasL of unit 0 (the mock's bank 1): the level-0 texture base. */
static uint32_t lost_base(void) { return model.gpu.state[1][0]; }
static int lost_texels(uint32_t base,unsigned char byte) {
    struct uc_mesa_config c=uc_layout();
    if(base<c.texture || base-c.texture>c.texture_bytes-LOST_BYTES) return 0;
    for(unsigned i=0;i<LOST_BYTES;i++) if(model.texture[base-c.texture+i]!=byte) return 0;
    return 1;
}
/* fx-chromefin part 17: the client's live block at a texture base. */
static const struct uc_block *block_at(uint32_t offset) {
    for(unsigned i=0;i<model.live_blocks;i++) if(model.blocks[i].offset==offset) return &model.blocks[i];
    return NULL;
}
static bool lost_live(uint32_t pid,uint32_t token,uint32_t generation)
{ (void)pid; return !model.no_lease && token==model.token && generation==model.generation; }
enum lost_transition { LOST_RECOVERY, LOST_MODE, LOST_REVOKE };
static void lost_case(enum lost_transition how) {
    static const char *const names[]={"recovery stop","mode change","lease revoke"};
    unsigned opens=model.opens,closes=model.closes,rejected=model.gpu.rejected;
    unsigned lost=lost_records,rebound=rebound_records;
    HGLRC rc=wglCreateContext(model.dc);assert(rc && wglMakeCurrent(model.dc,rc) && gl_current()->mesa_private);
    GLuint kept=lost_texture(0x5a);
    for(unsigned f=0;f<2;f++) assert(lost_frame(kept));
    uint32_t old_base=lost_base();unsigned presents=model.presents,triangles=model.gpu.triangles;
    if(!lost_texels(old_base,0x5a) || model.opens!=opens+1)
        fprintf(stderr,"lost %s: base %#x opens %u/%u\n",names[how],old_base,model.opens,opens);
    assert(lost_texels(old_base,0x5a) && model.opens==opens+1);
    if(how==LOST_REVOKE) {
        model.no_lease=1;model.token++;model.generation++;model.service->generation=model.generation;
        drm_reap(model.service,lost_live);
    } else {
        assert(!drm_close_service(model.service));   /* the accelerator stop retires every client */
        if(how==LOST_MODE) { model.generation++;model.service->generation=model.generation; }
    }
    assert(!model.service->drm && model.closes==closes+1);
    memset(model.texture,0xa5,uc_layout().texture_bytes);
    if(how==LOST_REVOKE) {
        /* The program keeps rendering while it has no lease: nothing reaches
         * the kernel, nothing ends it, no frame is shown. */
        for(unsigned f=0;f<3;f++) assert(!lost_frame(kept));
        assert(model.presents==presents && lost_records==lost+1);
        model.no_lease=0;model.token++;model.generation++;model.service->generation=model.generation;
    }
    /* Within two presents the device is lost and reopened on the lease. */
    for(unsigned f=0;f<2 && rebound_records==rebound;f++) (void)lost_frame(kept);
    assert(rebound_records==rebound+1 && lost_records==lost+1 && model.opens==opens+2);
    struct cm_cost cost;cm_get_cost(gl_mesa_context(gl_current()),&cost);assert(!cost.error);
    /* It draws again: the kept texture and a new one, each from its own
     * allocation of the new client, with its own texels. */
    GLuint fresh=lost_texture(0xc3);
    unsigned shown=model.presents;
    assert(lost_frame(kept));uint32_t kept_base=lost_base();
    assert(lost_frame(fresh));uint32_t fresh_base=lost_base();
    assert(model.presents==shown+2 && model.gpu.triangles>triangles);
    if(!lost_texels(kept_base,0x5a) || !lost_texels(fresh_base,0xc3) ||
       (kept_base<fresh_base+LOST_BYTES && fresh_base<kept_base+LOST_BYTES))
        fprintf(stderr,"lost %s: kept base %#x fresh base %#x\n",names[how],kept_base,fresh_base);
    assert(lost_texels(kept_base,0x5a) && lost_texels(fresh_base,0xc3));
    assert(kept_base>=fresh_base+LOST_BYTES || fresh_base>=kept_base+LOST_BYTES);
    w32_glDeleteTextures(1,&kept);w32_glDeleteTextures(1,&fresh);
    assert(lost_frame(0) && model.gpu.rejected==rejected);
    cm_get_cost(gl_mesa_context(gl_current()),&cost);assert(!cost.error && !cost.software_spans);
    assert(wglMakeCurrent(0,0) && wglDeleteContext(rc) && model.closes==closes+2 && !model.service->drm);
    printf("lost device %s: no exit, reopened (lost %u, rebound %u), kept texture %#x->%#x, new texture %#x, frames shown PASS\n",
           names[how],lost_records-lost,rebound_records-rebound,old_base,kept_base,fresh_base);
}
/* fx-chromefin part 16 (review r7 finding 1): a paused lease resumes on the
 * client it kept. The lease composes (display_present.c admission answers
 * EAGAIN to one CONTROL; the desktop may reuse the covered texture memory,
 * 0xa5 here), the device pauses (sdk/mesa/device.c exchange) and the next
 * request resumes it: AGES (no ages on UniChrome: EOPNOTSUPP, admitted), the
 * replay of the touched granules and the family's rebound only. The client's
 * ALLOCMEM ranges stay valid: over three cycles, each drawing a frame
 * without the texture and then with it (its state validated again), the kept
 * texture keeps its base, the copied module's live blocks (the same indices)
 * and bytes do not change, no texture ALLOCMEM is sent (only Mesa's
 * viaIsTexMemLow probe, via_tex.c:331, allocated and freed at once while
 * viaWaitBreadcrumb waits, via_ioctl.c:439), no index is freed twice
 * (track_blocks), frames are shown, nothing errs or falls back to spans. With
 * the eviction in rebound (reverted split) each resume drops the texture's
 * card buffer without FREEMEM and its next validation allocates another one
 * (viaSwapInTexObject).
 * fx-chromefin part 17 (review r8 finding 2, test a): then the kept texture
 * is deleted while its FREEMEM answers EAGAIN (the lease composes as the
 * free goes): the device pauses and Mesa forgets the block (via_fb.c
 * via_do_free_texture). A second texture is drawn first: Mesa 7.11.2 keeps
 * a reference to the unit's last complete texture (texstate.c
 * update_texture_state, _Current), so a texture deleted while it is that
 * one is freed only when another complete texture takes its place. After
 * the resume and one frame the client the device kept holds the blocks and
 * bytes it held before the kept texture (plus the second texture's): the
 * loader sent the FREEMEM again (unichrome.c uc_deferred_flush), once, for
 * the index the kernel still held (track_blocks). Without the deferral the
 * block stays the client's until it closes, one per such delete. */
static void pause_case(void) {
    unsigned opens=model.opens,closes=model.closes,lost=lost_records,rebound=rebound_records;
    HGLRC rc=wglCreateContext(model.dc);assert(rc && wglMakeCurrent(model.dc,rc) && gl_current()->mesa_private);
    assert(lost_frame(0));
    unsigned pre_blocks=model.live_blocks;uint64_t pre_bytes=model.live_bytes;   /* part 17: before the texture */
    GLuint kept=lost_texture(0x5a);
    for(unsigned f=0;f<2;f++) assert(lost_frame(kept));
    uint32_t base=lost_base();unsigned blocks=model.live_blocks,allocmems=model.allocmems;uint64_t bytes=model.live_bytes;
    struct uc_block held[64];memcpy(held,model.blocks,sizeof(held));
    assert(blocks>=1 && lost_texels(base,0x5a));
    for(unsigned cycle=0;cycle<3;cycle++) {
        unsigned shown=model.presents,uploads=model.uploads;
        model.pause_controls=1;memset(model.texture,0xa5,uc_layout().texture_bytes);
        (void)lost_frame(kept);   /* its CONTROL is set aside; the next request resumes */
        assert(!model.pause_controls && model.uploads>uploads);   /* the resume's replay */
        /* A frame without the texture, then with it: its state is validated
         * again (via_tex.c viaSwapInTexObject for a texture not resident). */
        assert(lost_frame(0));
        for(unsigned f=0;f<2;f++) assert(lost_frame(kept));
        if(lost_base()!=base || model.live_blocks!=blocks || model.live_bytes!=bytes || model.allocmems!=allocmems)
            fprintf(stderr,"pause cycle %u: base %#x/%#x blocks %u/%u bytes %llu/%llu allocmems %u/%u\n",cycle,lost_base(),base,
                    model.live_blocks,blocks,(unsigned long long)model.live_bytes,(unsigned long long)bytes,model.allocmems,allocmems);
        assert(lost_base()==base && lost_texels(base,0x5a));
        assert(model.live_blocks==blocks && model.live_bytes==bytes && model.allocmems==allocmems);
        for(unsigned i=0;i<blocks;i++) {   /* the same indices: none dropped and allocated again */
            unsigned j=0;while(j<blocks && (model.blocks[j].index!=held[i].index || model.blocks[j].size!=held[i].size)) j++;
            assert(j<blocks);
        }
        assert(model.presents>=shown+3);
        struct cm_cost cost;cm_get_cost(gl_mesa_context(gl_current()),&cost);assert(!cost.error && !cost.software_spans);
    }
    /* fx-chromefin part 17, test a: the delete's FREEMEM set aside. */
    assert(blocks==pre_blocks+1 && bytes==pre_bytes+LOST_BYTES && block_at(base));
    GLuint other=lost_texture(0x3c);
    assert(lost_frame(other) && model.live_blocks==blocks+1 && model.live_bytes==bytes+LOST_BYTES);
    unsigned paused_frees=model.freemem_pauses,refused_before=model.freemem_refused;
    model.watch_index=block_at(base)->index;model.watch_size=LOST_BYTES;model.watch_frees=0;
    model.pause_freemem=1;
    w32_glDeleteTextures(1,&kept);
    for(unsigned f=0;f<2 && model.pause_freemem;f++) (void)lost_frame(other);   /* at the delete or the next swap */
    if(model.freemem_pauses!=paused_frees+1 || model.pause_freemem)
        fprintf(stderr,"pause delete: FREEMEM of index %u set aside %u times, armed %u\n",model.watch_index,
                model.freemem_pauses-paused_frees,model.pause_freemem);
    assert(model.freemem_pauses==paused_frees+1 && !model.pause_freemem);
    unsigned shown=model.presents;
    assert(lost_frame(other) && model.presents==shown+1);   /* resumed, shown; the FREEMEM has gone again */
    if(model.live_blocks!=pre_blocks+1 || model.live_bytes!=pre_bytes+LOST_BYTES || model.watch_frees!=1 || block_at(base))
        fprintf(stderr,"pause delete: blocks %u/%u bytes %llu/%llu FREEMEMs of index %u served %u\n",model.live_blocks,pre_blocks+1,
                (unsigned long long)model.live_bytes,(unsigned long long)(pre_bytes+LOST_BYTES),model.watch_index,model.watch_frees);
    assert(model.live_blocks==pre_blocks+1 && model.live_bytes==pre_bytes+LOST_BYTES && model.watch_frees==1 && !block_at(base));
    assert(model.freemem_refused==refused_before);   /* review r9: no FREEMEM named an index the client does not hold */
    model.watch_index=0;
    struct cm_cost cost;cm_get_cost(gl_mesa_context(gl_current()),&cost);assert(!cost.error && !cost.software_spans);
    assert(model.opens==opens+1 && model.closes==closes && lost_records==lost && rebound_records==rebound);
    w32_glDeleteTextures(1,&other);
    assert(wglMakeCurrent(0,0) && wglDeleteContext(rc) && model.closes==closes+1 && !model.service->drm);
    printf("paused lease resumed on its client three times: kept texture %#x, %u live blocks (%llu bytes, same indices), no texture ALLOCMEM, "
           "frames shown PASS\n",base,blocks,(unsigned long long)bytes);
    printf("texture deleted while its FREEMEM was set aside: the FREEMEM sent again once after the resume, the client holds "
           "the blocks it held before the texture (and the second texture's), same client PASS\n");
}
/* fx-chromefin part 17 (review r8 finding 2, test b): a composed period.
 * Three textures were drawn and are resident, a fourth (kept) is drawn in
 * every frame. The lease composes: every CONTROL and AGES answers EAGAIN
 * (display_present.c admission), and the program creates and draws a new
 * texture. Its ALLOCMEM is set aside, so the image stays in system memory
 * and its swap-in fails (via_tex.c viaSwapInTexObject: thrashing); each swap
 * then evicts the textures not used for two swaps (via_ioctl.c
 * viaWaitIdleVBlank -> via_tex.c viaSwapOutWork: viaMoveTexBuffers to
 * system memory, a FREEMEM per card buffer), and those FREEMEMs are set
 * aside too. After the composition the device resumes on the same client
 * and every texture is drawn again: the client holds one block per texture
 * in use (the evicted ones allocated again by their swap-in), the kept
 * texture's block and index are unchanged, each texture samples its own
 * texels, and no FREEMEM names an index the client does not hold. Without
 * the deferral the three evicted blocks stay the client's. It needs the
 * viaSwapOutWork use-after-free fix (via_tex.c, finding 3): the eviction
 * reads the size of the buffer it has just freed. */
static BOOL composed_frame(GLuint first,GLuint second) {
    w32_glViewport(0,0,640,480);w32_glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);w32_glEnable(GL_TEXTURE_2D);
    for(unsigned i=0;i<2;i++) {
        w32_glBindTexture(GL_TEXTURE_2D,i?second:first);
        w32_glBegin(GL_TRIANGLES);w32_glColor4f(1,1,1,1);
        w32_glTexCoord2f(0,0);w32_glVertex3f(-.5f,-.5f,0);w32_glTexCoord2f(1,0);w32_glVertex3f(.5f,-.5f,0);
        w32_glTexCoord2f(0,1);w32_glVertex3f(-.5f,.5f,0);w32_glEnd();
    }
    assert(w32_glGetError()==GL_NO_ERROR);
    return w32_gl_swap(model.dc);
}
static void composed_case(void) {
    unsigned opens=model.opens,closes=model.closes,lost=lost_records,rebound=rebound_records;
    HGLRC rc=wglCreateContext(model.dc);assert(rc && wglMakeCurrent(model.dc,rc) && gl_current()->mesa_private);
    assert(lost_frame(0));
    unsigned pre_blocks=model.live_blocks;uint64_t pre_bytes=model.live_bytes;
    static const unsigned char bytes[3]={0x11,0x22,0x33};
    GLuint kept=lost_texture(0x5a),old[3];
    for(unsigned i=0;i<3;i++) old[i]=lost_texture(bytes[i]);
    for(unsigned i=0;i<3;i++) assert(lost_frame(old[i]) && lost_texels(lost_base(),bytes[i]));
    for(unsigned f=0;f<3;f++) assert(lost_frame(kept));
    uint32_t kept_base=lost_base();const struct uc_block *k=block_at(kept_base);
    assert(k && lost_texels(kept_base,0x5a));
    uint32_t kept_index=k->index;
    assert(model.live_blocks==pre_blocks+4 && model.live_bytes==pre_bytes+4ull*LOST_BYTES);
    unsigned allocmems=model.allocmems,freemems=model.freemems,refused=model.composed_refusals;
    unsigned refused_before=model.freemem_refused;   /* review r9 */
    /* The composed period: a new texture drawn with the kept one. */
    model.composing=1;
    GLuint fresh=lost_texture(0xc3);
    for(unsigned f=0;f<4;f++) (void)composed_frame(kept,fresh);
    model.composing=0;
    assert(model.composed_refusals>refused && model.allocmems==allocmems && model.freemems==freemems);
    /* Spans drawn while composing (the new texture's fallback) are set
     * aside; none after the composition. */
    struct cm_cost cost;cm_get_cost(gl_mesa_context(gl_current()),&cost);unsigned spans=cost.software_spans;
    /* Composition over: the device resumes on its client; every texture is
     * drawn again (the evicted ones swapped in). */
    unsigned shown=model.presents;
    for(unsigned f=0;f<2;f++) assert(composed_frame(kept,fresh));
    uint32_t fresh_base=lost_base();
    uint32_t old_base[3];
    for(unsigned i=0;i<3;i++) { assert(lost_frame(old[i]));old_base[i]=lost_base(); }
    assert(lost_frame(kept) && lost_base()==kept_base);
    k=block_at(kept_base);
    if(model.live_blocks!=pre_blocks+5 || model.live_bytes!=pre_bytes+5ull*LOST_BYTES || !k || k->index!=kept_index)
        fprintf(stderr,"composed: blocks %u/%u bytes %llu/%llu kept index %u/%u allocmems +%u freemems +%u\n",model.live_blocks,
                pre_blocks+5,(unsigned long long)model.live_bytes,(unsigned long long)(pre_bytes+5ull*LOST_BYTES),
                k?k->index:0,kept_index,model.allocmems-allocmems,model.freemems-freemems);
    assert(model.live_blocks==pre_blocks+5 && model.live_bytes==pre_bytes+5ull*LOST_BYTES);
    assert(k && k->index==kept_index && lost_texels(kept_base,0x5a));
    /* The new texture and the three evicted ones were allocated after the
     * composition; the evicted ones' old blocks were freed (FREEMEMs sent
     * again: at least one per evicted texture). */
    assert(model.allocmems>=allocmems+4 && model.freemems>=freemems+3);
    assert(model.freemem_refused==refused_before);   /* review r9: no FREEMEM refused (none sent twice) */
    assert(block_at(fresh_base) && lost_texels(fresh_base,0xc3));
    for(unsigned i=0;i<3;i++) assert(block_at(old_base[i]) && lost_texels(old_base[i],bytes[i]));
    assert(model.presents==shown+6);
    cm_get_cost(gl_mesa_context(gl_current()),&cost);assert(!cost.error && cost.software_spans==spans);
    assert(model.opens==opens+1 && model.closes==closes && lost_records==lost && rebound_records==rebound);
    w32_glDeleteTextures(1,&kept);w32_glDeleteTextures(3,old);w32_glDeleteTextures(1,&fresh);
    assert(lost_frame(0));
    assert(wglMakeCurrent(0,0) && wglDeleteContext(rc) && model.closes==closes+1 && !model.service->drm);
    printf("composed period: %u requests refused, the evicted textures' FREEMEMs sent again after the resume, %u live blocks for "
           "the 5 textures in use, kept index %u unchanged, every texture samples its texels PASS\n",
           model.composed_refusals-refused,pre_blocks+5,kept_index);
}
/* fx-chromefin part 17 (review r8 finding 2, the drop on a reopen): a
 * texture is deleted while its FREEMEM answers EAGAIN (set aside), then the
 * recovery stop retires the client before the device serves again. The
 * device is reopened on a new client, whose allocator gives out the indices
 * from the lowest again (Linux idr_alloc): the set-aside FREEMEM names the
 * old client's block, which went with it (via_reclaim_buffers_locked), so
 * unichrome_reopened drops it. No FREEMEM reaches the new client for it
 * (none refused, none freeing a block the new client holds); the kept
 * texture is swapped in and draws. Without the drop the old index goes to
 * the new client. */
static void deferred_reopen_case(void) {
    unsigned opens=model.opens,closes=model.closes,rebound=rebound_records;
    HGLRC rc=wglCreateContext(model.dc);assert(rc && wglMakeCurrent(model.dc,rc) && gl_current()->mesa_private);
    GLuint gone=lost_texture(0x5a);assert(lost_frame(gone));uint32_t gone_base=lost_base();
    GLuint stays=lost_texture(0x3c);assert(lost_frame(stays));   /* the unit's last complete texture */
    const struct uc_block *b=block_at(gone_base);assert(b);
    model.watch_index=b->index;model.watch_size=LOST_BYTES;model.watch_frees=0;
    unsigned paused=model.freemem_pauses,refused=model.freemem_refused;
    model.pause_freemem=1;
    w32_glDeleteTextures(1,&gone);   /* not in use for two swaps: freed at once (via_fb.c via_free_texture) */
    if(model.freemem_pauses!=paused+1) fprintf(stderr,"deferred reopen: FREEMEM set aside %u times\n",model.freemem_pauses-paused);
    assert(model.freemem_pauses==paused+1 && !model.pause_freemem);
    assert(!drm_close_service(model.service) && model.closes==closes+1);   /* the recovery stop */
    memset(model.texture,0xa5,uc_layout().texture_bytes);
    for(unsigned f=0;f<2 && rebound_records==rebound;f++) (void)lost_frame(stays);
    assert(rebound_records==rebound+1 && model.opens==opens+2);
    unsigned shown=model.presents;
    for(unsigned f=0;f<3;f++) assert(lost_frame(stays));
    uint32_t base=lost_base();
    if(model.freemem_refused!=refused || model.watch_frees || !block_at(base) || model.live_blocks!=1)
        fprintf(stderr,"deferred reopen: FREEMEMs refused %u, of the old index served %u, stays base %#x live %d, blocks %u\n",
                model.freemem_refused-refused,model.watch_frees,base,block_at(base)!=NULL,model.live_blocks);
    assert(model.freemem_refused==refused && !model.watch_frees && block_at(base) && model.live_blocks==1);
    assert(lost_texels(base,0x3c) && model.presents==shown+3);
    struct cm_cost cost;cm_get_cost(gl_mesa_context(gl_current()),&cost);assert(!cost.error && !cost.software_spans);
    model.watch_index=0;
    w32_glDeleteTextures(1,&stays);
    assert(wglMakeCurrent(0,0) && wglDeleteContext(rc) && model.closes==closes+2 && !model.service->drm);
    printf("FREEMEM set aside, then the client retired: dropped at the reopen, nothing sent to the new client for the old "
           "index, the kept texture swapped in at %#x and drawn PASS\n",base);
}
/* fx-chromefin part 16 (review r7 finding 2): after a recovery stop the
 * reopen's OPEN succeeds and the replay's first UPLOAD is refused (the
 * kernel's CPU transfer deadline, an engine fault, a dropped qualification).
 * The device stays lost: no phase=rebound record (rebinds unchanged, the
 * family's reopened/rebound not called), nothing reaches the half-restored
 * client. The next present closes that client, opens again, replays and
 * tells the family once; the program then draws with the kept texture and a
 * new one. With the old line (rebinds counted and the device live before the
 * replay) the failing present writes the rebound record and the next present
 * reuses the half-restored client. */
static void replay_error_case(int error,const char *name) {
    unsigned opens=model.opens,closes=model.closes,lost=lost_records,rebound=rebound_records,failed=model.replay_errors;
    HGLRC rc=wglCreateContext(model.dc);assert(rc && wglMakeCurrent(model.dc,rc) && gl_current()->mesa_private);
    GLuint kept=lost_texture(0x5a);
    for(unsigned f=0;f<2;f++) assert(lost_frame(kept));
    assert(!drm_close_service(model.service) && model.closes==closes+1);   /* the recovery stop */
    memset(model.texture,0xa5,uc_layout().texture_bytes);
    model.arm_replay_error=error;
    mesa_presented.activating=1;   /* the failing present: follow() 0, the frame went nowhere (mesa.c) */
    assert(lost_frame(kept) && !mesa_presented.activating);
    if(model.opens!=opens+2 || rebound_records!=rebound || model.replay_errors!=failed+1)
        fprintf(stderr,"replay %s: opens %u/%u closes %u/%u rebound %u errors %u\n",name,model.opens,opens,model.closes,closes,
                rebound_records-rebound,model.replay_errors-failed);
    assert(model.opens==opens+2 && model.replay_errors==failed+1 && !model.transfer_error);
    assert(rebound_records==rebound && lost_records==lost+1 && model.closes==closes+1 && model.service->drm);
    unsigned requests=model.requests;
    (void)lost_frame(kept);   /* closes the half-restored client, reopens, replays, tells the family once */
    if(rebound_records!=rebound+1 || model.opens!=opens+3 || model.closes!=closes+2)
        fprintf(stderr,"replay %s retry: opens %u/%u closes %u/%u rebound %u\n",name,model.opens,opens,model.closes,closes,
                rebound_records-rebound);
    assert(rebound_records==rebound+1 && model.opens==opens+3 && model.closes==closes+2 && model.requests>requests);
    struct cm_cost cost;cm_get_cost(gl_mesa_context(gl_current()),&cost);assert(!cost.error);
    GLuint fresh=lost_texture(0xc3);
    unsigned shown=model.presents;
    assert(lost_frame(kept));uint32_t kept_base=lost_base();
    assert(lost_frame(fresh));uint32_t fresh_base=lost_base();
    assert(model.presents==shown+2 && lost_texels(kept_base,0x5a) && lost_texels(fresh_base,0xc3));
    assert(kept_base>=fresh_base+LOST_BYTES || fresh_base>=kept_base+LOST_BYTES);
    w32_glDeleteTextures(1,&kept);w32_glDeleteTextures(1,&fresh);
    assert(lost_frame(0));
    cm_get_cost(gl_mesa_context(gl_current()),&cost);assert(!cost.error && !cost.software_spans);
    assert(wglMakeCurrent(0,0) && wglDeleteContext(rc) && model.closes==closes+3 && !model.service->drm);
    printf("lost device, replay refused (%s, %d): device stays lost, no rebound, the next present closes the half-restored "
           "client and reopens once (opens %u, closes %u), kept %#x new %#x PASS\n",name,error,model.opens-opens,
           model.closes-closes,kept_base,fresh_base);
}
/* fx-chromefin part 16 (review r7 finding 3): the reopen of the device's own
 * tuple answers another layout (here another texture offset). The device
 * closes that client once, records the tuple as refused and answers -1 on
 * every later present with no kernel request (its requests are discarded
 * while lost). A new lease of the old layout is followed as before. Without
 * the guard every present sends CLOSE and OPEN again. */
static void mismatch_case(void) {
    unsigned opens=model.opens,closes=model.closes,rebound=rebound_records;
    HGLRC rc=wglCreateContext(model.dc);assert(rc && wglMakeCurrent(model.dc,rc) && gl_current()->mesa_private);
    GLuint kept=lost_texture(0x5a);
    for(unsigned f=0;f<2;f++) assert(lost_frame(kept));
    assert(!drm_close_service(model.service) && model.closes==closes+1);
    model.open_texture_shift=65536;
    for(unsigned f=0;f<2 && model.opens==opens+1;f++) (void)lost_frame(kept);
    assert(model.opens==opens+2 && model.closes==closes+2 && rebound_records==rebound);   /* one OPEN/CLOSE pair */
    unsigned requests=model.requests;
    for(unsigned f=0;f<4;f++) (void)lost_frame(kept);
    if(model.requests!=requests || model.opens!=opens+2)
        fprintf(stderr,"mismatch: %u requests, opens %u/%u closes %u/%u after the refusal\n",model.requests-requests,
                model.opens,opens,model.closes,closes);
    assert(model.requests==requests && model.opens==opens+2 && model.closes==closes+2 && !model.service->drm);
    /* The next lease of the device's layout is followed. */
    model.open_texture_shift=0;model.token++;model.generation++;model.service->generation=model.generation;
    for(unsigned f=0;f<2 && rebound_records==rebound;f++) (void)lost_frame(kept);
    assert(rebound_records==rebound+1 && model.opens==opens+3);
    unsigned shown=model.presents;assert(lost_frame(kept) && model.presents==shown+1);
    w32_glDeleteTextures(1,&kept);
    assert(wglMakeCurrent(0,0) && wglDeleteContext(rc) && model.closes==closes+3 && !model.service->drm);
    printf("own tuple reopened on another layout: one OPEN/CLOSE pair, then refused with no kernel request over 4 presents, "
           "the next lease followed PASS\n");
}
/* fx-chromefin part 16 (review r7 finding 4): the production mapped SAREA
 * through the lost-device cycle. MAP and UNMAP are answered by the client's
 * drm/shared_map.c record (as unichrome/mesa_owner.c client_wire and
 * close_device) over drm_shared_map_host.c, where the loader's view is real
 * memory mapping the record's frames.
 *  A. The loader's lock word reaches the module's SAREA through its view
 *     (fx-recland: the kernel's LOCK of fx-chromerec Part 7 writes it there,
 *     module_core). The recovery stop revokes the view (the frames page()
 *     answers become the record's zero pages); while lost and after the
 *     reopen the loader's lock and ctxOwner writes land there, never in the
 *     module's SAREA: the device discards the LOCK and the loader takes the
 *     word through its view (dri_platform.c lock_word_take); after the
 *     reopen the context's kernel context is the retired client's and it
 *     locks through the view alone (unichrome.c unichrome_reopened). The
 *     context destroyed after the reopen unmaps the dead view through the new
 *     client's record; records and views return to the baseline.
 *  B. A context destroyed while its device is lost: its UNMAP does not reach
 *     the kernel and is kept (unichrome.c pending_unmaps); the device closes;
 *     the next context's device maps its own view and sends the kept UNMAP
 *     through its client: the dead view goes. Without the queue it stays
 *     until exit.
 *  C. fx-chromefin part 17 (review r8 finding 1): the destroy's UNMAP runs
 *     and is then answered EACCES (display_present_drm_control checks the
 *     lease again after the dispatch, display_present.c:2177). The device
 *     takes it as not delivered (lost) and the loader keeps the address,
 *     but the view is gone; the host model places views first fit, as
 *     uaddr.c first_fit, so the next context's SAREA view gets the same
 *     address. The kept UNMAP names that live view now: it is dropped
 *     without a request, the new view stays mapped (the module's SAREA) and
 *     the loader's lock reaches the module through it. Without the guard
 *     (unichrome.c sarea_mapped) the kept UNMAP removes the new view and the
 *     loader's next SAREA access faults.
 *  D. fx-recland: the kernel's lock contended. The master holds the word;
 *     the module answers the client's LOCK EAGAIN (a non-master never sleeps
 *     there, uc_via_native_lock), which the device takes as a pause and
 *     answers 0 (sdk/mesa/device.c exchange). That 0 is not the grant: the
 *     loader waits and asks again until the kernel grants it after the
 *     master frees the word. Without the check (dri_platform.c
 *     lock_word_take) Mesa flushes without the lock and aborts
 *     (via_ioctl.c viaFlushDmaLocked).
 *  E. fx-recland: the lease composes after another context last held the
 *     word, so Mesa's DRM_CAS fast path fails and drmGetLock runs; every
 *     request is set aside. The loader takes the free word through its live
 *     view as the kernel would (drm_lock_take: only an unheld word), no
 *     LOCK reaches the kernel, Mesa's work is set aside, and the next frame
 *     after the cover is shown. */
static uint32_t *sarea_word(unsigned char *page,size_t at) { return (uint32_t *)(void *)(page+at); }
static void shared_map_case(void) {
    shm_host_init(10);model.shared_map=1;
    const size_t owner=sizeof(drm_sarea_t)+offsetof(drm_via_sarea_t,ctxOwner);
    assert(owner+4<=4096);
    int records=shm_host.records;unsigned views=shm_host.views,unmaps=shm_host.unmaps,revokes=shm_host.revokes;
    unsigned rebound=rebound_records,closes=model.closes;
    unsigned char *module=shm_host_frame(SHM_HOST_SAREA_FRAME);
    /* A */
    HGLRC rc=wglCreateContext(model.dc);assert(rc && wglMakeCurrent(model.dc,rc) && gl_current()->mesa_private);
    assert(shm_host.views==views+1 && model.sarea_map);
    uint32_t view=shm_host.last_base,frame=0;
    assert(!shm_host_view_frame(view,0,&frame) && frame==SHM_HOST_SAREA_FRAME);
    GLuint kept=lost_texture(0x5a);
    for(unsigned f=0;f<2;f++) assert(lost_frame(kept));
    uint32_t lock=*sarea_word(module,0);
    assert(lock && *sarea_word((unsigned char *)(uintptr_t)view,0)==lock);   /* the kernel's LOCK, then DRM_CAS, through the view */
    assert(model.kernel_contexts && model.kernel_locks);
    assert(!drm_close_service(model.service) && model.closes==closes+1);
    assert(shm_host.revokes==revokes+1 && shm_host.views==views+1 && shm_host.records==records+1);   /* the orphan */
    uint32_t dummy=0;assert(!shm_host_view_frame(view,0,&dummy) && dummy && dummy!=SHM_HOST_SAREA_FRAME);
    unsigned char *zero=shm_host_frame(dummy);
    for(unsigned i=0;i<4096;i++) assert(!zero[i]);   /* the revoked view reads zero pages */
    memset(model.texture,0xa5,uc_layout().texture_bytes);
    /* The module's SAREA is the master's again (another value), and the
     * zero page's ctxOwner a value the loader never writes. */
    *sarea_word(module,0)=0xdeadbeefu;*sarea_word(module,owner)=0xdeadbeefu;*sarea_word(zero,owner)=0x7777u;
    for(unsigned f=0;f<2 && rebound_records==rebound;f++) (void)lost_frame(kept);
    assert(rebound_records==rebound+1);
    /* fx-recland: the dead view's word last released by another context
     * (unichrome.c view_retired: one created on this view after the
     * reopen), so Mesa's DRM_CAS fast path fails and drmGetLock runs. It
     * locks through the view alone: no kernel LOCK naming the retired
     * client's context (the new client answers -EINVAL, module_core). */
    *sarea_word(zero,0)=lock+1;
    unsigned reopened_locks=model.kernel_locks;
    assert(lost_frame(kept));
    assert(model.kernel_locks==reopened_locks);
    if(*sarea_word(module,0)!=0xdeadbeefu || *sarea_word(module,owner)!=0xdeadbeefu || !*sarea_word(zero,0) ||
       *sarea_word(zero,owner)==0x7777u)
        fprintf(stderr,"shared map A: module lock %#x owner %#x, zero page lock %#x owner %#x\n",*sarea_word(module,0),
                *sarea_word(module,owner),*sarea_word(zero,0),*sarea_word(zero,owner));
    assert(*sarea_word(module,0)==0xdeadbeefu && *sarea_word(module,owner)==0xdeadbeefu);
    assert(*sarea_word(zero,0)==lock && *sarea_word(zero,owner)!=0x7777u);   /* the loader's writes landed here */
    w32_glDeleteTextures(1,&kept);
    assert(wglMakeCurrent(0,0) && wglDeleteContext(rc) && !model.service->drm);
    assert(shm_host.views==views && shm_host.unmaps==unmaps+1 && shm_host.records==records);
    puts("production SAREA map (drm/shared_map.c): lock word through the view, revoked at the recovery stop, the lost and "
         "reopened loader's writes kept off the module's SAREA, the dead view unmapped through the new client's record, "
         "records back to baseline PASS");
    /* B */
    /* fx-recland: A's 0xdeadbeef carries DRM_LOCK_HELD, the master's hold;
     * a client's kernel LOCK waits for it (uc_via_native_lock). The master
     * frees it (drm_legacy_lock_free: its context stays, unheld). */
    *sarea_word(module,0)=0xdeadbeefu&~0xc0000000u;
    unsigned opens=model.opens;closes=model.closes;revokes=shm_host.revokes;unmaps=shm_host.unmaps;
    rc=wglCreateContext(model.dc);assert(rc && wglMakeCurrent(model.dc,rc) && gl_current()->mesa_private);
    kept=lost_texture(0x5a);
    for(unsigned f=0;f<2;f++) assert(lost_frame(kept));
    assert(shm_host.views==views+1);
    assert(!drm_close_service(model.service) && shm_host.revokes==revokes+1);
    w32_glDeleteTextures(1,&kept);
    assert(wglMakeCurrent(0,0) && wglDeleteContext(rc));   /* destroyed while lost: the UNMAP is kept */
    if(shm_host.views!=views+1 || shm_host.unmaps!=unmaps)
        fprintf(stderr,"shared map B: views %u/%u unmaps %u/%u after the lost destroy\n",shm_host.views,views,shm_host.unmaps,unmaps);
    assert(shm_host.views==views+1 && shm_host.unmaps==unmaps && model.opens==opens+1 && !model.service->drm);
    rc=wglCreateContext(model.dc);assert(rc && wglMakeCurrent(model.dc,rc) && gl_current()->mesa_private);
    if(shm_host.views!=views+1 || shm_host.unmaps!=unmaps+1)
        fprintf(stderr,"shared map B: views %u/%u unmaps %u/%u after the next context\n",shm_host.views,views,shm_host.unmaps,unmaps);
    assert(model.opens==opens+2 && shm_host.views==views+1 && shm_host.unmaps==unmaps+1);   /* the kept UNMAP went */
    assert(lost_frame(0));
    assert(wglMakeCurrent(0,0) && wglDeleteContext(rc) && !model.service->drm);
    assert(shm_host.views==views && shm_host.unmaps==unmaps+2 && shm_host.records==records);
    puts("production SAREA map: a context destroyed while lost keeps its UNMAP, the next device's client removes the dead "
         "view, records and views back to baseline PASS");
    /* C */
    opens=model.opens;closes=model.closes;unmaps=shm_host.unmaps;
    unsigned refused=model.unmap_refused,requests=model.unmap_requests;
    rc=wglCreateContext(model.dc);assert(rc && wglMakeCurrent(model.dc,rc) && gl_current()->mesa_private);
    assert(shm_host.views==views+1);
    uint32_t first=shm_host.last_base;
    assert(lost_frame(0));
    model.unmap_eacces=1;
    assert(wglMakeCurrent(0,0) && wglDeleteContext(rc));   /* the UNMAP ran, then EACCES: the device is lost */
    assert(model.unmap_refused==refused+1 && !model.unmap_eacces && model.unmap_requests==requests+1);
    assert(shm_host.unmaps==unmaps+1 && shm_host.views==views && shm_host.records==records);
    assert(model.opens==opens+1 && model.closes==closes+1 && !model.service->drm);
    rc=wglCreateContext(model.dc);assert(rc && wglMakeCurrent(model.dc,rc) && gl_current()->mesa_private);
    uint32_t second=shm_host.last_base;frame=0;
    int mapped=!shm_host_view_frame(second,0,&frame);
    if(second!=first || shm_host.views!=views+1 || shm_host.unmaps!=unmaps+1 || model.unmap_requests!=requests+1 || !mapped)
        fprintf(stderr,"shared map C: view %#x/%#x views %u/%u unmaps %u/%u UNMAP requests %u/%u mapped %d\n",second,first,
                shm_host.views,views+1,shm_host.unmaps,unmaps+1,model.unmap_requests,requests+1,mapped);
    assert(second==first && model.opens==opens+2);   /* first fit: the released address again */
    assert(shm_host.views==views+1 && shm_host.unmaps==unmaps+1 && model.unmap_requests==requests+1);   /* dropped, no request */
    assert(mapped && frame==SHM_HOST_SAREA_FRAME);
    *sarea_word(module,0)=0;
    unsigned shown=model.presents;
    assert(lost_frame(0) && model.presents==shown+1);
    assert(*sarea_word(module,0) && *sarea_word((unsigned char *)(uintptr_t)second,0)==*sarea_word(module,0));
    assert(wglMakeCurrent(0,0) && wglDeleteContext(rc) && !model.service->drm);
    assert(shm_host.views==views && shm_host.unmaps==unmaps+2 && model.unmap_requests==requests+2 && shm_host.records==records);
    printf("production SAREA map: an UNMAP that ran and was answered EACCES is kept, the next context's view at the same "
           "address (%#x, first fit) is not unmapped by it (no request), the lock reaches the module's SAREA, records and "
           "views back to baseline PASS\n",second);
    /* D */
    unmaps=shm_host.unmaps;
    rc=wglCreateContext(model.dc);assert(rc && wglMakeCurrent(model.dc,rc) && gl_current()->mesa_private);
    kept=lost_texture(0x5a);   /* D': uploaded, so a replay (sdk/mesa/device.c resume) would write it again */
    assert(lost_frame(kept));
    uint32_t mine=*sarea_word(module,0);
    assert(mine && !(mine&0xc0000000u));   /* this client's context, released */
    unsigned locks=model.kernel_locks,contended=model.lock_contended,ages=model.ages,uploads=model.uploads;
    unsigned resumed=rebound_records;
    model.master_context=mine+1;model.master_holds=3;*sarea_word(module,0)=0x80000000u|model.master_context;
    shown=model.presents;
    assert(lost_frame(kept) && model.presents==shown+1);
    if(model.lock_contended!=contended+3 || model.kernel_locks!=locks+1 || *sarea_word(module,0)!=mine ||
       model.ages!=ages || model.uploads!=uploads)
        fprintf(stderr,"shared map D: contended %u/%u kernel locks %u/%u module lock %#x/%#x AGES %u/%u uploads %u/%u\n",
                model.lock_contended,contended+3,model.kernel_locks,locks+1,*sarea_word(module,0),mine,model.ages,ages,
                model.uploads,uploads);
    assert(model.lock_contended==contended+3 && !model.master_holds);
    assert(model.kernel_locks==locks+1 && *sarea_word(module,0)==mine);   /* granted by the kernel after the master's release */
    /* D' (fx-recland Part 2, review r1 finding 2): the module's contention
     * answer (the word held and contended after it) is not a lease pause:
     * no AGES probe, no replay of the uploaded texture, no rebound. */
    assert(model.ages==ages && model.uploads==uploads && rebound_records==resumed);
    puts("production SAREA map: the kernel lock contended by the master (CONT published, EAGAIN), the device leaves the "
         "answer to the loader's wait (3 refusals, then one LOCK granted; D': zero AGES probes, zero replayed uploads), "
         "the frame shown, the word released PASS");
    /* E */
    *sarea_word(module,0)=model.master_context;   /* the master held it last */
    locks=model.kernel_locks;unsigned refusals=model.composed_refusals;
    model.composing=1;
    (void)lost_frame(0);
    model.composing=0;
    if(model.composed_refusals==refusals || model.kernel_locks!=locks || *sarea_word(module,0)!=mine)
        fprintf(stderr,"shared map E: refusals %u/%u kernel locks %u/%u module lock %#x/%#x\n",model.composed_refusals,
                refusals,model.kernel_locks,locks,*sarea_word(module,0),mine);
    assert(model.composed_refusals>refusals && model.kernel_locks==locks && *sarea_word(module,0)==mine);
    shown=model.presents;
    assert(lost_frame(0) && model.presents==shown+1);
    w32_glDeleteTextures(1,&kept);
    assert(wglMakeCurrent(0,0) && wglDeleteContext(rc) && !model.service->drm);
    assert(shm_host.views==views && shm_host.unmaps==unmaps+1 && shm_host.records==records);
    model.master_context=0;model.shared_map=0;
    puts("production SAREA map: a covered lease with the word last held by another context: the loader takes the unheld "
         "word through its live view (no kernel LOCK), the work set aside, the next frame shown, views back to "
         "baseline PASS");
}
/* fx-recland Part 2: libdrm's lock entries (sdk/mesa/dri_platform.c) and the
 * loader descriptors (cm_dri_open gives the lowest free one). */
extern int drmGetLock(int fd,unsigned int context,int flags);
extern int drmUnlock(int fd,unsigned int context);
const struct cm_display *cm_dri_display(int);
static unsigned dri_fds(void) { unsigned n=0;for(int fd=0x4300;fd<0x4310;fd++) n+=cm_dri_display(fd)!=NULL;return n; }
static int dri_fd(unsigned nth) {
    for(int fd=0x4300;fd<0x4310;fd++) if(cm_dri_display(fd) && !nth--) return fd;
    return -1;
}
static uint32_t word_now(volatile uint32_t *w) { return __atomic_load_n(w,__ATOMIC_ACQUIRE); }
static void word_set(volatile uint32_t *w,uint32_t v) { __atomic_store_n(w,v,__ATOMIC_RELEASE); }
#define LOCK_HELD 0x80000000u
#define LOCK_CONT 0x40000000u
/* The current context's swap control (loader.c cm_swap_control: the
 * family's swap_interval(-1)): 0 without an interrupt (dri_platform.c
 * cm_dri_swap_interval: irq 0 is -ENOTSUP), 1 with one. */
static int interval_answer(void) { return cm_swap_control(gl_mesa_context(gl_current()))?1:0; }
/* F (fx-recland Part 2, review r1 finding 1, steps 1-5): a second GL context
 * of the process while its one shared device (opengl32 mesa.c:69,
 * :878-908) serves no request.
 *  1. Context 1 on a live device: one ADD_CTX reaches the module.
 *  2. paused: the lease composes (display_present.c admission answers
 *     EAGAIN), context 1's next request pauses the device; lost: the
 *     accelerator stop retires the client (EACCES), and the reopen's OPEN
 *     answers EBUSY (the lease still activating), so the device stays lost.
 *  3. Context 2 is created on the same device: it succeeds, takes the area's
 *     cached kernel context (no second ADD_CTX: the device would set it
 *     aside and answer 0), and its interrupt answer is context 1's (a
 *     WAIT_VBLANK set aside answers 0, not the kernel's answer).
 *  4. paused: after the cover, context 2's drmGetLock/drmUnlock reach the
 *     kernel (the word goes HELD|ctx, then ctx), and its own frame sends its
 *     hHWContext to the kernel's LOCK: context 1's identity (module_core
 *     refuses another, -EINVAL, and the loader aborts). lost: after the
 *     reopen both contexts lock through the retired view, no kernel LOCK
 *     names the retired identity; then item 4 (review r1 finding 5): a
 *     context created after the reopen maps the live SAREA and asks the new
 *     client's ADD_CTX, and its frame takes the kernel's LOCK; a share peer
 *     of a retired-area context stays on that area (texture lists are per
 *     area, unichrome.c), and wglShareLists across areas is refused.
 * Without the cache (unichrome.c kernel_context) step 3 fails. */
/* A frame while the device's OPEN answers EBUSY: its swap's follow() is 0
 * and the frame goes nowhere (mesa.c), so USER gets no report. */
static BOOL activating_frame(GLuint t) {
    mesa_presented.activating=1;BOOL shown=lost_frame(t);mesa_presented.activating=0;return shown;
}
static void second_context_case(int lost) {
    const char *how=lost?"lost (EACCES)":"paused (EAGAIN)";
    model.shared_map=1;
    volatile uint32_t *word=(volatile uint32_t *)(void *)shm_host_frame(SHM_HOST_SAREA_FRAME);
    unsigned views=shm_host.views;int records=shm_host.records;
    unsigned adds=model.kernel_contexts,opens=model.opens,closes=model.closes,lost_seen=lost_records;
    assert(!dri_fds());
    /* 1 */
    word_set(word,0);
    HGLRC rc1=wglCreateContext(model.dc);assert(rc1 && wglMakeCurrent(model.dc,rc1) && gl_current()->mesa_private);
    assert(lost_frame(0) && model.opens==opens+1 && model.kernel_contexts==adds+1);
    uint32_t ctx=model.add_ctx_answer;
    assert(ctx==model.opens && model.lock_context==ctx && word_now(word)==ctx);
    int irq1=interval_answer();
    /* 2 */
    if(!lost) {
        unsigned refusals=model.composed_refusals;
        model.composing=1;(void)lost_frame(0);
        assert(model.composed_refusals>refusals);
    } else {
        model.open_busy=1;
        assert(!drm_close_service(model.service) && model.closes==closes+1);
        for(unsigned f=0;f<2;f++) (void)activating_frame(0);
        assert(lost_records==lost_seen+1 && model.opens==opens+1);
    }
    /* 3 */
    HGLRC rc2=wglCreateContext(model.dc);assert(rc2);
    BOOL bound=wglMakeCurrent(model.dc,rc2);
    int created=bound && gl_current()->mesa_private;
    if(!created || model.kernel_contexts!=adds+1 || dri_fds()!=2)
        fprintf(stderr,"second context %s: bound %d created %d ADD_CTX %u/%u descriptors %u\n",how,bound,created,
                model.kernel_contexts,adds+1,dri_fds());
    assert(created && model.kernel_contexts==adds+1 && dri_fds()==2);
    int fd2=dri_fd(1);assert(fd2==0x4301);
    int irq2=interval_answer();
    if(irq2!=irq1) fprintf(stderr,"second context %s: interval answer %d, context 1 %d\n",how,irq2,irq1);
    assert(irq2==irq1);
    (void)(lost ? activating_frame(0) : lost_frame(0));   /* set aside */
    unsigned locks=model.kernel_locks,unlocks=model.kernel_unlocks;
    if(!lost) {
        /* 4 */
        model.composing=0;
        assert(!drmGetLock(fd2,ctx,0));
        assert(model.kernel_locks==locks+1 && model.lock_context==ctx && word_now(word)==(LOCK_HELD|ctx));
        assert(!drmUnlock(fd2,ctx));
        assert(model.kernel_unlocks==unlocks+1 && word_now(word)==ctx);
        word_set(word,ctx+7);   /* another context held it last: Mesa's DRM_CAS fails, drmGetLock runs */
        locks=model.kernel_locks;unsigned shown=model.presents;
        assert(lost_frame(0) && model.presents==shown+1);
        if(model.kernel_locks!=locks+1 || model.lock_context!=ctx || word_now(word)!=ctx)
            fprintf(stderr,"second context %s: kernel locks %u/%u LOCK context %u/%u word %#x\n",how,model.kernel_locks,
                    locks+1,model.lock_context,ctx,word_now(word));
        assert(model.kernel_locks==locks+1 && model.lock_context==ctx && word_now(word)==ctx);
        assert(wglMakeCurrent(model.dc,rc1) && lost_frame(0));
        assert(wglMakeCurrent(0,0) && wglDeleteContext(rc2) && wglDeleteContext(rc1) && !model.service->drm);
        assert(shm_host.views==views && shm_host.records==records && !dri_fds());
        printf("second GL context %s: created on the cached kernel context %u (one ADD_CTX), interrupt answer %d as "
               "context 1's, after the cover its LOCK/UNLOCK reach the kernel (word HELD|ctx, then ctx) and its frame "
               "locks with context 1's identity PASS\n",how,ctx,irq2);
        model.shared_map=0;return;
    }
    /* 4, lost: the reopen */
    model.open_busy=0;
    unsigned rebound=rebound_records;
    for(unsigned f=0;f<2 && rebound_records==rebound;f++) (void)lost_frame(0);
    assert(rebound_records==rebound+1 && model.opens==opens+2);
    locks=model.kernel_locks;
    assert(lost_frame(0));
    assert(wglMakeCurrent(model.dc,rc1) && lost_frame(0));
    assert(model.kernel_locks==locks);   /* both on the retired view */
    /* item 4: a context created after the reopen */
    assert(wglMakeCurrent(model.dc,rc2));
    GLuint shared_texture=lost_texture(0x3c);
    assert(lost_frame(shared_texture));
    assert(wglMakeCurrent(0,0));
    unsigned views_now=shm_host.views;
    word_set(word,0);
    HGLRC rc3=wglCreateContext(model.dc);assert(rc3 && wglMakeCurrent(model.dc,rc3) && gl_current()->mesa_private);
    uint32_t ctx3=model.add_ctx_answer;
    if(model.kernel_contexts!=adds+2 || shm_host.views!=views_now+1 || ctx3!=model.opens)
        fprintf(stderr,"post-reopen context: ADD_CTX %u/%u views %u/%u context %u/%u\n",model.kernel_contexts,adds+2,
                shm_host.views,views_now+1,ctx3,model.opens);
    assert(model.kernel_contexts==adds+2 && shm_host.views==views_now+1 && ctx3==model.opens && ctx3!=ctx);
    locks=model.kernel_locks;
    assert(lost_frame(0));
    if(model.kernel_locks!=locks+1 || model.lock_context!=ctx3 || word_now(word)!=ctx3)
        fprintf(stderr,"post-reopen context: kernel locks %u/%u LOCK context %u/%u word %#x\n",model.kernel_locks,locks+1,
                model.lock_context,ctx3,word_now(word));
    assert(model.kernel_locks==locks+1 && model.lock_context==ctx3 && word_now(word)==ctx3);
    assert(wglMakeCurrent(0,0));
    assert(!wglShareLists(rc2,rc3));   /* two areas: the share would split a texture list */
    HGLRC rc4=wglCreateContext(model.dc);assert(rc4 && wglShareLists(rc2,rc4));
    adds=model.kernel_contexts;views_now=shm_host.views;locks=model.kernel_locks;
    assert(wglMakeCurrent(model.dc,rc4) && gl_current()->mesa_private && w32_glIsTexture(shared_texture));
    assert(lost_frame(shared_texture));
    if(model.kernel_contexts!=adds || shm_host.views!=views_now || model.kernel_locks!=locks)
        fprintf(stderr,"share peer after the reopen: ADD_CTX %u/%u views %u/%u kernel locks %u/%u\n",model.kernel_contexts,
                adds,shm_host.views,views_now,model.kernel_locks,locks);
    assert(model.kernel_contexts==adds && shm_host.views==views_now && model.kernel_locks==locks);
    /* The share group's texture list is the area's: a texture created by the
     * peer (its ALLOCMEM recorded on the peer's area) is uploaded by the
     * other context's commands only when both are on one area. */
    GLuint peer_texture=lost_texture(0x77);
    assert(wglMakeCurrent(model.dc,rc2) && lost_frame(peer_texture));
    uint32_t peer_base=lost_base();
    if(!lost_texels(peer_base,0x77)) fprintf(stderr,"share peer after the reopen: texture %#x not uploaded\n",peer_base);
    assert(lost_texels(peer_base,0x77));
    w32_glDeleteTextures(1,&peer_texture);
    w32_glDeleteTextures(1,&shared_texture);
    /* A second stop and reopen with two areas, the retired one and rc3's
     * live one: every area goes with the old client (unichrome.c
     * unichrome_reopened), so a context created then maps the live SAREA
     * and asks the new client's ADD_CTX instead of naming rc3's dead
     * identity (the new client's LOCK would answer -EINVAL). */
    assert(wglMakeCurrent(model.dc,rc3));
    rebound=rebound_records;
    assert(!drm_close_service(model.service));
    for(unsigned f=0;f<3 && rebound_records==rebound;f++) (void)lost_frame(0);
    assert(rebound_records==rebound+1 && model.opens==opens+3);
    locks=model.kernel_locks;
    assert(lost_frame(0) && model.kernel_locks==locks);   /* rc3 on its retired view now */
    assert(wglMakeCurrent(0,0));
    adds=model.kernel_contexts;views_now=shm_host.views;
    word_set(word,0);
    HGLRC rc5=wglCreateContext(model.dc);assert(rc5 && wglMakeCurrent(model.dc,rc5) && gl_current()->mesa_private);
    uint32_t ctx5=model.add_ctx_answer;
    if(model.kernel_contexts!=adds+1 || shm_host.views!=views_now+1 || ctx5!=model.opens)
        fprintf(stderr,"context after the second reopen: ADD_CTX %u/%u views %u/%u context %u/%u\n",model.kernel_contexts,
                adds+1,shm_host.views,views_now+1,ctx5,model.opens);
    assert(model.kernel_contexts==adds+1 && shm_host.views==views_now+1 && ctx5==model.opens);
    locks=model.kernel_locks;
    assert(lost_frame(0) && model.kernel_locks==locks+1 && model.lock_context==ctx5 && word_now(word)==ctx5);
    assert(wglMakeCurrent(0,0) && wglDeleteContext(rc5) && wglDeleteContext(rc4) && wglDeleteContext(rc3) &&
           wglDeleteContext(rc2) && wglDeleteContext(rc1) && !model.service->drm);
    assert(shm_host.views==views && shm_host.records==records && !dri_fds());
    printf("second GL context %s: created on the cached kernel context %u (one ADD_CTX), interrupt answer %d as context "
           "1's; after the reopen both lock through the retired view (no kernel LOCK); a context created then maps the "
           "live SAREA, asks ADD_CTX (%u) and takes the kernel's LOCK; a share peer of a retired-area context stays on "
           "it, wglShareLists across areas refused; after a second reopen both areas are retired and a new context "
           "asks ADD_CTX (%u) PASS\n",how,ctx,irq2,ctx3,ctx5);
    model.shared_map=0;
}
/* G (fx-recland Part 2, review r1 finding 3): two loader contexts of one
 * device share the kernel context (one per file, via_drm/module.c:913), so
 * the word cannot tell them apart. B's drmGetLock runs on a thread while A
 * holds the word; after 100 ms B must still wait and the word be A's, then
 * A releases (the word stored back, as Mesa's DRM_CAS release or the
 * kernel's free; only A's thread is idle meanwhile, so the device is never
 * entered by two threads: opengl32's process lock keeps it so) and B gets
 * the word. Cases: live with A recorded (B waits without a request); live
 * with A's hold taken by Mesa's DRM_CAS fast path (the review's probe: B's
 * LOCK meets HELD, the module publishes CONT and refuses, the device leaves
 * the answer to the loader's wait, no AGES, no replay); covered with A's
 * fast-path hold (B's LOCK set aside: the held word is never taken; before
 * Part 2: BOTH HOLD); covered with A recorded and released by its own
 * drmUnlock. Then the frees (the review's two probes), Mesa's repeated
 * lock sequences on one context (no self-wait, with stale records), and
 * frames alternating on both contexts, live and covered. A watchdog ends
 * the run if anything waits for ever. */
static int g_fd,g_done,g_result,g_stop;static uint32_t g_ctx;
static void g_sleep_ms(unsigned ms) { struct timespec t={ms/1000u,(long)(ms%1000u)*1000000L};(void)nanosleep(&t,NULL); }
static void *g_lock(void *p) { (void)p;g_result=drmGetLock(g_fd,g_ctx,0);__atomic_store_n(&g_done,1,__ATOMIC_RELEASE);return NULL; }
static void *g_watchdog(void *p) {
    (void)p;
    for(unsigned tick=0;tick<1200;tick++) { if(__atomic_load_n(&g_stop,__ATOMIC_ACQUIRE)) return NULL; g_sleep_ms(100); }
    fputs("holder case: a lock wait did not end within 120 s (self-wait or lost release)\n",stderr);abort();
}
static void g_contend(const char *name,volatile uint32_t *word,int fd,uint32_t ctx,uint32_t held,int unlock_fd) {
    pthread_t t;g_fd=fd;g_ctx=ctx;g_result=-1;__atomic_store_n(&g_done,0,__ATOMIC_RELEASE);
    assert(!pthread_create(&t,NULL,g_lock,NULL));
    g_sleep_ms(100);
    int early=__atomic_load_n(&g_done,__ATOMIC_ACQUIRE);uint32_t seen=word_now(word);
    if(early || seen!=held)
        fprintf(stderr,"holder %s: B returned %d (result %d), word %#x, A's %#x -> %s\n",name,early,g_result,seen,held,
                early?"BOTH HOLD":"word changed");
    assert(!early && seen==held);
    if(unlock_fd<0) word_set(word,ctx);
    else assert(!drmUnlock(unlock_fd,ctx));
    for(unsigned i=0;i<10000 && !__atomic_load_n(&g_done,__ATOMIC_ACQUIRE);i++) g_sleep_ms(1);
    if(!__atomic_load_n(&g_done,__ATOMIC_ACQUIRE)) { fprintf(stderr,"holder %s: B never took the word (%#x)\n",name,word_now(word));abort(); }
    assert(!pthread_join(t,NULL) && !g_result);
    assert(word_now(word)==(LOCK_HELD|ctx));
}
static void holder_case(void) {
    model.shared_map=1;
    volatile uint32_t *word=(volatile uint32_t *)(void *)shm_host_frame(SHM_HOST_SAREA_FRAME);
    unsigned views=shm_host.views;int records=shm_host.records;unsigned adds=model.kernel_contexts;
    pthread_t watchdog;g_stop=0;assert(!pthread_create(&watchdog,NULL,g_watchdog,NULL));
    assert(!dri_fds());
    word_set(word,0);
    HGLRC rc1=wglCreateContext(model.dc);assert(rc1 && wglMakeCurrent(model.dc,rc1) && gl_current()->mesa_private);
    GLuint texture=lost_texture(0x69);
    assert(lost_frame(texture));
    HGLRC rc2=wglCreateContext(model.dc);assert(rc2 && wglMakeCurrent(model.dc,rc2) && gl_current()->mesa_private);
    assert(lost_frame(0));
    assert(model.kernel_contexts==adds+1 && dri_fds()==2);   /* one ADD_CTX: one identity for both */
    int a=dri_fd(0),b=dri_fd(1);uint32_t ctx=model.add_ctx_answer;
    assert(a==0x4300 && b==0x4301 && word_now(word)==ctx);
    /* G1: live, A recorded */
    unsigned locks=model.kernel_locks,ages=model.ages,uploads=model.uploads,contended=model.lock_contended;
    assert(!drmGetLock(a,ctx,0) && word_now(word)==(LOCK_HELD|ctx) && model.kernel_locks==locks+1);
    g_contend("live, A recorded",word,b,ctx,LOCK_HELD|ctx,-1);
    assert(model.kernel_locks==locks+2 && model.lock_contended==contended);   /* B waited without a request */
    assert(!drmUnlock(b,ctx) && word_now(word)==ctx);
    puts("lock holder: live, A recorded: B waits without a request, then the kernel grants it PASS");
    /* G2: live, A's hold by Mesa's DRM_CAS (no record): the review's probe */
    locks=model.kernel_locks;contended=model.lock_contended;
    word_set(word,LOCK_HELD|ctx);
    g_contend("live, A unrecorded (review probe)",word,b,ctx,LOCK_HELD|LOCK_CONT|ctx,-1);
    if(model.kernel_locks!=locks+1 || model.lock_contended==contended || model.ages!=ages || model.uploads!=uploads)
        fprintf(stderr,"holder probe live: kernel locks %u/%u contended %u/%u AGES %u/%u uploads %u/%u\n",model.kernel_locks,
                locks+1,model.lock_contended,contended,model.ages,ages,model.uploads,uploads);
    assert(model.kernel_locks==locks+1 && model.lock_contended>contended && model.ages==ages && model.uploads==uploads);
    assert(!drmUnlock(b,ctx) && word_now(word)==ctx);
    puts("lock holder: live, A's DRM_CAS hold (review probe): B's LOCK refused with CONT, B waits (no pause, no AGES, no "
         "replay), then the kernel grants it: exclusive PASS");
    /* G2b: a covered lease admits the holder's UNLOCK by identity
     * (drm_holder_unlock): it reaches the module, the device stays live */
    unsigned unlocks=model.kernel_unlocks;ages=model.ages;
    assert(!drmGetLock(a,ctx,0) && word_now(word)==(LOCK_HELD|ctx));
    model.composing=1;
    assert(!drmUnlock(a,ctx) && word_now(word)==ctx && model.kernel_unlocks==unlocks+1);
    model.composing=0;
    assert(!drmGetLock(a,ctx,0) && !drmUnlock(a,ctx) && model.ages==ages);   /* no resume: never paused */
    puts("lock holder: a covered lease admits the holder's UNLOCK by identity: it reaches the module, no pause PASS");
    /* G3: covered, A's DRM_CAS hold: B's LOCK set aside */
    model.composing=1;locks=model.kernel_locks;
    word_set(word,LOCK_HELD|ctx);
    g_contend("covered, A unrecorded (review probe, set aside)",word,b,ctx,LOCK_HELD|ctx,-1);
    assert(model.kernel_locks==locks);
    assert(!drmUnlock(b,ctx) && word_now(word)==ctx);   /* set aside: freed through the view */
    puts("lock holder: covered, A's DRM_CAS hold (review probe set aside): the held word is never taken, B takes it "
         "after A's release: exclusive PASS");
    /* G4: covered, A recorded, released by its drmUnlock */
    assert(!drmGetLock(a,ctx,0) && word_now(word)==(LOCK_HELD|ctx));
    g_contend("covered, A recorded",word,b,ctx,LOCK_HELD|ctx,a);
    assert(model.kernel_locks==locks);
    assert(!drmUnlock(b,ctx) && word_now(word)==ctx);
    puts("lock holder: covered, A recorded: B waits, A's drmUnlock frees the word and the record, B takes it PASS");
    /* G5: frees (the review's probes) */
    word_set(word,LOCK_HELD|(ctx+1));
    assert(!drmUnlock(a,ctx) && word_now(word)==(LOCK_HELD|(ctx+1)));   /* set aside: another context's word stays */
    word_set(word,LOCK_HELD|LOCK_CONT|ctx);
    assert(!drmUnlock(a,ctx) && word_now(word)==ctx);
    model.composing=0;
    word_set(word,LOCK_HELD|(ctx+1));
    assert(drmUnlock(a,ctx)==-EINVAL && word_now(word)==(LOCK_HELD|(ctx+1)));   /* the module: uc_via_native_unlock */
    word_set(word,ctx);
    puts("lock holder: frees: HELD|ctx+1 kept (set aside and by the kernel), HELD|CONT|ctx back to ctx PASS");
    /* G6: one context's repeated sequences, live then covered (no self-wait) */
    for(unsigned covered=0;covered<2;covered++) {
        model.composing=covered;
        for(unsigned i=0;i<20;i++) {
            /* each entry's pair, and via_ioctl.c:913-915 (UNLOCK, yield, LOCK inside a held section) */
            assert(!drmGetLock(a,ctx,0) && word_now(word)==(LOCK_HELD|ctx));
            assert(!drmUnlock(a,ctx) && word_now(word)==ctx);
            assert(!drmGetLock(a,ctx,0) && !drmUnlock(a,ctx) && word_now(word)==ctx);
        }
        assert(!drmGetLock(a,ctx,0));word_set(word,ctx);   /* Mesa's DRM_CAS release: A's record stale */
        assert(!drmGetLock(a,ctx,0) && word_now(word)==(LOCK_HELD|ctx));word_set(word,ctx);   /* its own: no wait */
        assert(!drmGetLock(b,ctx,0) && word_now(word)==(LOCK_HELD|ctx));   /* a stale record never blocks the other */
        assert(!drmUnlock(b,ctx) && word_now(word)==ctx);
    }
    model.composing=0;
    puts("lock holder: repeated LOCK/UNLOCK sequences on one context, stale records of its own and of the other, live "
         "and covered: no self-wait PASS");
    /* G7: Mesa's own paths, both contexts alternating, live, covered, live */
    unsigned shown=model.presents;
    for(unsigned phase=0;phase<3;phase++) {
        model.composing=phase==1;
        for(unsigned i=0;i<6;i++) {
            assert(wglMakeCurrent(model.dc,i&1?rc2:rc1));
            BOOL swapped=lost_frame(i&1?0:texture);w32_glFinish();
            assert(phase==1 || swapped);
            assert(!(word_now(word)&LOCK_HELD));
        }
    }
    assert(model.presents>=shown+12);
    w32_glDeleteTextures(1,&texture);
    assert(wglMakeCurrent(0,0) && wglDeleteContext(rc2) && wglDeleteContext(rc1) && !model.service->drm);
    assert(shm_host.views==views && shm_host.records==records && !dri_fds());
    __atomic_store_n(&g_stop,1,__ATOMIC_RELEASE);assert(!pthread_join(watchdog,NULL));
    puts("lock holder: frames alternating on two contexts of one device, live, covered and live again: every frame "
         "ends with the word unheld PASS");
    model.shared_map=0;
}
static void lost_device(void) {
    static uint32_t pixels[640*480]; struct w32_dib dib=test_dib(pixels,640,480,32,0,1);
    assert(DeleteDC(model.dc));
    model.dc=w32_gdi_surface_dc(&dib,(POINT){0},0,0);assert(model.dc);
    PIXELFORMATDESCRIPTOR pfd={.nSize=40,.nVersion=1,.dwFlags=PFD_DRAW_TO_WINDOW|PFD_SUPPORT_OPENGL|PFD_DOUBLEBUFFER,
        .iPixelType=PFD_TYPE_RGBA,.cColorBits=32,.cDepthBits=24,.cStencilBits=8};
    int format=ChoosePixelFormat(model.dc,&pfd); assert(format && SetPixelFormat(model.dc,format,&pfd));
    model.qualified=1;model.no_lease=0;
    lost_case(LOST_RECOVERY);lost_case(LOST_MODE);lost_case(LOST_REVOKE);
    pause_case();   /* fx-chromefin part 16 */
    composed_case();   /* fx-chromefin part 17 */
    deferred_reopen_case();   /* fx-chromefin part 17 */
    replay_error_case(-ETIMEDOUT,"CPU transfer deadline");replay_error_case(-EIO,"engine fault");
    replay_error_case(-EINVAL,"dropped qualification");
    mismatch_case();
    shared_map_case();
    second_context_case(0);second_context_case(1);   /* fx-recland Part 2 */
    holder_case();   /* fx-recland Part 2 */
}
/* fx-gpuhist round 25 (lead decision 3): the Unichrome on an R5G6B5 16 bpp desktop. Mesa 7.11.2 via_screen.c
 * viaFillInModes builds 5:6:5 visuals at 16 bits, so the windowed context (opengl32 gl_module_window16 names family 5
 * by the QUERY) and the full-screen lease are hardware RGB565 contexts whose streams the copied verifier admits. */
static int desktop16(void) {
    model.token=11;model.generation=12;model.qualified=1;model.bpp=16;
    const struct drm_driver driver={.id = 5, .open = open_device, .close = close_device, .control = command,
        .transfer = transfer, .present = present, .present_window = present_window, .control_ref = command_ref,
        .control_out = control_out};
    const struct render3d_backend backend={.drm=&driver,.qualified=qualified};
    model.service=calloc(1,sizeof(*model.service));assert(model.service);
    model.service->backend=&backend;model.service->admission=true;model.service->generation=12;
    model.service->host=(struct render3d_host){.alloc=uc_allocate,.free=uc_deallocate};
    model.texture=calloc(1,uc_layout().texture_bytes);assert(model.texture);
    static uint16_t pixels[640*480]; struct w32_dib dib=test_dib(pixels,640,480,16,0,1);
    model.dc=w32_gdi_surface_dc(&dib,(POINT){0},0,0);assert(model.dc);
    PIXELFORMATDESCRIPTOR pfd={.nSize=40,.nVersion=1,.dwFlags=PFD_DRAW_TO_WINDOW|PFD_SUPPORT_OPENGL|PFD_DOUBLEBUFFER,
        .iPixelType=PFD_TYPE_RGBA,.cColorBits=16,.cDepthBits=16};
    int format=ChoosePixelFormat(model.dc,&pfd); assert(format && SetPixelFormat(model.dc,format,&pfd));
    window_model_case("Unichrome", model.dc, model.service, &model.opens, 1);
    assert(window_copies==4 && model.opens==1 && model.closes==1 && !model.presents && model.queries>=1 && !model.gpu.rejected);
    for(uint32_t y=0;y<768;y++) for(uint32_t x=0;x<1024;x++) {
        int in=(x>=100 && x<420 && y>=50 && y<530) || (x>=420 && x<740 && y>=50 && y<290);
        assert(screen16[y*1024+x]==(in?plane16(x-100,y-50):0));
    }
    /* The full-screen 16-bit lease: an RGB565/Z16 hardware context, frames presented, no software span. */
    model.opens=model.closes=0;model.gpu.triangles=model.gpu.blits=0;
    HGLRC rc=wglCreateContext(model.dc);assert(rc && wglMakeCurrent(model.dc,rc));
    assert(gl_current()->mesa_private && model.opens==1);
    GLint bits[4]={0};w32_glGetIntegerv(GL_RED_BITS,&bits[0]);w32_glGetIntegerv(GL_GREEN_BITS,&bits[1]);
    w32_glGetIntegerv(GL_BLUE_BITS,&bits[2]);w32_glGetIntegerv(GL_DEPTH_BITS,&bits[3]);
    assert(bits[0]==5 && bits[1]==6 && bits[2]==5 && bits[3]==16);
    w32_glViewport(0,0,640,480);w32_glEnable(GL_DEPTH_TEST);w32_glDepthFunc(GL_LEQUAL);
    for(unsigned frame=0;frame<3;frame++) {
        w32_glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);triangle();
        assert(w32_glGetError()==GL_NO_ERROR && w32_gl_swap(model.dc));
        struct cm_cost cost;cm_get_cost(gl_mesa_context(gl_current()),&cost);
        assert(!cost.error && !cost.fallback_mask && !cost.software_spans);
    }
    assert(model.presents==3 && model.gpu.triangles==3 && !model.gpu.rejected);
    assert(model.gpu.state[0][0x42]==(0x10000u|1280u));   /* HC_SubA_HDBFM: HC_HDBFM_RGB565 | pitch 1280 */
    assert(wglMakeCurrent(0,0) && wglDeleteContext(rc) && model.closes==1 && !model.service->drm);
    caps_extent_case(model.bpp==16?"Unichrome (16 bpp desktop)":"Unichrome",model.bpp,model.service); /* fx-gtad3d */
    assert(DeleteDC(model.dc));test_reset();free(model.texture);free(model.service);
    puts("WGL -> complete Unichrome on an R5G6B5 16 bpp desktop: QUERY names family 5, windowed 16-bit hardware context "
         "presented as two boxes per swap on the fake RGB565 screen, full-screen RGB565/Z16 lease with HC_HDBFM_RGB565 at "
         "pitch 1280, three GPU frames, zero software spans, nothing refused by the verifier PASS");
    return 0;
}
int main(int argc,char **argv) {
    setbuf(stdout,NULL);
    if(argc>1 && !strcmp(argv[1],"desktop16")) return desktop16();
    model.bpp=32;
    model.token=11;model.generation=12;model.qualified=1;
    const struct drm_driver driver={.id = 5, .open = open_device, .close = close_device, .control = command,
        .transfer = transfer, .present = present, .present_window = present_window, .control_ref = command_ref,
        .control_out = control_out};
    const struct render3d_backend backend={.drm=&driver,.qualified=qualified};
    model.service=calloc(1,sizeof(*model.service));assert(model.service);
    model.service->backend=&backend;model.service->admission=true;model.service->generation=12;
    model.service->host=(struct render3d_host){.alloc=uc_allocate,.free=uc_deallocate};
    model.texture=calloc(1,uc_layout().texture_bytes);assert(model.texture);
    static uint32_t pixels[640*480]; struct w32_dib dib=test_dib(pixels,640,480,32,0,1);
    model.dc=w32_gdi_surface_dc(&dib,(POINT){0},0,0);assert(model.dc);
    PIXELFORMATDESCRIPTOR pfd={.nSize=40,.nVersion=1,.dwFlags=PFD_DRAW_TO_WINDOW|PFD_SUPPORT_OPENGL|PFD_DOUBLEBUFFER,
        .iPixelType=PFD_TYPE_RGBA,.cColorBits=32,.cDepthBits=24,.cStencilBits=8};
    int format=ChoosePixelFormat(model.dc,&pfd); assert(format && SetPixelFormat(model.dc,format,&pfd));
    window_model_case("Unichrome", model.dc, model.service, &model.opens, 0); /* fx-d3dsav round 5 */
    /* fx-gpuhist round 24: the window case opened and closed one hardware client; its two swaps were two copies of
     * two boxes each, no full-screen PRESENT. The counters below start after it. */
    assert(window_copies==4 && model.opens==1 && model.closes==1 && !model.presents);
    model.opens=model.closes=0;model.gpu.triangles=model.gpu.blits=0;
    HGLRC rc=wglCreateContext(model.dc);assert(rc && wglMakeCurrent(model.dc,rc));
    open_sequence_first("Unichrome", "QOCO"); /* fx-gpumerge round 4: the window context OPEN/CLOSE */ /* fx-i740 round 6 */
    assert(gl_current()->mesa_private && model.opens==1);
    uint16_t gamma[768];
    w32_gdi_gamma_presenter(TRUE); /* Another software presenter cannot claim gamma for this GPU route. */
    assert(!GetDeviceGammaRamp(model.dc,gamma));w32_gdi_gamma_presenter(FALSE);
    GLint viewport[4]={0};w32_glGetIntegerv(GL_VIEWPORT,viewport);assert(viewport[2]==640 && viewport[3]==480);
    GLint alpha=-1,stencil=-1;w32_glGetIntegerv(GL_ALPHA_BITS,&alpha);w32_glGetIntegerv(GL_STENCIL_BITS,&stencil);
    assert(alpha==0 && stencil==8);
    printf("Mesa vendor=%s renderer=%s\n",w32_glGetString(GL_VENDOR),w32_glGetString(GL_RENDERER));
    w32_glViewport(0,0,640,480);
    w32_glEnable(GL_DEPTH_TEST);w32_glDepthFunc(GL_LEQUAL);w32_glEnable(GL_BLEND);
    w32_glBlendFunc(GL_SRC_ALPHA,GL_ONE_MINUS_SRC_ALPHA);
    GLuint textures[2];w32_glGenTextures(2,textures);
    printf("Mesa texture ids=%u,%u\n",textures[0],textures[1]);
    for(unsigned unit=0;unit<2;unit++) {
        unsigned side=unit?8:512;uint32_t *data=malloc(side*side*4);assert(data);
        for(unsigned i=0;i<side*side;i++) data[i]=0xffffffffu;
        w32_glActiveTextureARB(GL_TEXTURE0_ARB+unit);w32_glBindTexture(GL_TEXTURE_2D,textures[unit]);
        w32_glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);
        w32_glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
        w32_glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_REPEAT);
        w32_glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP);
        w32_glTexEnvi(GL_TEXTURE_ENV,GL_TEXTURE_ENV_MODE,GL_MODULATE);
        w32_glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA,side,side,0,GL_RGBA,GL_UNSIGNED_BYTE,data);
        w32_glEnable(GL_TEXTURE_2D);free(data);
    }
    unsigned uploaded=0;
    for(unsigned frame=0;frame<10;frame++) {
        w32_glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);triangle();
        assert(w32_glGetError()==GL_NO_ERROR && w32_gl_swap(model.dc));
        struct cm_cost cost;cm_get_cost(gl_mesa_context(gl_current()),&cost);
        assert(!cost.error && !cost.fallback_mask && !cost.software_spans);
        if(!frame) uploaded=model.uploaded;
        else assert(model.uploaded==uploaded);
    }
    printf("WGL costs: frames=%u triangles=%u upload=%u spans=%u\n",model.presents,model.gpu.triangles,uploaded,model.reads);
    assert(model.presents==10 && model.gpu.triangles==10 && uploaded==512u*512u*4u+8u*8u*4u);
    assert((model.gpu.state[3][0]&8) && model.gpu.state[0][0x15]==0x30000);
    HGLRC peer=wglCreateContext(model.dc);assert(peer && wglShareLists(rc,peer));
    assert(wglMakeCurrent(model.dc,peer) && w32_glIsTexture(textures[0]));
    w32_glViewport(0,0,640,480);w32_glBindTexture(GL_TEXTURE_2D,textures[0]);w32_glEnable(GL_TEXTURE_2D);
    triangle();assert(w32_glGetError()==GL_NO_ERROR && w32_gl_swap(model.dc));
    assert(model.gpu.triangles==11 && model.opens==1);
    assert(wglMakeCurrent(model.dc,rc) && wglDeleteContext(peer) && !model.closes);
    w32_glDeleteTextures(2,textures);
    assert(wglMakeCurrent(0,0) && wglDeleteContext(rc));assert(model.closes==1 && !model.service->drm);
    assert(DeleteDC(model.dc));
    model.dc=w32_gdi_surface_dc(&dib,(POINT){0},0,0);assert(model.dc);
    pfd.dwFlags&=~PFD_DOUBLEBUFFER;pfd.cDepthBits=16;pfd.cStencilBits=0;format=ChoosePixelFormat(model.dc,&pfd);
    assert(format && SetPixelFormat(model.dc,format,&pfd));
    rc=wglCreateContext(model.dc);assert(rc && wglMakeCurrent(model.dc,rc) && gl_current()->mesa_private);
    GLboolean double_buffer=1;w32_glGetBooleanv(GL_DOUBLEBUFFER,&double_buffer);assert(!double_buffer);
    w32_glViewport(0,0,640,480);triangle();w32_glFlush();assert(w32_glGetError()==GL_NO_ERROR);
    assert(model.presents==12 && model.gpu.triangles==12 && model.opens==2);
    unsigned swaps=model.gpu.blits;
    if(argc==1) assert(w32_gl_swap(model.dc) && model.gpu.blits==swaps && model.presents==13);
    assert(wglMakeCurrent(0,0) && wglDeleteContext(rc) && model.closes==2);
    model.qualified=0;rc=wglCreateContext(model.dc);assert(rc && wglMakeCurrent(model.dc,rc));
    assert(!gl_current()->mesa_private && model.opens==2);
    assert(GetDeviceGammaRamp(model.dc,gamma)); /* Existing software gamma remains available. */
    assert(wglMakeCurrent(0,0) && wglDeleteContext(rc));
    model.qualified=1;model.no_lease=1;
    rc=wglCreateContext(model.dc);assert(rc && wglMakeCurrent(model.dc,rc) && !gl_current()->mesa_private);
    GLuint texture;w32_glGenTextures(1,&texture);w32_glBindTexture(GL_TEXTURE_2D,texture);
    uint32_t pixel=0xff123456u;w32_glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA,1,1,0,GL_RGBA,GL_UNSIGNED_BYTE,&pixel);
    w32_glMatrixMode(GL_MODELVIEW);w32_glLoadIdentity();w32_glTranslatef(2,3,4);
    GLuint list=w32_glGenLists(1);w32_glNewList(list,GL_COMPILE);w32_glColor3f(.25f,.5f,.75f);w32_glEndList();
    model.no_lease=0;model.generation++;model.token++;
    model.service->generation=model.generation;
    GLfloat matrix[16]={0};w32_glGetFloatv(GL_MODELVIEW_MATRIX,matrix);
    assert(!gl_current()->mesa_private && model.opens==2 && matrix[12]==2 && matrix[13]==3 && matrix[14]==4);
    assert(w32_glIsTexture(texture) && w32_glIsList(list));
    assert(wglMakeCurrent(0,0) && wglMakeCurrent(model.dc,rc) && !gl_current()->mesa_private && model.opens==2);
    w32_glDeleteTextures(1,&texture);w32_glDeleteLists(list,1);
    assert(wglMakeCurrent(0,0) && wglDeleteContext(rc));
    /* fx-q3cpu round 5: every command crossed the transport's copies; the
     * ALLOCMEM replies came back (Mesa via_alloc_texture refuses index 0). */
    printf("Unichrome wire: %u CONTROL_REF, %u inline CONTROL, %u replies (%llu bytes), %llu data bytes read (%s build)\n",
        drm_model.refs,drm_model.controls,drm_model.replies,(unsigned long long)drm_model.replied,
        (unsigned long long)drm_model.data_read,sizeof(void *)==4 ? "32-bit" : "64-bit");
    assert(drm_model.replies>=2 && (sizeof(void *)==4 ? drm_model.refs && !drm_model.controls : drm_model.controls && !drm_model.refs));
    caps_extent_case(model.bpp==16?"Unichrome (16 bpp desktop)":"Unichrome",model.bpp,model.service); /* fx-gtad3d */
    lost_device(); /* fx-chromefin part 14 */
    assert(DeleteDC(model.dc));test_reset();free(model.texture);free(model.service);
    puts("WGL -> shared Mesa -> copied DRM verifier: Q3 states, 10 GPU frames, zero software spans, initial texture upload only, shared contexts, single/front flush with no back copy, permanent fallback provider/state across leases and rebinds PASS");
}
