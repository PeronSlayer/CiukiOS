/* Desktop side of the f5-08 atomic mode/lease transaction.
 * SPDX-License-Identifier: MIT */
#include "desktop.h"
#include <ciuki/present_abi.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
uint32_t desk_w32_record(void *,uint32_t);
/* fx-glwindow: W32_DISPLAY_DRAWABLE (present_abi.h). The record is copied
 * by the kernel before the call returns. */
int desk_drawable_kernel(struct desktop *d,struct ciuki_w32_display_args *a,struct ciuki_present_drawable *r)
{
    (void)d;
    a->address=(uint32_t)(uintptr_t)r;
    uint32_t status=desk_w32_record(a,sizeof(*a));
    return status ? ((int32_t)status<0 && status>=(uint32_t)-4095 ? (int32_t)status : -EIO) :
        a->error ? -(int)a->error : a->result ? 0 : -EIO;
}
int ciuki_win32_presenter_lease(struct desktop *d,uint32_t pid,int acquire,int mode,
    uint32_t w,uint32_t h,uint32_t bpp,uint32_t generation)
{
    d->v3_present_pause=ciuki_win32_presenter_pause;
    struct ciuki_w32_display_args a={.header={1,sizeof(a),W32_DISPLAY,0},
        .action=acquire ? W32_DISPLAY_GRANT : W32_DISPLAY_REVOKE,.pid=pid};
    if (acquire) {
        /* A replacement authenticates the old tuple. The kernel retains the
         * original desktop mode and never resumes desktop presentation. */
        if (d->v3_lease_state==1 && d->v3_lease_pid==pid) {
            a.token=d->v3_lease_tuple.token;
            a.generation=d->v3_lease_tuple.generation;
        }
        if (!w || !h || w>2048 || h>2048 || (bpp!=8 && bpp!=16 && bpp!=32)) return -EINVAL;
        a.mode=(uint32_t)mode;
        a.surface=(struct ciuki_present_surface){w,h,w*(bpp/8),w*h*(bpp/8),
            bpp==8 ? CIUKI_PRESENT_INDEX8 : bpp==16 ? CIUKI_PRESENT_RGB565 : CIUKI_PRESENT_XRGB8888};
        /* fx-hlplay round 4: a 16-bit lease takes the mode's own layout
         * (XRGB1555 on a 5:5:5 mode); the granted surface, format included,
         * goes to the client in the lease event. */
        if (bpp==16) a.first=W32_DISPLAY_GRANT_NATIVE16;
    } else {
        a.token=d->v3_lease_tuple.token; a.generation=d->v3_lease_tuple.generation;
        if (!a.token || !a.generation) return -EACCES;
    }
    uint32_t status=desk_w32_record(&a,sizeof(a));
    d->v3_transition_sets=a.count;
    int error=status ? ((int32_t)status<0 && status>=(uint32_t)-4095 ? (int32_t)status : -EIO) :
        a.error ? -(int)a.error : a.result ? 0 : -EIO;
    /* Teardown, DOS takeover or the first-frame watchdog may already have
     * revoked this tuple. EACCES alone is insufficient: prove the desktop's
     * display grant is usable again before permitting a repaint. */
    if (!acquire && error==-EACCES && d->display_info) {
        struct ciuki_framebuffer_info fb;
        if (!d->display_info(d->display,&fb)) error=0;
    }
    /* A failed replacement can have restored the application through a
     * new mapping. Its authenticated retained tuple is returned with the
     * error; update it before resume/regrant, without reporting success. */
    bool retained=error && acquire && d->v3_lease_state==1 && d->v3_lease_pid==pid &&
        a.token==d->v3_lease_tuple.token && a.generation && a.mode==d->v3_lease_tuple.mode &&
        a.surface.width==d->v3_lease_tuple.surface.width &&
        a.surface.height==d->v3_lease_tuple.surface.height &&
        a.surface.format==d->v3_lease_tuple.surface.format;
    if (acquire && (!error || retained)) {
        d->v3_lease_tuple.token=a.token;d->v3_lease_tuple.generation=a.generation;
        d->v3_lease_tuple.mode=a.mode;d->v3_lease_tuple.scale=a.scale;
        d->v3_lease_tuple.surface=a.surface;
        /* The kernel hid the hardware cursor before granting (display_present). */
        d->hw_cursor=d->hw_cursor_shown=0;d->cursor_loaded=DESK_CURSOR_COUNT;d->cursor_valid=0;
        d->cursor_dirty=1;   /* fx-gamecursor: the leased program's pointer at the next turn */
    }
    if (!acquire && !error) {
        d->display_recovery_after=0;
        desk_display_recovery_poll(d);
    }
    if (!acquire || error) {
        d->scanout_valid=d->frame_valid=0;d->cursor_valid=0;
        desk_damage_add(&d->damage,(struct desk_box){0,0,(int)d->width,(int)d->height},d->width,d->height);
    }
    /* fx-q3lease3: a revoke refused because the console belongs to the
     * secure desktop is retried each second until it returns; record the
     * first refusal of a tuple only. */
    static uint32_t quiet_token;
    bool quiet=!acquire && error==-EPERM && a.token && a.token==quiet_token;
    quiet_token=!acquire && error==-EPERM ? a.token : 0;
    if (!quiet)
        fprintf(stderr,"[win32] display lease=%s pid=%u serial=%u token=%u generation=%u mode=%u result=%d\n",
            acquire ? "grant" : "revoke",pid,generation,a.token,a.generation,a.mode,error);
    return error;
}
int ciuki_win32_presenter_pause(struct desktop *d, int pause)
{
    struct ciuki_w32_display_args a={.header={1,sizeof(a),W32_DISPLAY,0},
        .action=W32_DISPLAY_COMPOSE,.pid=d->v3_lease_pid,.first=(uint32_t)pause,
        .token=d->v3_lease_tuple.token,.generation=d->v3_lease_tuple.generation};
    uint32_t status=desk_w32_record(&a,sizeof(a));
    return status ? ((int32_t)status<0 && status>=(uint32_t)-4095 ? (int32_t)status : -EIO) :
        a.error ? -(int)a.error : a.result ? 0 : -EIO;
}
void desk_w32_presenter_poll(struct desktop *d)
{
    if (!d->display_info) return;
    if (d->v3_lease_state==3) {
        /* The kernel watchdog may have completed its last recovery attempt
         * after our last reply. Reconcile only after proof of usable desktop
         * ownership; never keep issuing the refused hardware transaction. */
        if (d->now_ns<d->v3_revoke_after) return;
        d->v3_revoke_after=d->now_ns+1000000000ull;
        struct ciuki_framebuffer_info fb;
        if (d->display_info(d->display,&fb)) return;
        d->v3_lease_state=2; d->v3_revoke_after=0;
        desk_v3_revoke(d);
        return;
    }
    if (d->v3_lease_state!=1) return;
    if (d->v3_lease_composed) {
        /* A framebuffer query succeeds while we compose, also after a
         * kernel-side revoke. Revalidate the retained tuple explicitly. */
        int error=ciuki_win32_presenter_pause(d,1);
        if (error && error!=-EBUSY && error!=-EAGAIN) desk_v3_lease_failed(d,error);
        return;
    }
    struct ciuki_framebuffer_info fb;
    if (!d->display_info(d->display,&fb)) {
        /* Successful grant query means the kernel has resumed desktop
         * ownership. Keep composition paused until synchronous reconciliation. */
        int error=d->now_ns-d->v3_lease_started>=10000000000ull ? -ETIMEDOUT : -EIO;
        desk_v3_lease_failed(d,error);
    }
}

int desk_w32_capture(struct desktop *d, uint32_t **pixels, unsigned *width, unsigned *height)
{
    *pixels=NULL;
    if (d->v3_lease_state!=1) return -EACCES;
    struct ciuki_w32_display_args a={.header={1,sizeof(a),W32_DISPLAY,0},
        .action=W32_DISPLAY_CAPTURE,.pid=d->v3_lease_pid,
        .token=d->v3_lease_tuple.token,.generation=d->v3_lease_tuple.generation};
    uint32_t status=desk_w32_record(&a,sizeof(a));
    if (status || a.error || !a.result) return a.error ? -(int)a.error : -EIO;
    if (!a.surface.width || !a.surface.height || a.surface.width>2048 || a.surface.height>2048 ||
        a.surface.size!=a.surface.width*a.surface.height*4) return -EIO;
    unsigned w=a.surface.width,h=a.surface.height,bytes=a.surface.size;
    uint32_t *copy=malloc(bytes); if (!copy) return -ENOMEM;
    a.surface=(struct ciuki_present_surface){0}; a.count=bytes;
    a.address=(uint32_t)(uintptr_t)copy; a.result=a.error=0;
    status=desk_w32_record(&a,sizeof(a));
    if (status || a.error || !a.result) { free(copy); return a.error ? -(int)a.error : -EIO; }
    *pixels=copy; *width=w; *height=h;
    return 0;
}
