/* SPDX-License-Identifier: MIT
 * Original nouveau CRTC shadows through the shared upstream Render/rotate
 * service. Included by both typed full-driver compositions. */
#include "xf86Crtc.h"
#include "xddx_render.h"
#include "xddx_events.h"
#include "xddx_drm.h"
#include <xf86drmMode.h>
static int nouveau_rotation_test(struct xddx *port)
{
    ScrnInfoPtr scrn=port->current->scrn;
    ScreenPtr screen=&port->current->screen;
    xf86CrtcConfigPtr cfg=XF86_CRTC_CONFIG_PTR(scrn);
    xf86CrtcPtr crtc=NULL;
    int index=0;
    for (;index<cfg->num_crtc;index++) if (cfg->crtc[index]->enabled) { crtc=cfg->crtc[index];break; }
    CHECK(crtc && xddx_picture_screen(screen));
    /* The DDX's own master: NVPreInitDRM's DRIOpenDRMMaster/DRIMasterFD are
     * the server's KMS master (native_driver.c, PATCHES.md N-DRIMASTER). The
     * 1.7.7 DRI1 DRIMasterFD reads an entity private that only its own
     * DRIOpenDRMMaster creates, which never runs for a nouveau screen. */
    int fd=xddx_kms_master_fd(scrn);
    drmModeResPtr resources=drmModeGetResources(fd);
    CHECK(resources && index<resources->count_crtcs);
    uint32_t id=resources->crtcs[index];drmModeFreeResources(resources);
    drmModeCrtcPtr state=drmModeGetCrtc(fd,id);
    CHECK(state && state->mode_valid);
    uint32_t original=state->buffer_id;drmModeFreeCrtc(state);
    DisplayModeRec mode=crtc->mode;
    unsigned w=(unsigned)mode.HDisplay,h=(unsigned)mode.VDisplay;
    uint32_t *frame=malloc((size_t)w*h*4);
    CHECK(frame);
    for (unsigned y=0;y<h;y++) for (unsigned x=0;x<w;x++)
        frame[y*w+x]=((x*0x010203u)^(y*0x030201u)^0x00405060u)&0xffffff;
    CHECK(!xddx_image(port,0,0,(int)w,(int)h,frame,(int)w*4,GXcopy));
    free(frame);
    static const Rotation rotations[]={RR_Rotate_90,RR_Rotate_180,RR_Rotate_270,RR_Rotate_0|RR_Reflect_X};
    void *first=NULL;
    unsigned checked=0;
    for (unsigned r=0;r<sizeof(rotations)/sizeof(*rotations);r++) {
        CHECK(xf86CrtcSetMode(crtc,&mode,rotations[r],0,0) && !nouveau_ddx_fault(port));
        CHECK(crtc->rotatedData && cfg->rotation_damage);
        if (!first) first=crtc->rotatedData;
        else CHECK(crtc->rotatedData==first); /* same-size shadow retained */
        state=drmModeGetCrtc(fd,id);
        CHECK(state && state->mode_valid && state->buffer_id && state->buffer_id!=original);
        drmModeFreeCrtc(state);
        CHECK(xddx_dispatch(port)>=0 && !nouveau_ddx_sync(port) && crtc->rotatedPixmap);
        PixmapPtr shadow=crtc->rotatedPixmap;
        void *saved;
        CHECK(!xddx_exa_prepare_cpu(shadow,EXA_PREPARE_SRC,&saved));
        for (unsigned y=0;y<h;y+=h/7+1) for (unsigned x=0;x<w;x+=w/9+1) {
            int sx=(int)x,sy=(int)y;
            if (r==0) { sx=(int)h-1-(int)y;sy=(int)x; }
            else if (r==1) { sx=(int)w-1-(int)x;sy=(int)h-1-(int)y; }
            else if (r==2) { sx=(int)y;sy=(int)w-1-(int)x; }
            else sx=(int)w-1-(int)x;
            uint32_t want=sx>=0 && sy>=0 && sx<(int)w && sy<(int)h ?
                (((unsigned)sx*0x010203u)^((unsigned)sy*0x030201u)^0x00405060u)&0xffffff : 0;
            uint32_t got=0;memcpy(&got,(char *)shadow->devPrivate.ptr+y*shadow->devKind+x*4,4);
            if ((got&0xffffff)!=want) fprintf(stderr,"rotation %u (%u,%u): %06x != %06x\n",r,x,y,got&0xffffff,want);
            CHECK((got&0xffffff)==want);checked++;
        }
        xddx_exa_finish_cpu(shadow,EXA_PREPARE_SRC,saved);
    }
    CHECK(xf86CrtcSetMode(crtc,&mode,RR_Rotate_0,0,0) && !nouveau_ddx_fault(port));
    CHECK(!crtc->rotatedData && !crtc->rotatedPixmap && !cfg->rotation_damage);
    state=drmModeGetCrtc(fd,id);
    CHECK(state && state->buffer_id==original);drmModeFreeCrtc(state);
    CHECK(xddx_dispatch(port)>=0 && !nouveau_ddx_sync(port));
    printf("nouveau original DDX rotation: 90/180/270/reflection, retained shadow, original KMS FB, Render redisplay, unrotate: %u pixels PASS\n",checked);
    return 0;
}
