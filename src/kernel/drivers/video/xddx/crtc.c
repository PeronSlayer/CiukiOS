/* Single-desktop X server CRTC/output services. Callback ordering follows
 * xorg-server 1.7.7 modes/xf86Crtc.c. No chip programming here.
 * SPDX-License-Identifier: MIT */
#include "xddx.h"
#include "xf86Crtc.h"
#include "xf86RandR12.h"
#include "fbdevhw.h"
#include <string.h>

static char *copy_name(const char *name)
{ size_t n=strlen(name)+1; char *p=xnfalloc(n); if(p)memcpy(p,name,n); return p; }
int xf86CrtcConfigPrivateIndex = 7;
static xf86CrtcConfigPtr config(ScrnInfoPtr s) { return s ? XF86_CRTC_CONFIG_PTR(s) : NULL; }
void xf86CrtcConfigInit(ScrnInfoPtr s, const xf86CrtcConfigFuncsRec *funcs)
{
    xf86CrtcConfigPtr c = xnfcalloc(1, sizeof(*c));
    s->privates[xf86CrtcConfigPrivateIndex].ptr = c;
    if (c) { c->funcs = funcs; c->crtc = xnfcalloc(4, sizeof(*c->crtc)); c->output = xnfcalloc(8, sizeof(*c->output)); }
}
void xf86CrtcSetSizeRange(ScrnInfoPtr s, int a, int b, int x, int y)
{ xf86CrtcConfigPtr c = config(s); if (c) { c->minWidth=a; c->minHeight=b; c->maxWidth=x; c->maxHeight=y; } }
xf86CrtcPtr xf86CrtcCreate(ScrnInfoPtr s, const xf86CrtcFuncsRec *f)
{
    xf86CrtcConfigPtr c = config(s);
    if (!c || !c->crtc || c->num_crtc == 4) return NULL;
    xf86CrtcPtr crtc = xnfcalloc(1, sizeof(*crtc));
    if (!crtc) return NULL;
    crtc->randr_crtc=crtc; crtc->version=XF86_CRTC_VERSION; crtc->scrn=s; crtc->funcs=f; crtc->rotation=RR_Rotate_0;
    c->crtc[c->num_crtc++]=crtc;
    return crtc;
}
xf86OutputPtr xf86OutputCreate(ScrnInfoPtr s, const xf86OutputFuncsRec *f, const char *name)
{
    xf86CrtcConfigPtr c=config(s);
    if (!c || !c->output || c->num_output == 8) return NULL;
    xf86OutputPtr o=xnfcalloc(1,sizeof(*o));
    if (!o) return NULL;
    o->version=XF86_OUTPUT_VERSION; o->scrn=s; o->funcs=f; o->name=copy_name(name);
    c->output[c->num_output++]=o;
    return o;
}
DisplayModePtr xf86DuplicateMode(const DisplayModeRec *m)
{
    DisplayModePtr n=xnfcalloc(1,sizeof(*n));
    if (n) { *n=*m; n->name=copy_name(m->name); n->next=n->prev=NULL; }
    return n;
}
DisplayModePtr xf86GetDefaultModes(void)
{
    struct xddx_screen *s = xddx_current ? &xddx_current->screens[xddx_current->alloc_owner-1] : NULL;
    DisplayModePtr head=NULL, tail=NULL;
    for (DisplayModePtr m=s ? s->pool : NULL; m; m=m->next) {
        DisplayModePtr n=xf86DuplicateMode(m);
        if (!n) return head;
        n->prev=tail; if (tail) tail->next=n; else head=n; tail=n;
    }
    return head;
}
void xf86ValidateModesUserConfig(ScrnInfoPtr s, DisplayModePtr modes) { (void)s; (void)modes; }
void xf86PruneInvalidModes(ScrnInfoPtr s, DisplayModePtr *head, Bool verbose)
{
    (void)s; (void)verbose;
    for (DisplayModePtr m=*head, next; m; m=next) {
        next=m->next;
        if (m->status != MODE_OK) {
            if (m->prev) m->prev->next=next; else *head=next;
            if (next) next->prev=m->prev;
            xfree(m->name); xfree(m);
        }
    }
}
/* One scanout shared by connected outputs, each bound only to a CRTC its
 * upstream possible_crtcs permits. No invented second screen or rotation. */
Bool xf86InitialConfiguration(ScrnInfoPtr s, Bool canGrow)
{
    (void)canGrow;
    xf86CrtcConfigPtr c=config(s);
    if (!c || !c->num_crtc || !c->num_output) return FALSE;
    DisplayModePtr modes=NULL;
    for (int i=0;i<c->num_output;i++) {
        xf86OutputPtr o=c->output[i];
        o->status=o->funcs->detect(o);
        if (o->status != XF86OutputStatusConnected) continue;
        o->probed_modes=o->funcs->get_modes(o);
        if (!o->probed_modes) continue;
        for (int j=0;j<c->num_crtc;j++) if (o->possible_crtcs & (1u<<j)) {
            o->crtc=c->crtc[j]; o->crtc->enabled=TRUE; break;
        }
        if (o->crtc && !modes) { modes=o->probed_modes; c->compat_output=i; }
    }
    if (!modes) return FALSE;
    /* Server selects the requested geometry later (xddx_enter find_mode).
     * Preserve the requested pitch established by xf86SetDepthBpp. */
    s->modes=modes;
    s->virtualX=s->display->virtualX;
    s->virtualY=(int)xddx_current->mode.height;
    return TRUE;
}
Bool xf86CrtcSetMode(xf86CrtcPtr crtc, DisplayModePtr mode, Rotation rotation, int x, int y)
{
    xf86CrtcConfigPtr c=config(crtc->scrn);
    if (rotation != RR_Rotate_0 || !mode) return FALSE;
    if(xddx_current->driver->scanout_kept && xddx_current->driver->scanout_kept()) {
        crtc->mode=crtc->desiredMode=*mode;crtc->x=x;crtc->y=y;return TRUE;
    }
    DisplayModeRec adjusted=*mode;
    Bool unlock=crtc->funcs->lock ? crtc->funcs->lock(crtc) : FALSE;
    Bool ok=FALSE;
    for (int i=0;i<c->num_output;i++) {
        xf86OutputPtr o=c->output[i];
        if (o->crtc!=crtc) continue;
        if (o->funcs->mode_valid(o,mode)!=MODE_OK || !o->funcs->mode_fixup(o,mode,&adjusted)) goto done;
    }
    if (!crtc->funcs->mode_fixup(crtc,mode,&adjusted)) goto done;
    for (int i=0;i<c->num_output;i++) if(c->output[i]->crtc==crtc) c->output[i]->funcs->prepare(c->output[i]);
    crtc->funcs->prepare(crtc);
    crtc->mode=*mode; crtc->x=x; crtc->y=y; crtc->rotation=rotation;
    crtc->funcs->mode_set(crtc,mode,&adjusted,x,y);
    for (int i=0;i<c->num_output;i++) if(c->output[i]->crtc==crtc) c->output[i]->funcs->mode_set(c->output[i],mode,&adjusted);
    crtc->funcs->commit(crtc);
    for (int i=0;i<c->num_output;i++) if(c->output[i]->crtc==crtc) c->output[i]->funcs->commit(c->output[i]);
    ok=!xddx_fault(xddx_current);
    if (ok) { crtc->desiredMode=*mode; crtc->desiredX=x; crtc->desiredY=y; crtc->desiredRotation=rotation; }
 done:
    if (unlock && crtc->funcs->unlock) crtc->funcs->unlock(crtc);
    return ok;
}
Bool xf86SetSingleMode(ScrnInfoPtr s, DisplayModePtr mode, Rotation rotation)
{
    xf86CrtcConfigPtr c=config(s);
    if (!c) return FALSE;
    for (int i=0;i<c->num_crtc;i++) if(c->crtc[i]->enabled && !xf86CrtcSetMode(c->crtc[i],mode,rotation,0,0)) return FALSE;
    return TRUE;
}
Bool xf86SetDesiredModes(ScrnInfoPtr s) { return xf86SetSingleMode(s,s->currentMode,RR_Rotate_0); }
Bool xf86RandR12PreInit(ScrnInfoPtr s) { return config(s)!=NULL; }
int xf86CrtcScreenInit(ScreenPtr s) { return config(xf86Screens[s->myNum])!=NULL; }
void xf86DPMSSet(ScrnInfoPtr s, int mode, int flags)
{
    (void)flags; xf86CrtcConfigPtr c=config(s); if(!c)return;
    for(int i=0;i<c->num_output;i++) if(c->output[i]->crtc)c->output[i]->funcs->dpms(c->output[i],mode);
    for(int i=0;i<c->num_crtc;i++) c->crtc[i]->funcs->dpms(c->crtc[i],c->crtc[i]->enabled?mode:DPMSModeOff);
}
Bool xf86DiDGAInit(ScreenPtr s, unsigned long address) { (void)s; (void)address; return FALSE; }
void xf86OutputSetEDID(xf86OutputPtr o, xf86MonPtr edid) { o->MonInfo=edid; }
xf86MonPtr xf86OutputGetEDID(xf86OutputPtr o, I2CBusPtr bus) { return bus ? xf86DoEEDID(o->scrn->scrnIndex,bus,TRUE) : NULL; }
DisplayModePtr xf86OutputGetEDIDModes(xf86OutputPtr o) { return o->MonInfo ? xf86DDCGetModes(o->scrn->scrnIndex,o->MonInfo) : NULL; }
/* Cursor multiplexer, xf86Cursors.c: server bitmap conversion remains in
 * xddx_cursor_image; each enabled CRTC executes its driver's callbacks. */
#define CURSOR_EACH(s, call) do { xf86CrtcConfigPtr c=config(s); if(c) for(int i=0;i<c->num_crtc;i++) \
    if(c->crtc[i]->enabled) { xf86CrtcPtr crtc=c->crtc[i]; call; } } while(0)
static void cursor_show(ScrnInfoPtr s) { CURSOR_EACH(s,crtc->funcs->show_cursor(crtc)); }
static void cursor_hide(ScrnInfoPtr s) { CURSOR_EACH(s,crtc->funcs->hide_cursor(crtc)); }
static void cursor_colors(ScrnInfoPtr s,int bg,int fg) { CURSOR_EACH(s,crtc->funcs->set_cursor_colors(crtc,bg,fg)); }
static void cursor_position(ScrnInfoPtr s,int x,int y) { CURSOR_EACH(s,crtc->funcs->set_cursor_position(crtc,x-crtc->x,y-crtc->y)); }
static void cursor_image(ScrnInfoPtr s,unsigned char *bits) { CURSOR_EACH(s,crtc->funcs->load_cursor_image(crtc,bits)); }
Bool xf86_cursors_init(ScreenPtr s,int w,int h,int flags)
{
    xf86CursorInfoPtr i=xf86CreateCursorInfoRec(); if(!i)return FALSE;
    i->MaxWidth=w; i->MaxHeight=h; i->Flags=flags;
    i->ShowCursor=cursor_show; i->HideCursor=cursor_hide; i->SetCursorColors=cursor_colors;
    i->SetCursorPosition=cursor_position; i->LoadCursorImage=cursor_image;
    if(!xf86InitCursor(s,i)){xf86DestroyCursorInfoRec(i);return FALSE;}
    return TRUE;
}
/* Linux fbdev is deliberately absent, like an X server without that module.
 * These entry points may only be used after a successful fbdevHWInit. */
static void absent(void) { if(xddx_current && !xddx_current->fault)xddx_current->fault="fbdev_module_absent"; }
Bool fbdevHWInit(ScrnInfoPtr s,struct pci_device *p,char *d){return FALSE;}
int fbdevHWGetVidmem(ScrnInfoPtr s){absent();return 0;}
void *fbdevHWMapMMIO(ScrnInfoPtr s){absent();return NULL;}
void *fbdevHWMapVidmem(ScrnInfoPtr s){absent();return NULL;}
Bool fbdevHWUnmapMMIO(ScrnInfoPtr s){absent();return FALSE;}
Bool fbdevHWUnmapVidmem(ScrnInfoPtr s){absent();return FALSE;}
Bool fbdevHWModeInit(ScrnInfoPtr s,DisplayModePtr m){absent();return FALSE;}
void fbdevHWSave(ScrnInfoPtr s){absent();}
void fbdevHWRestore(ScrnInfoPtr s){absent();}
Bool fbdevHWEnterVT(int i,int f){absent();return FALSE;}
void fbdevHWLeaveVT(int i,int f){absent();}
xf86SwitchModeProc *fbdevHWSwitchModeWeak(void){return NULL;}
xf86AdjustFrameProc *fbdevHWAdjustFrameWeak(void){return NULL;}
xf86DPMSSetProc *fbdevHWDPMSSetWeak(void){return NULL;}
xf86LoadPaletteProc *fbdevHWLoadPaletteWeak(void){return NULL;}
xf86ValidModeProc *fbdevHWValidModeWeak(void){return NULL;}

Bool RRCrtcGammaSet(RRCrtcPtr r, CARD16 *red, CARD16 *green, CARD16 *blue)
{ xf86CrtcPtr c=r; if(!c || !c->funcs->gamma_set)return FALSE; c->funcs->gamma_set(c,red,green,blue,256); return TRUE; }
PixmapPtr GetScratchPixmapHeader(ScreenPtr s,int w,int h,int depth,int bpp,int pitch,void *data)
{
    PixmapPtr p=xnfcalloc(1,sizeof(*p)); if(!p)return NULL;
    p->devPrivate.ptr=data; p->devKind=pitch; return p;
}
void FreeScratchPixmapHeader(PixmapPtr p) { xfree(p); }

/* xf86Modes.c helpers used by the pristine EDID/CVT/GTF modules. */
double xf86ModeVRefresh(const DisplayModeRec *mode)
{
    double refresh=0.0;
    if(mode->VRefresh>0.0)refresh=mode->VRefresh;
    else if(mode->HTotal>0 && mode->VTotal>0) {
        refresh=mode->Clock*1000.0/mode->HTotal/mode->VTotal;
        if(mode->Flags&V_INTERLACE)refresh*=2.0;
        if(mode->Flags&V_DBLSCAN)refresh/=2.0;
        if(mode->VScan>1)refresh/=(float)mode->VScan;
    }
    return refresh;
}
Bool xf86ModeIsReduced(const DisplayModeRec *m)
{
    return (((m->HDisplay*5/4)&~7)>m->HTotal) && m->HTotal-m->HDisplay==160 &&
        m->HSyncEnd-m->HDisplay==80 && m->HSyncEnd-m->HSyncStart==32 && m->VSyncStart-m->VDisplay==3;
}
void xf86SetModeDefaultName(DisplayModePtr m)
{
    char name[32];snprintf(name,sizeof(name),"%dx%d",m->HDisplay,m->VDisplay);
    xfree(m->name);m->name=copy_name(name);
}
DisplayModePtr xf86ModesAdd(DisplayModePtr modes,DisplayModePtr more)
{
    if(!modes)return more;
    if(more){DisplayModePtr last=modes;while(last->next)last=last->next;last->next=more;more->prev=last;}
    return modes;
}
Bool xf86ModesEqual(const DisplayModeRec *a,const DisplayModeRec *b)
{
    return a->Clock==b->Clock && a->HDisplay==b->HDisplay && a->HSyncStart==b->HSyncStart &&
        a->HSyncEnd==b->HSyncEnd && a->HTotal==b->HTotal && a->HSkew==b->HSkew && a->VDisplay==b->VDisplay &&
        a->VSyncStart==b->VSyncStart && a->VSyncEnd==b->VSyncEnd && a->VTotal==b->VTotal && a->VScan==b->VScan && a->Flags==b->Flags;
}
DisplayModePtr xf86PruneDuplicateModes(DisplayModePtr modes)
{
    for(DisplayModePtr m=modes;m;m=m->next)for(DisplayModePtr n=m->next,next;n;n=next) {
        next=n->next;
        if(xf86ModesEqual(m,n)) {
            m->type|=n->type&M_T_PREFERRED;
            n->prev->next=next;if(next)next->prev=n->prev;xfree(n->name);xfree(n);
        }
    }
    return modes;
}
