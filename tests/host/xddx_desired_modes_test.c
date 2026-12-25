/* X.Org 1.7.7 desired-mode restore, on the production shared server.
 * SPDX-License-Identifier: MIT */
#include "xddx.h"
#include "xf86Crtc.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static struct xddx port;
static ScrnInfoRec scrn;
static DevUnion privates[8];
static unsigned live, allocations, fail_at, programmed, dpms_calls;
static int fail_crtc = -1;
static bool dpms_fault;
static unsigned dpms_fault_at;
static xf86CrtcPtr crtcs[3];
static int expected_x[3], expected_y[3], expected_width[3];
static void *allocate(void *ctx, size_t size)
{
    (void)ctx;
    if (++allocations == fail_at) return NULL;
    void *p = malloc(size);
    if (p) live++;
    return p;
}
static void release(void *ctx, void *p, size_t size)
{ (void)ctx; (void)size; assert(live); live--; free(p); }
static const struct xddx_services services = {.alloc=allocate, .free=release};
static DisplayModeRec mode = {.name="640x480", .Clock=25175,
    .HDisplay=640, .HSyncStart=656, .HSyncEnd=752, .HTotal=800,
    .VDisplay=480, .VSyncStart=490, .VSyncEnd=492, .VTotal=525,
    .CrtcHDisplay=640, .CrtcVDisplay=480};
static int index_of(xf86CrtcPtr crtc)
{ for (int i=0; i<3; i++) if (crtcs[i]==crtc) return i; abort(); }
static Bool set_mode(xf86CrtcPtr crtc, DisplayModePtr m, Rotation r, int x, int y)
{
    int i=index_of(crtc);
    assert(m->HDisplay==expected_width[i] && r==RR_Rotate_0);
    assert(x==expected_x[i] && y==expected_y[i]);
    programmed++;
    return i!=fail_crtc;
}
static void crtc_dpms(xf86CrtcPtr crtc, int state)
{ (void)crtc; assert(state==DPMSModeOff); dpms_calls++; if(dpms_fault || dpms_calls==dpms_fault_at)port.fault="test_dpms_fault"; }
static void output_dpms(xf86OutputPtr output, int state)
{ (void)output; crtc_dpms(NULL,state); }
static const xf86CrtcFuncsRec major = {.set_mode_major=set_mode, .dpms=crtc_dpms};
static const xf86OutputFuncsRec output_funcs = {.dpms=output_dpms};
static const xf86CrtcConfigFuncsRec config_funcs = {0};
static Bool crtc_fix(xf86CrtcPtr c, DisplayModePtr m, DisplayModePtr a)
{ (void)c; (void)m; (void)a; return TRUE; }
static Bool output_fix(xf86OutputPtr o, DisplayModePtr m, DisplayModePtr a)
{ (void)o; (void)m; (void)a; return TRUE; }
static void crtc_step(xf86CrtcPtr c) { (void)c; programmed++; }
static void output_step(xf86OutputPtr o) { (void)o; programmed++; }
static void crtc_program(xf86CrtcPtr c, DisplayModePtr m, DisplayModePtr a, int x, int y)
{ (void)c; (void)m; (void)a; (void)x; (void)y; programmed++; }
static void output_program(xf86OutputPtr o, DisplayModePtr m, DisplayModePtr a)
{ (void)o; (void)m; (void)a; programmed++; }
static void setup(void)
{
    port.sv=&services; port.state=XDDX_ACTIVE; port.alloc_owner=1; xddx_current=&port;
    scrn.privates=privates; scrn.pScreen=&port.screens[0].screen;
    port.screens[0].scrn=&scrn; xf86Screens[0]=&scrn; scrn.vtSema=TRUE;
    scrn.currentMode=&mode;
    xf86CrtcConfigInit(&scrn,&config_funcs);
    xf86CrtcConfigPtr config=XF86_CRTC_CONFIG_PTR(&scrn); assert(config);
    for (int i=0;i<3;i++) {
        crtcs[i]=xf86CrtcCreate(&scrn,&major); assert(crtcs[i]);
        xf86OutputPtr output=xf86OutputCreate(&scrn,&output_funcs,i==0?"VGA-1":i==1?"DVI-1":"TV-1");
        assert(output); output->crtc=crtcs[i]; output->probed_modes=&mode;
        crtcs[i]->enabled=TRUE; crtcs[i]->desiredMode=mode;
        crtcs[i]->desiredMode.HDisplay-=i*16; crtcs[i]->desiredRotation=RR_Rotate_0;
        crtcs[i]->desiredX=expected_x[i]=i*10;
        crtcs[i]->desiredY=expected_y[i]=i*20;
        expected_width[i]=crtcs[i]->desiredMode.HDisplay;
    }
    /* No compatibility output exists until the output policy selects one. */
    config->compat_output=-1;
}
static void restore_tests(void)
{
    assert(xf86SetDesiredModes(&scrn) && programmed==3 && !dpms_calls);
    for(int i=0;i<3;i++) assert(crtcs[i]->x==expected_x[i] && crtcs[i]->y==expected_y[i]);
    programmed=0; crtcs[1]->enabled=FALSE;
    assert(xf86SetDesiredModes(&scrn) && programmed==2 && dpms_calls==1);
    crtcs[1]->enabled=TRUE; programmed=dpms_calls=0;
    /* A missing saved mode chooses the pinned closest-output mode, rather
     * than replacing the valid desired records of the other CRTCs. */
    crtcs[1]->desiredMode.CrtcHDisplay=0;
    expected_x[1]=expected_y[1]=0; expected_width[1]=640;
    assert(xf86SetDesiredModes(&scrn) && programmed==3);
    assert(crtcs[1]->desiredMode.CrtcHDisplay==640 && crtcs[1]->desiredX==0);
    programmed=0; fail_crtc=1;
    assert(!xf86SetDesiredModes(&scrn) && programmed==2); fail_crtc=-1;
    programmed=0; unsigned before=live;
    fail_at=allocations+1;
    assert(!xf86SetDesiredModes(&scrn) && !programmed && live==before); fail_at=0;
    /* Preparatory DPMS must stop after the first transport fault. */
    xf86CrtcFuncsRec legacy=major; legacy.set_mode_major=NULL;
    crtcs[0]->funcs=&legacy; dpms_fault=true; dpms_calls=0;
    assert(!xf86SetDesiredModes(&scrn) && !programmed && dpms_calls==1);
    crtcs[0]->funcs=&major; dpms_fault=false; port.fault=NULL;
    /* The transform bridge rolls back without allocating after refusal. */
    RRTransformRec transform; RRTransformInit(&transform);
    transform.transform.matrix[0][2]=65536;
    transform.f_transform.m[0][2]=1;
    transform.f_inverse.m[0][2]=-1;
    transform.nparams=1; xFixed parameter=32768; transform.params=&parameter;
    RRTransformRec old=crtcs[0]->transform;
    Bool old_present=crtcs[0]->transformPresent;
    before=live;
    for(unsigned cut=1;cut<=3;cut++) {
        fail_at=allocations+cut;
        assert(!xf86CrtcSetModeTransform(crtcs[0],&mode,RR_Rotate_0,&transform,0,0));
        assert(live==before && !memcmp(&old,&crtcs[0]->transform,sizeof(old)) &&
               crtcs[0]->transformPresent==old_present); fail_at=0;
    }
    /* A major-mode callback consumes the transform from the CRTC record.
     * A failed callback retains the old record without another allocation. */
    fail_crtc=0;
    assert(!xf86CrtcSetModeTransform(crtcs[0],&mode,RR_Rotate_0,&transform,0,0));
    assert(live==before && !memcmp(&old,&crtcs[0]->transform,sizeof(old)));
    fail_crtc=-1;
    assert(xf86CrtcSetModeTransform(crtcs[0],&mode,RR_Rotate_0,&transform,0,0));
    assert(crtcs[0]->transformPresent && crtcs[0]->transform.params!=&parameter &&
           crtcs[0]->transform.params[0]==parameter && live==before+1);
    /* Restore an actual saved transform through the upstream branch, with
     * separate deep copies for desired and applied state. */
    assert(RRTransformCopy(&crtcs[0]->desiredTransform,&transform));
    crtcs[0]->desiredTransformPresent=TRUE;
    programmed=0;
    assert(xf86SetDesiredModes(&scrn) && programmed==3 && crtcs[0]->transformPresent);
    assert(crtcs[0]->transform.params!=crtcs[0]->desiredTransform.params &&
           crtcs[0]->transform.params[0]==parameter);
    RRTransformFini(&crtcs[0]->desiredTransform); crtcs[0]->desiredTransformPresent=FALSE;
    assert(xf86CrtcSetModeTransform(crtcs[0],&mode,RR_Rotate_0,NULL,0,0));
    assert(!crtcs[0]->transformPresent && !crtcs[0]->transform.params && live==before);
    /* Legacy mode callbacks require real rotation/Render support for a
     * client transform. They must not silently program an identity mode. */
    xf86CrtcFuncsRec legacy_transform={.dpms=crtc_dpms, .mode_fixup=crtc_fix,
        .prepare=crtc_step, .mode_set=crtc_program, .commit=crtc_step};
    xf86OutputFuncsRec legacy_output={.dpms=output_dpms, .mode_fixup=output_fix,
        .prepare=output_step, .mode_set=output_program, .commit=output_step};
    xf86CrtcConfigPtr config=XF86_CRTC_CONFIG_PTR(&scrn);
    crtcs[0]->funcs=&legacy_transform; config->output[0]->funcs=&legacy_output;
    programmed=dpms_calls=0;
    assert(xf86SetDesiredModes(&scrn) && programmed==8 && dpms_calls==6 && live==before);
    for(unsigned cut=1;cut<=6;cut++) {
        programmed=dpms_calls=0; dpms_fault_at=cut;
        assert(!xf86SetDesiredModes(&scrn) && !programmed && dpms_calls==cut && live==before);
        port.fault=NULL; dpms_fault_at=0;
    }
    programmed=0;
    assert(!xf86CrtcSetModeTransform(crtcs[0],&mode,RR_Rotate_0,&transform,0,0) && !programmed);
    assert(live==before && !crtcs[0]->transformPresent && !crtcs[0]->transform.params);
    crtcs[0]->funcs=&major; config->output[0]->funcs=&output_funcs;
    port.state=XDDX_BORROWED_3D;
    assert(!xf86SetDesiredModes(&scrn) && !xf86CrtcSetModeTransform(crtcs[0],&mode,RR_Rotate_0,NULL,0,0) && !programmed);
    port.state=XDDX_ACTIVE;
    port.fault_hold="test_prior_fault";
    assert(!xf86SetDesiredModes(&scrn) && !xf86CrtcSetModeTransform(crtcs[0],&mode,RR_Rotate_0,NULL,0,0) && !programmed);
    port.fault_hold=NULL;
    config->output[0]->crtc=NULL;
    RRTransformRec disabled_transform=crtcs[0]->transform;
    unsigned attempts=allocations;
    fail_at=allocations+1;
    assert(xf86CrtcSetModeTransform(crtcs[0],NULL,RR_Rotate_0,&transform,0,0));
    assert(allocations==attempts && live==before && !programmed && !crtcs[0]->enabled &&
           !memcmp(&disabled_transform,&crtcs[0]->transform,sizeof(disabled_transform)));
    fail_at=0; config->output[0]->crtc=crtcs[0]; crtcs[0]->enabled=TRUE;
    assert(!xf86SetDesiredModes(NULL));
}
int main(void)
{
    setup(); restore_tests();
    xf86CrtcConfigPtr config=XF86_CRTC_CONFIG_PTR(&scrn);
    for(int i=0;i<config->num_output;i++) config->output[i]->probed_modes=NULL;
    while(config->num_output) xf86OutputDestroy(config->output[0]);
    while(config->num_crtc) xf86CrtcDestroy(config->crtc[0]);
    xddx_free_owner(1); assert(!live);
    puts("xddx desired modes: per-CRTC restore, absent saved mode, disabled output, fault stops, OOM and transform rollback PASS");
    return 0;
}
