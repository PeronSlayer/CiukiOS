/* Native mode/CRTC allocation cuts, callback transactions and DPMS order.
 * SPDX-License-Identifier: MIT */
#include "xddx.h"
#include "xf86Crtc.h"
#include "picturestr.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static struct xddx port;
static ScrnInfoRec scrn;
static DevUnion privates[8];
static MonRec monitor;
static int live, fail, allocations;
static char events[128];
static unsigned count;
static char refuse, fault_at;
static Bool lock_needed=TRUE;
static int expected_dpms;
static void event(char e) { assert(count<sizeof(events)); events[count++]=e; if (fault_at==e)port.fault="test_transport_fault"; }
static void *allocate(void *ctx,size_t n) { (void)ctx; if (++allocations==fail)return NULL; void *p=malloc(n); if(p)live++; return p; }
static void release(void *ctx,void *p,size_t n) { (void)ctx;(void)n; assert(live); live--;free(p); }
static const struct xddx_services sv={.alloc=allocate,.free=release};
static Bool lock(xf86CrtcPtr c) { assert(c->x==5 && c->y==7);event('L');return lock_needed; }
static void unlock(xf86CrtcPtr c) { (void)c;event('U'); }
static Bool output_fix(xf86OutputPtr o,DisplayModePtr m,DisplayModePtr a)
{ (void)o;assert(m->HDisplay==640);event('o');a->Clock+=10;return refuse!='o'; }
static Bool crtc_fix(xf86CrtcPtr c,DisplayModePtr m,DisplayModePtr a)
{ assert(c->mode.HDisplay==640 && m->Clock==25175 && a->Clock==25185);event('c');return refuse!='c'; }
static void output_prepare(xf86OutputPtr o) { (void)o;event('p'); }
static void crtc_prepare(xf86CrtcPtr c) { (void)c;event('P'); }
static void crtc_mode(xf86CrtcPtr c,DisplayModePtr m,DisplayModePtr a,int x,int y)
{ (void)c;assert(x==5 && y==7 && m->Clock==25175 && a->Clock==25185);event('M'); }
static void output_mode(xf86OutputPtr o,DisplayModePtr m,DisplayModePtr a)
{ (void)o;assert(m->Clock==25175 && a->Clock==25185);event('m'); }
static void gamma(xf86CrtcPtr c,CARD16 *r,CARD16 *g,CARD16 *b,int size)
{ (void)c;assert(size==256);for(int i=0;i<size;i++)assert(r[i]==i*257 && g[i]==r[i] && b[i]==r[i]);event('G'); }
static void crtc_commit(xf86CrtcPtr c) { (void)c;event('C'); }
static void output_commit(xf86OutputPtr o) { (void)o;event('k'); }
static void crtc_dpms(xf86CrtcPtr c,int m) { (void)c;assert(m==expected_dpms);event('D'); }
static void output_dpms(xf86OutputPtr o,int m) { (void)o;assert(m==expected_dpms);event('d'); }
static void destroyed_crtc(xf86CrtcPtr c) { (void)c;event('X'); }
static void destroyed_output(xf86OutputPtr o) { (void)o;event('x'); }
static const xf86CrtcConfigFuncsRec config_funcs={0};
static const xf86CrtcFuncsRec crtc_funcs={.lock=lock,.unlock=unlock,.mode_fixup=crtc_fix,
    .prepare=crtc_prepare,.mode_set=crtc_mode,.gamma_set=gamma,.commit=crtc_commit,
    .dpms=crtc_dpms,.destroy=destroyed_crtc};
static const xf86OutputFuncsRec output_funcs={.mode_fixup=output_fix,.prepare=output_prepare,
    .mode_set=output_mode,.commit=output_commit,.dpms=output_dpms,.destroy=destroyed_output};
/* fx-intelops round 6: the screen's CRTC notify chain (the hook DRI1's
 * dri_crtc_notify wraps, xf86_wrap_crtc_notify). */
static unsigned notifications;
static void notified(ScreenPtr s) { assert(s==scrn.pScreen); notifications++; }
static void ordered(const char *wanted)
{ assert(count==strlen(wanted) && !memcmp(events,wanted,count)); count=0; }
static DisplayModeRec mode={.name="640x480",.Clock=25175,.HDisplay=640,.HSyncStart=656,.HSyncEnd=752,
    .HTotal=800,.VDisplay=480,.VSyncStart=490,.VSyncEnd=492,.VTotal=525};
static void mode_tests(void)
{
    int before=live;
    for(int cut=1;cut<=2;cut++) {
        fail=allocations+cut;
        assert(!xf86DuplicateMode(&mode) && live==before);fail=0;
    }
    DisplayModePtr copy=xf86DuplicateMode(&mode);assert(copy && xf86ModesEqual(copy,&mode));
    assert(copy->name!=mode.name && !strcmp(copy->name,mode.name) && !copy->next && !copy->prev);
    copy->VScan=2;assert(!xf86ModesEqual(copy,&mode));copy->VScan=0;
    assert(xf86ModeHSync(copy)>31.46 && xf86ModeHSync(copy)<31.47);
    assert(xf86ModeVRefresh(copy)>59.94 && xf86ModeVRefresh(copy)<59.95);
    assert(xf86ModeWidth(copy,RR_Rotate_90)==480 && xf86ModeHeight(copy,RR_Rotate_90)==640);
    assert(xf86ModeWidth(copy,0)==0 && xf86ModeHeight(copy,0)==0);
    DisplayModePtr second=xf86DuplicateMode(&mode);
    assert(xf86ModesAdd(NULL,copy)==copy && xf86ModesAdd(copy,second)==copy && second->prev==copy);
    xf86DeleteMode(&copy,second);assert(copy && !copy->next);xf86DeleteMode(&copy,copy);assert(!copy && live==before);
    copy=xf86DuplicateMode(&mode);second=xf86DuplicateMode(&mode);
    copy->next=second;copy->prev=second;second->prev=copy;second->next=copy;
    xf86DeleteMode(&copy,copy);assert(copy==second && copy->next==copy && copy->prev==copy);
    xf86DeleteMode(&copy,copy);assert(!copy && live==before);
    for(int cut=1;cut<=2;cut++) {
        fail=allocations+cut;assert(!xf86CVTMode(640,480,60,FALSE,FALSE) && live==before);fail=0;
    }
    copy=xf86CVTMode(640,480,60,FALSE,FALSE);assert(copy);
    assert(copy->Clock==23750 && copy->HDisplay==640 && copy->HSyncStart==664 && copy->HSyncEnd==720 && copy->HTotal==800);
    assert(copy->VDisplay==480 && copy->VSyncStart==483 && copy->VSyncEnd==487 && copy->VTotal==500);
    xf86DeleteMode(&copy,copy);
    copy=xf86CVTMode(1920,1080,60,TRUE,FALSE);assert(copy && copy->Clock==138500 && copy->HTotal==2080 && copy->VTotal==1111);
    xf86DeleteMode(&copy,copy);
    union { uint32_t u;float f; } nan={.u=0x7f800001};
    assert(!xf86CVTMode(0,480,60,0,0) && !xf86CVTMode(640,1,60,0,0));
    assert(!xf86CVTMode(9000,480,60,0,0) && !xf86CVTMode(640,480,nan.f,0,0));
    assert(!xf86CVTMode(640,480,-60,0,0) && !xf86CVTMode(640,480,241,0,0));
    assert(!strcmp(xf86ModeStatusToString(MODE_MEM),"insufficient memory for mode"));
    assert(live==before);
}
static void kms_helpers(xf86CrtcPtr crtc, xf86OutputPtr output)
{
    /* Original mode ordering: exact, largest fitting dimensions, then
     * closest refresh. Never choose an oversized output mode. */
    DisplayModeRec small = mode, near = mode, far = mode, large = mode, desired = mode;
    small.HDisplay = 320; small.VDisplay = 240;
    near.Clock++; near.VRefresh = 60; far.Clock += 2; far.VRefresh = 75;
    large.HDisplay = 800; large.VDisplay = 600;
    desired.Clock += 3; desired.VRefresh = 62;
    small.next = &far; far.next = &large; large.next = &near; near.next = NULL;
    DisplayModePtr saved = output->probed_modes; output->probed_modes = &small;
    assert(xf86OutputFindClosestMode(output, &desired) == &near);
    assert(xf86OutputFindClosestMode(output, &far) == &far);
    desired.HDisplay = 100; desired.VDisplay = 100;
    assert(!xf86OutputFindClosestMode(output, &desired));
    assert(!xf86OutputFindClosestMode(output, NULL) && !xf86OutputFindClosestMode(NULL, &mode));
    output->probed_modes = saved;
    crtc->enabled = TRUE; crtc->mode = mode; crtc->x = 10; crtc->y = 20;
    for (unsigned r = 0; r < 4; r++) {
        static const int order[] = {SubPixelHorizontalRGB, SubPixelVerticalRGB,
            SubPixelHorizontalBGR, SubPixelVerticalBGR};
        crtc->rotation = 1u << r; output->subpixel_order = SubPixelHorizontalRGB;
        xf86CrtcSetScreenSubpixelOrder(scrn.pScreen); assert(scrn.pScreen->subpixel_order == order[r]);
    }
    crtc->rotation = RR_Rotate_0 | RR_Reflect_X;
    xf86CrtcSetScreenSubpixelOrder(scrn.pScreen); assert(scrn.pScreen->subpixel_order == SubPixelHorizontalBGR);
    output->subpixel_order = SubPixelNone;
    xf86CrtcSetScreenSubpixelOrder(scrn.pScreen); assert(scrn.pScreen->subpixel_order == SubPixelNone);
    crtc->rotation = RR_Rotate_0;
    BoxRec box = {0, 0, 800, 600}, clip = {0, 0, 1000, 1000}; RegionRec region;
    REGION_INIT(scrn.pScreen, &region, &clip, 1);
    INT32 xa = 0, ya = 0, xb = 800, yb = 600; xf86CrtcPtr chosen = NULL;
    assert(xf86_crtc_clip_video_helper(&scrn, &chosen, NULL, &box, &xa, &xb, &ya, &yb, &region, 800, 600));
    assert(chosen == crtc && box.x1 == 10 && box.y1 == 20 && box.x2 == 650 && box.y2 == 500);
    assert(!xf86_crtc_clip_video_helper(NULL, &chosen, NULL, &box, &xa, &xb, &ya, &yb, &region, 800, 600));
    REGION_UNINIT(scrn.pScreen, &region);
    crtc->enabled = FALSE; crtc->x = crtc->y = 0; memset(&crtc->mode, 0, sizeof(crtc->mode));
}
static xf86MonPtr sample_edid(void)
{
    xf86MonPtr mon=xcalloc(1,sizeof(*mon));assert(mon);
    mon->rawData=xcalloc(128,1);assert(mon->rawData);
    mon->ver.version=1;mon->ver.revision=3;memcpy(mon->vendor.name,"TST",4);
    mon->features.hsize=32;mon->features.vsize=24;mon->features.msc=2;
    for(int i=0;i<4;i++)mon->det_mon[i].type=DS_DUMMY;
    mon->det_mon[0].type=DT;
    mon->det_mon[0].section.d_timings=(struct detailed_timings){.clock=25175000,
        .h_active=640,.h_blanking=160,.v_active=480,.v_blanking=45,
        .h_sync_off=16,.h_sync_width=96,.v_sync_off=10,.v_sync_width=2,.h_size=320,.v_size=240,.sync=3};
    return mon;
}
static void translation_tests(xf86CrtcPtr crtc)
{
    int vx = scrn.virtualX, vy = scrn.virtualY;
    scrn.virtualX = 800; scrn.virtualY = 600;
    crtc->mode = mode; crtc->rotation = RR_Rotate_0; crtc->x = 10; crtc->y = 20;
    crtc->params = xalloc(sizeof(xFixed)); assert(crtc->params);
    crtc->nparams = 1; crtc->transform_in_use = TRUE;
    assert(xf86CrtcRotate(crtc));
    assert(!crtc->params && !crtc->nparams && !crtc->transform_in_use);
    assert(crtc->crtc_to_framebuffer.matrix[0][2] == 10 * 65536 &&
           crtc->crtc_to_framebuffer.matrix[1][2] == 20 * 65536);
    assert(crtc->f_crtc_to_framebuffer.m[0][2] == 10 &&
           crtc->f_framebuffer_to_crtc.m[0][2] == -10 &&
           crtc->f_framebuffer_to_crtc.m[1][2] == -20);
    assert(crtc->bounds.x1 == 10 && crtc->bounds.y1 == 20 && crtc->bounds.x2 == 650 && crtc->bounds.y2 == 500);
    PictTransform saved = crtc->crtc_to_framebuffer;
    crtc->rotation = RR_Rotate_90; assert(!xf86CrtcRotate(crtc));
    crtc->rotation = RR_Rotate_0; crtc->transformPresent = TRUE; assert(!xf86CrtcRotate(crtc));
    crtc->transformPresent = FALSE;
    crtc->x = 200; assert(!xf86CrtcRotate(crtc));
    crtc->x = 32768; assert(!xf86CrtcRotate(crtc));
    crtc->x = -1; assert(!xf86CrtcRotate(crtc));
    crtc->x = 10; crtc->rotatedData = &saved; assert(!xf86CrtcRotate(crtc)); crtc->rotatedData = NULL;
    assert(!memcmp(&saved, &crtc->crtc_to_framebuffer, sizeof(saved)));
    assert(!xf86CrtcRotate(NULL));
    scrn.virtualX = vx; scrn.virtualY = vy;
    crtc->x = crtc->y = 0; memset(&crtc->mode, 0, sizeof(crtc->mode));
}
static void edid_tests(xf86OutputPtr output)
{
    int before=live;
    assert(!xf86OutputGetEDIDModes(output));
    xf86MonPtr mon=sample_edid();xf86OutputSetEDID(output,mon);
    assert(output->mm_width==320 && output->mm_height==240 && monitor.DDC==mon);
    xf86OutputSetEDID(output,mon); /* replacing with itself must not free it */
    for(int cut=1;cut<=2;cut++) {
        int base=live;fail=allocations+cut;
        assert(!xf86OutputGetEDIDModes(output));fail=0;assert(live==base);
    }
    DisplayModePtr m=xf86OutputGetEDIDModes(output);assert(m && !m->next);
    assert(m->Clock==25175 && m->HDisplay==640 && m->HSyncStart==656 && m->HTotal==800);
    assert(m->VDisplay==480 && m->VSyncStart==490 && m->VTotal==525 && (m->type&M_T_PREFERRED));
    xf86DeleteMode(&m,m);
    /* Established VGA timing and standard DMT entry are de-duplicated. */
    mon->timings1.t1=0x20;mon->timings2[0].hsize=640;mon->timings2[0].vsize=480;mon->timings2[0].refresh=60;
    m=xf86OutputGetEDIDModes(output);assert(m && !m->next);xf86DeleteMode(&m,m);
    /* Non-DMT standard timing follows GTF; EDID 1.4 selects CVT. */
    for(int rev=3;rev<=4;rev++) {
        mon->ver.revision=rev;mon->features.msc=3;
        mon->timings2[0].hsize=1000;mon->timings2[0].vsize=700;mon->timings2[0].refresh=61;
        m=xf86OutputGetEDIDModes(output);assert(m && m->next);
        Bool found=FALSE;for(DisplayModePtr p=m;p;p=p->next)if(p->HDisplay==1000 && p->VDisplay==700)found=TRUE;
        assert(found);while(m)xf86DeleteMode(&m,m);
    }
    /* Cut every allocation in a mixed EDID path and release partial lists. */
    int start=allocations;m=xf86OutputGetEDIDModes(output);int total=allocations-start;while(m)xf86DeleteMode(&m,m);
    for(int cut=1;cut<=total;cut++) {
        int base=live;fail=allocations+cut;m=xf86OutputGetEDIDModes(output);fail=0;
        while(m)xf86DeleteMode(&m,m);assert(live==base);
    }
    /* Allocation failure in the historical HDTV CVT special case. */
    mon->timings2[0].hsize=1360;mon->timings2[0].vsize=765;mon->timings2[0].refresh=60;
    start=allocations;m=xf86OutputGetEDIDModes(output);total=allocations-start;while(m)xf86DeleteMode(&m,m);
    for(int cut=1;cut<=total;cut++) {
        int base=live;fail=allocations+cut;m=xf86OutputGetEDIDModes(output);fail=0;
        while(m)xf86DeleteMode(&m,m);assert(live==base);
    }
    xf86OutputSetEDID(output,NULL);assert(!monitor.DDC && live==before && !output->mm_width);
    /* Funai PM36B reports centimetres in detailed dimensions. */
    mon=sample_edid();memcpy(mon->vendor.name,"FCM",4);mon->vendor.prod_id=13600;
    mon->det_mon[0].section.d_timings.h_size=32;mon->det_mon[0].section.d_timings.v_size=24;
    xf86DDCApplyQuirks(0,mon);xf86OutputSetEDID(output,mon);
    assert(output->mm_width==320 && output->mm_height==240);
    xf86OutputSetEDID(output,sample_edid());assert(monitor.DDC==output->MonInfo);
    xf86OutputSetEDID(output,NULL);assert(live==before);
}
int main(void)
{
    xddx_current=&port;port.sv=&sv;port.alloc_owner=1;
    scrn.monitor=&monitor;
    scrn.privates=privates;scrn.pScreen=&port.screens[0].screen;xf86Screens[0]=&scrn;
    port.screens[0].scrn=&scrn;
    mode_tests();
    fail=allocations+1;xf86CrtcConfigInit(&scrn,&config_funcs);fail=0;
    assert(!privates[xf86CrtcConfigPrivateIndex].ptr);
    xf86CrtcConfigInit(&scrn,&config_funcs);xf86CrtcConfigPtr c=XF86_CRTC_CONFIG_PTR(&scrn);assert(c);
    int before=live;
    for(int cut=1;cut<=3;cut++) {
        fail=allocations+cut;assert(!xf86CrtcCreate(&scrn,&crtc_funcs) && c->num_crtc==0 && live==before);fail=0;
    }
    for(int cut=1;cut<=2;cut++) {
        fail=allocations+cut;assert(!xf86OutputCreate(&scrn,&output_funcs,"VGA-1") && c->num_output==0 && live==before);fail=0;
    }
    xf86CrtcPtr crtc=xf86CrtcCreate(&scrn,&crtc_funcs);assert(crtc);
    xf86OutputPtr output=xf86OutputCreate(&scrn,&output_funcs,"VGA-1");assert(output);
    edid_tests(output);
    assert(!xf86CrtcInUse(crtc));output->crtc=crtc;output->possible_crtcs=1;
    assert(xf86CrtcInUse(crtc));
    kms_helpers(crtc, output);
    translation_tests(crtc);
    xf86CrtcSetSizeRange(&scrn,320,200,2048,2048);assert(c->maxWidth==2048);
    xf86CrtcSetSizeRange(&scrn,320,200,100,100);assert(c->maxWidth==2048);
    assert(!xf86CrtcSetMode(crtc,&mode,RR_Rotate_90,5,7) && count==0);
    for(int cut=1;cut<=2;cut++) {
        fail=allocations+cut;assert(!xf86CrtcSetMode(crtc,&mode,RR_Rotate_0,5,7) && count==0);fail=0;
    }
    assert(xf86CrtcSetMode(crtc,&mode,RR_Rotate_0,5,7));ordered("LocpPMmGCkU");
    assert(crtc->mode.Clock==25175 && crtc->x==5 && crtc->y==7 && crtc->active && crtc->enabled);
    assert(xf86CrtcSetMode(crtc,&mode,RR_Rotate_0,5,7));ordered("LocpPMmCkU");
    for(const char *p="oc";*p;p++) {
        refuse=*p;assert(!xf86CrtcSetMode(crtc,&mode,RR_Rotate_0,5,7));
        ordered(*p=='o'?"LoU":"LocU");assert(crtc->mode.Clock==25175 && crtc->active);
    }
    refuse=0;
    const char *transaction="LocpPMmGCk";
    for(unsigned i=0;i<strlen(transaction);i++) {
        crtc->active=FALSE;crtc->x=2;crtc->y=3;crtc->mode.Clock=1;
        fault_at=transaction[i];assert(!xf86CrtcSetMode(crtc,&mode,RR_Rotate_0,5,7));
        assert(count==i+2 && !memcmp(events,transaction,i+1) && events[i+1]=='U');count=0;
        assert(crtc->x==2 && crtc->y==3 && crtc->mode.Clock==1 && !crtc->active);
        port.fault=NULL;
    }
    fault_at=0;lock_needed=FALSE;
    assert(xf86CrtcSetMode(crtc,&mode,RR_Rotate_0,5,7));ordered("LocpPMmGCk");lock_needed=TRUE;
    scrn.vtSema=FALSE;xf86DPMSSet(&scrn,DPMSModeOff,0);assert(!count);scrn.vtSema=TRUE;
    for(expected_dpms=0;expected_dpms<=3;expected_dpms++) {
        xf86DPMSSet(&scrn,expected_dpms,0);ordered(expected_dpms==DPMSModeOff?"dD":"Dd");
    }
    expected_dpms=DPMSModeOff;fault_at='d';xf86DPMSSet(&scrn,expected_dpms,0);ordered("d");
    port.fault=NULL;fault_at=0;
    /* fx-intelops round 6: a CRTC no output uses is a disabled modeset;
     * xf86DisableUnusedFunctions turns the unused output and CRTC off and
     * ends with xf86_crtc_notify (xf86Crtc.c 1.7.7 2817-2846). A latched
     * fault runs nothing, the notify included. */
    c->xf86_crtc_notify=notified;output->crtc=NULL;
    assert(xf86CrtcSetMode(crtc,&mode,RR_Rotate_0,5,7));ordered("dD");
    assert(notifications==1 && !crtc->enabled && !crtc->active && !crtc->mode.Clock);
    port.fault="held";xf86DisableUnusedFunctions(&scrn);port.fault=NULL;
    assert(notifications==1 && !count);
    xf86DisableUnusedFunctions(&scrn);ordered("dD");assert(notifications==2);
    c->xf86_crtc_notify=NULL;output->crtc=crtc;
    xf86CrtcDestroy(crtc);ordered("X");assert(!output->crtc && c->num_crtc==0);
    xf86OutputDestroy(output);ordered("x");assert(c->num_output==0 && c->compat_output==-1);
    for(int i=0;i<32;i++)assert(xf86CrtcCreate(&scrn,&crtc_funcs));
    assert(!xf86CrtcCreate(&scrn,&crtc_funcs));
    while(c->num_crtc)xf86CrtcDestroy(c->crtc[0]);count=0;
    for(int i=0;i<32;i++)assert(xf86OutputCreate(&scrn,&output_funcs,"bounded"));
    assert(!xf86OutputCreate(&scrn,&output_funcs,"overflow"));
    while(c->num_output)xf86OutputDestroy(c->output[0]);count=0;
    xddx_free_owner(1);assert(!live && !port.blocks);
    /* fx-xddxinteg: like vgaHWPrivateIndex, the index is allocated once per
     * process (xf86ScrnInfoPrivateCount is never reset), so a later port keeps it. */
    int index=xf86CrtcConfigPrivateIndex;xddx_reset_server();assert(index>=0 && xf86CrtcConfigPrivateIndex==index);
    puts("xddx modes/CRTC: CVT/EDID/GTF/quirks, allocation cuts, limits, mode ordering/rollback, fault stops and DPMS PASS");
}
