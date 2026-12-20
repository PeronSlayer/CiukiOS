/* Complete pinned output probing on the single native server.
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
static DispRec display;
static unsigned allocations, fail_at, live, mode_reads, validates;
static Bool connected=TRUE, transport_fault, have_modes, validation_fault;
static void *allocate(void *ctx,size_t n)
{ (void)ctx;if(++allocations==fail_at)return NULL;void *p=calloc(1,n);if(p)live++;return p; }
static void release(void *ctx,void *p,size_t n)
{ (void)ctx;(void)n;assert(live);live--;free(p); }
static const struct xddx_services services={.alloc=allocate,.free=release};
static const struct xddx_driver driver={0};
static const xf86CrtcConfigFuncsRec config_funcs={0};
static DisplayModeRec model[]={
    {.name="640x480",.Clock=25175,.HDisplay=640,.HSyncStart=656,.HSyncEnd=752,.HTotal=800,
     .VDisplay=480,.VSyncStart=490,.VSyncEnd=492,.VTotal=525},
    {.name="800x600",.Clock=40000,.HDisplay=800,.HSyncStart=840,.HSyncEnd=968,.HTotal=1056,
     .VDisplay=600,.VSyncStart=601,.VSyncEnd=605,.VTotal=628},
    {.name="1024x768",.Clock=65000,.HDisplay=1024,.HSyncStart=1048,.HSyncEnd=1184,.HTotal=1344,
     .VDisplay=768,.VSyncStart=771,.VSyncEnd=777,.VTotal=806},
    {.name="1024x768-75",.Clock=78750,.HDisplay=1024,.HSyncStart=1040,.HSyncEnd=1136,.HTotal=1312,
     .VDisplay=768,.VSyncStart=769,.VSyncEnd=772,.VTotal=800}
};
static xf86OutputStatus detect(xf86OutputPtr o)
{ (void)o;if(transport_fault)port.fault="model_probe_fault";return connected?XF86OutputStatusConnected:XF86OutputStatusDisconnected; }
static DisplayModePtr get_modes(xf86OutputPtr o)
{ (void)o;mode_reads++;if(!have_modes)return NULL;DisplayModePtr m=xf86DuplicateMode(&model[0]);if(m)m->type=M_T_PREFERRED;return m; }
static int valid(xf86OutputPtr o,DisplayModePtr m)
{ (void)o;validates++;if(validation_fault)port.fault="model_mode_valid_fault";return m->Clock>70000?MODE_CLOCK_HIGH:MODE_OK; }
static const xf86OutputFuncsRec funcs={.detect=detect,.get_modes=get_modes,.mode_valid=valid};
void xddx_modes_begin(void);
Bool xddx_modes_failed(void);
static xf86OutputPtr setup(void)
{
    memset(&port,0,sizeof(port));memset(&scrn,0,sizeof(scrn));memset(privates,0,sizeof(privates));
    memset(&display,0,sizeof(display));
    port.sv=&services;port.driver=&driver;port.alloc_owner=1;xddx_current=&port;
    port.screens[0].scrn=&scrn;xf86Screens[0]=&scrn;scrn.privates=privates;scrn.display=&display;
    scrn.pScreen=&port.screens[0].screen;
    for(unsigned i=0;i<4;i++) {model[i].next=i<3?&model[i+1]:NULL;model[i].prev=i?&model[i-1]:NULL;}
    port.screens[0].pool=model;
    xf86CrtcConfigInit(&scrn,&config_funcs);
    xf86OutputPtr o=xf86OutputCreate(&scrn,&funcs,"VGA-1");assert(o);
    mode_reads=validates=0;connected=TRUE;transport_fault=have_modes=validation_fault=FALSE;
    return o;
}
static void cleanup(xf86OutputPtr o)
{
    xf86CrtcConfigPtr c=XF86_CRTC_CONFIG_PTR(&scrn);
    xf86OutputDestroy(o);xfree(c->output);xfree(c);
    xddx_free_owner(1);assert(!live);xddx_current=NULL;xf86Screens[0]=NULL;
}
int main(void)
{
    xf86OutputPtr o=setup();
    xddx_modes_begin();xf86ProbeOutputModes(&scrn,2048,2048);
    assert(!port.fault && !xddx_modes_failed() && mode_reads==1 && validates==3);
    DisplayModePtr m=o->probed_modes;
    assert(m && m->HDisplay==1024 && m->VRefresh>59 && m->VRefresh<61);
    assert(m->next && m->next->HDisplay==800 && m->next->next && m->next->next->HDisplay==640);
    assert(!m->next->next->next && m->CrtcHDisplay==1024);
    /* Reprobe, restricted extent, sort/deduplicate a real preferred mode. */
    have_modes=TRUE;xf86ProbeOutputModes(&scrn,800,600);
    assert(!port.fault && o->probed_modes && o->probed_modes->HDisplay==640);
    assert(o->probed_modes->type&M_T_PREFERRED);
    for(m=o->probed_modes;m;m=m->next)assert(m->HDisplay<=800 && m->VDisplay<=600);
    connected=FALSE;unsigned before=mode_reads;xf86ProbeOutputModes(&scrn,2048,2048);
    assert(!o->probed_modes && mode_reads==before);
    connected=TRUE;transport_fault=TRUE;before=mode_reads;
    xf86ProbeOutputModes(&scrn,2048,2048);assert(port.fault && mode_reads==before);
    cleanup(o);
    o=setup();
    /* Pinned OutputOpts tokens: PreferredMode=0, MaxClock=9, Rotate=11. */
    OptionInfoRec options[]={
        {0,"PreferredMode",OPTV_STRING,{.str="800x600"},TRUE},
        {9,"MaxClock",OPTV_FREQ,{.freq={50000,OPTUNITS_KHZ}},TRUE},
        {11,"Rotate",OPTV_STRING,{.str="left"},TRUE},
        {-1,NULL,OPTV_NONE,{0},FALSE}
    };
    o->options=options;xf86ProbeOutputModes(&scrn,2048,2048);
    assert(!port.fault && o->initial_rotation==RR_Rotate_90);
    assert(o->probed_modes && o->probed_modes->HDisplay==800 && (o->probed_modes->type&M_T_USERPREF));
    for(m=o->probed_modes;m;m=m->next)assert(m->Clock<=50000);
    cleanup(o);
    o=setup();
    XF86ConfModeLineRec line={.ml_identifier="configured-640",.ml_clock=25175,
        .ml_hdisplay=640,.ml_hsyncstart=656,.ml_hsyncend=752,.ml_htotal=800,
        .ml_vdisplay=480,.ml_vsyncstart=490,.ml_vsyncend=492,.ml_vtotal=525};
    XF86ConfModesRec section={.modes_identifier="resolved",.mon_modeline_lst=&line};
    assert(xf86findModes("Resolved",&section)==&section && !xf86findModes("missing",&section));
    XF86ConfModesLinkRec link={.ml_modes=&section};
    XF86ConfMonitorRec monitor={.mon_modes_sect_lst=&link,.mon_n_hsync=1,.mon_hsync={{60,30}},
        .mon_n_vrefresh=1,.mon_vrefresh={{62,58}}};
    char *preference[]={"configured-640",NULL};display.modes=preference;o->conf_monitor=&monitor;
    xf86ProbeOutputModes(&scrn,2048,2048);
    assert(!port.fault && o->probed_modes && !strcmp(o->probed_modes->name,"configured-640"));
    assert(o->probed_modes->type&M_T_USERPREF);
    unsigned calls=mode_reads;monitor.mon_n_hsync=CONF_MAX_HSYNC+1;
    xf86ProbeOutputModes(&scrn,2048,2048);assert(port.fault && mode_reads==calls);
    cleanup(o);
    o=setup();validation_fault=TRUE;xf86ProbeOutputModes(&scrn,2048,2048);
    assert(port.fault && validates==1);cleanup(o);
    /* Every default-mode allocation cut is observable, with balanced
     * cleanup; no silent successful partially allocated mode policy. */
    o=setup();unsigned base=allocations;xf86ProbeOutputModes(&scrn,2048,2048);
    unsigned count=allocations-base;cleanup(o);
    for(unsigned cut=1;cut<=count;cut++) {
        o=setup();fail_at=allocations+cut;xddx_modes_begin();
        xf86ProbeOutputModes(&scrn,2048,2048);assert(xddx_modes_failed());
        fail_at=0;cleanup(o);
    }
    puts("Pinned output probing: non-DDC defaults, ranges/size/clock, preferred/deduplicated/configured modes, rotation option, disconnect, checked callbacks and all default-mode allocation cuts PASS");
}
