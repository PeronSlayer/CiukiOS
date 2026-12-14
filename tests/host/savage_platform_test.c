/* Actual DDX platform provider, registry/VMM and firmware boundary model.
 * SPDX-License-Identifier: MIT */
#define main ddx_reference_fixture_main
#include "savage_ddx_test.c"
#undef main
#include <ciuki/kernel.h>
#include <ciuki/abi.h>
#include <ciuki/registry.h>
#include <ciuki/cpu.h>
#include <ciuki/mm.h>
#include "src/kernel/drivers/video/xddx/include/bios.h"
#include "src/kernel/drivers/video/s3savage/panel_fit.h"
#include "src/kernel/drivers/video/s3savage/savage2d.h" /* fx-modeset round 3: the owner end to end */
#include <stdarg.h>
static struct model card_model;
static struct resource ledger[64]; /* fx-wormsflick round 2: room for the retrace-wait claims */
static unsigned ledger_count,bios_calls,map_calls,revoke_calls,fail_claim,fail_map,fail_bios,fail_release;
static void *allocations[64];static unsigned allocation_count;
static uint8_t aperture_bytes[0x20000];
static bool biosfast_watch,biosfast_seed;
static unsigned biosfast_bytes,biosfast_mode_calls;
static void biosfast_before_mode(void);
static void biosfast_after_snapshot(void);
struct ciuki_boot_info g_boot;
volatile uint64_t g_ticks;
struct task *g_current;
bool g_cpu_tsc;
uint64_t g_tsc_per_ms;
static struct fb_device current_fb;
const struct fb_device *fbdev_get(void){return &current_fb;}
static struct pci_func pci={.class_code=3,.vendor=0x5333,.device=0x8c2e,.command=3,
    .bar={0xe1000000,0xe0000000,0xe2000000}};
unsigned pci_count(void){return 1;}
const struct pci_func *pci_get(unsigned i){return i?NULL:&pci;}
const struct resource *registry_get(unsigned i){return i<ledger_count?&ledger[i]:NULL;}
int registry_claim(enum res_type t,uint32_t start,uint32_t end,const char *owner,bool share)
{
    assert(!share && start<end);
    if(ledger_count==fail_claim)return -16;
    for(unsigned i=0;i<ledger_count;i++)if(ledger[i].state!=RS_RELEASED && ledger[i].type==t && start<ledger[i].end && ledger[i].start<end)return -22;
    assert(ledger_count<64);unsigned h=ledger_count++;
    ledger[h]=(struct resource){t,start,end,owner,100+h,RS_CLAIMED,false};return (int)h;
}
int registry_activate(int h,gen_t g){assert(ledger[h].generation==g);ledger[h].state=RS_ACTIVE;return 0;}
int registry_quiesce(int h,gen_t g,registry_idle_proof_fn proof){assert(ledger[h].generation==g);if(!proof(h,g))return -5;ledger[h].state=RS_QUIESCING;return 0;}
int registry_release(int h,gen_t g){assert(ledger[h].generation==g);if((unsigned)h==fail_release)return -5;ledger[h].state=RS_RELEASED;return 0;}
int registry_quarantine(int h,gen_t g){assert(ledger[h].generation==g);ledger[h].state=RS_QUARANTINED;return 0;}
void *vmm_reserve_mmio(uint32_t bytes)
{
    assert(allocation_count<64);void *p=calloc(1,bytes);assert(p);allocations[allocation_count++]=p;return p;
}
/* fx-kmod K2 (KM10.5): a larger lease gives the smaller window back (platform_alias) and
 * SAVAGE.CKM's exit (savage_platform_module_release) the last one. The windows stay in
 * allocations[] (reset_platform frees them); the count is checked. */
static unsigned window_releases;
void vmm_release_mmio(void *w,uint32_t cap)
{
    bool known=false;for(unsigned i=0;i<allocation_count;i++)known|=allocations[i]==w;
    assert(known && cap);window_releases++;
}
void *vmm_replace_mmio(void *w,uint32_t cap,uint32_t physical,uint32_t bytes)
{
    assert(bytes<=cap);if(++map_calls==fail_map)return NULL;
    if(physical==0xa0000)return aperture_bytes;
    if(physical==(pci.bar[0]&~15u))return card_model.mmio;
    return w;
}
void *vmm_replace_framebuffer(void *w,uint32_t cap,uint32_t physical,uint32_t bytes)
{ (void)physical;assert(bytes<=cap);if(++map_calls==fail_map)return NULL;
  if(biosfast_watch && physical==current_fb.phys)biosfast_after_snapshot();
  if(biosfast_seed)memset(w,0xa5,bytes);return w; }
void vmm_revoke_mmio(void *p,uint32_t bytes){assert(p && bytes);revoke_calls++;}
bool vmm_cache_alias_ok(uint32_t physical,uint32_t bytes,uint32_t flags){(void)physical;(void)bytes;return !flags;}
void framebuffer_write_drain(void){}
uint64_t deadline_after_ms(uint32_t ms){return g_ticks+ms;}
bool deadline_passed(uint64_t d){return g_ticks>=d;}
/* The kernel's udelay (core/sync.c): a busy wait of at most 1000 us, -EINVAL
 * above it without waiting (fx-q3front: the earlier mock accepted any length,
 * so upstream's usleep(10000) in SavageGEReset never met the bound). */
static unsigned delay_calls,fail_delay_at=UINT32_MAX;
int udelay(uint32_t us)
{
    if(us>1000)return -EINVAL;
    if(++delay_calls==fail_delay_at)return -EFAULT;
    card_model.delay+=us;return 0;
}
/* fx-q3audio: the busy wait between two kernel safe points (core/task.c
 * kpreempt_point); upstream usleep() gives the CPU away, the port must offer
 * a safe point at least every 1000 us (f0-42 R1). */
static uint64_t point_delay,point_gap_max;static unsigned points;
void kpreempt_point(void)
{
    uint64_t gap=card_model.delay-point_delay;if(gap>point_gap_max)point_gap_max=gap;
    point_delay=card_model.delay;points++;
}
int biosvm_video_prepare(void){return 0;}
/* owner.c (linked for the shared savage2d symbols) and the platform glue log
 * through klog; the fixture keeps every line for the step assertions. */
static char klog_text[16384];static unsigned klog_used;
void klog(const char *fmt,...)
{
    va_list ap;va_start(ap,fmt);char line[512];int n=vsnprintf(line,sizeof(line),fmt,ap);va_end(ap);
    if(n<0)return;if((unsigned)n>=sizeof(line))n=sizeof(line)-1;
    if(klog_used+(unsigned)n+2<sizeof(klog_text)){memcpy(klog_text+klog_used,line,(size_t)n);klog_used+=(unsigned)n;klog_text[klog_used++]='\n';klog_text[klog_used]=0;}
}
uint64_t ktime_cycles(void){return g_ticks;}
void task_yield(void){}
int registry_offer_takeover(int h,gen_t g,const char *successor,registry_idle_proof_fn proof)
{(void)h;(void)g;(void)successor;(void)proof;return -95;}
int biosvm_xddx_quarantine(const struct xddx_bios_lease *l)
{for(unsigned i=0;i<4;i++)registry_quarantine(l->handles[i],l->generations[i]);return 0;}
/* fx-q3lease: the trial machine's video BIOS catalogue (bios_count=37 in
 * its boot log; the 28 linear modes the boot loader listed are reproduced). */
static const struct {uint16_t id,w,h,bpp;} panel_modes[]={
    {0x100,640,400,8},{0x101,640,480,8},{0x103,800,600,8},{0x105,1024,768,8},{0x10e,320,200,16},
    {0x10f,320,200,32},{0x111,640,480,16},{0x112,640,480,32},{0x114,800,600,16},{0x115,800,600,32},
    {0x117,1024,768,16},{0x118,1024,768,32},{0x12e,320,200,8},{0x131,320,240,8},{0x133,320,240,16},
    {0x134,320,240,32},{0x141,400,300,8},{0x143,400,300,16},{0x144,400,300,32},{0x151,512,384,8},
    {0x153,512,384,16},{0x154,512,384,32},{0x171,720,480,8},{0x173,720,480,16},{0x175,720,480,32},
    {0x17c,720,576,8},{0x17e,720,576,16},{0x17f,720,576,32}};
#define PANEL_MODES (sizeof(panel_modes)/sizeof(panel_modes[0]))
/* Listed by 4F00h but refused by 4F01h on the panel (status 014Fh). */
static const uint16_t panel_refused[]={0x107,0x11a,0x11b};
static bool panel_catalogue;
/* fx-hlshell round 2: the T23's S3 BIOS programs the flat-panel compensation
 * registers on every mode set (boot logs: sr54..57=1f/1f/1f/7f after mode
 * 0Dh, the centred values after the VESA modes). The model writes the
 * centred choice for the mode's class: SR54/56 HCE/VCE (10h) without
 * GRAPH EXP, SR55/57 the mode's class bit (S3 RE046-B pp. 55-58). The
 * independent review's probe (build/lead-scratch/hlq3-rev/probe) used the
 * same model. Off: the BIOS leaves SR54-SR57 alone (round 1's model). */
static bool panel_bios_fp=true;
static unsigned panel_vbe_refuse; /* 4F00h answers 014Fh this many times */
static bool panel_sxga; /* round 2 (H2): the BIOS also lists 1A0h, 1400x1050x16 (an SXGA+ panel's native mode) */
/* fx-panelfix (T23 boot 143): the BIOS also programs the rest of the S3
 * RE046-B flat-panel block for each mode, registers upstream's SavageSave/
 * SavageWriteMode do not cover (SR5C/SR5D display-enable and sync position,
 * the FP blank/sync SR62-SR65 and SR6A-SR6D). Which of them the T23's BIOS
 * changes is not logged; the model gives each mode size its own values
 * there, so a return that never reprograms the panel keeps the lease mode's
 * state. panel_bios_t23: SR54-SR57 as the T23's BIOS really leaves them for
 * every mode, desktop included (1f 1f 1f 7f, [dosvm] fullscreen_s3_mode and
 * the boot 143 step=panel-fit record). panel_refuse_mode: the 4F02h of that
 * mode answers 014Fh once. */
static bool panel_bios_block=true,panel_bios_t23;
static unsigned panel_refuse_mode;
static void panel_bios_block_set(unsigned w,unsigned h)
{
    bool native=w==1024 && h==768;
    card_model.sr[0x5c]=(uint8_t)(native?0x07:0x05);card_model.sr[0x5d]=(uint8_t)(native?0x07:0x04);
    card_model.sr[0x62]=(uint8_t)(w/8-1);card_model.sr[0x63]=(uint8_t)((1024-w)/8);
    card_model.sr[0x64]=(uint8_t)(w/8+2);card_model.sr[0x65]=(uint8_t)(w/8+14);
    card_model.sr[0x6a]=(uint8_t)(h-1);card_model.sr[0x6b]=(uint8_t)((768-h)/2);
    card_model.sr[0x6c]=(uint8_t)(h+2);card_model.sr[0x6d]=(uint8_t)(h+6);
}
static void panel_bios_mode_set(uint16_t id)
{
    for(unsigned i=0;i<PANEL_MODES;i++)if(panel_modes[i].id==(id&0x1ff)){
        if(panel_bios_block)panel_bios_block_set(panel_modes[i].w,panel_modes[i].h);
        if(!panel_bios_fp)continue;
        if(panel_bios_t23){card_model.sr[0x54]=0x1f;card_model.sr[0x55]=0x1f;card_model.sr[0x56]=0x1f;card_model.sr[0x57]=0x7f;continue;}
        card_model.sr[0x54]=0x10;card_model.sr[0x55]=savage_panel_hclass(panel_modes[i].w);
        card_model.sr[0x56]=0x10;card_model.sr[0x57]=savage_panel_vclass(panel_modes[i].h);
    }
}
/* fx-modeset round 2: firmware state A (T23 boot 141): the BIOS 4F02h
 * darkens the panel (SR31 bit 4) and the biosvm guard relights it, one
 * panel power cycle per mode set; state B (boot 143): the BIOS keeps it lit. */
static bool modeset_state_a;
static unsigned modeset_panel_cycles;
static int panel_firmware(struct xddx_regs *r,void *data,unsigned bytes)
{
    uint8_t *p=data;
    if(r->ax==0x4f00 && panel_vbe_refuse){panel_vbe_refuse--;memset(p,0,bytes);r->ax=0x14f;return 0;}
    if(r->ax==0x4f02 && panel_refuse_mode && (r->bx&0x1ff)==panel_refuse_mode){
        panel_refuse_mode=0;int e=record(&card_model,BIOS,r->ax,r->bx,r->cx,r->dx);r->ax=0x14f;return e;}
    if(r->ax==0x4f02){
        int e=bios(&card_model,r);
        if(!e && r->ax==0x4f){
            panel_bios_mode_set(r->bx);
            if(modeset_state_a && (card_model.sr[0x31]&0x10)){
                card_model.sr[0x31]&=(uint8_t)~0x10u; /* state A: the BIOS darkens the panel */
                card_model.sr[0x31]|=0x10;            /* the guard's SR31 relight */
                modeset_panel_cycles++;
            }
        }
        return e;
    }
    if(r->ax==0x4f00){
        memset(p,0,bytes);
        unsigned n=0;
        for(unsigned i=0;i<PANEL_MODES;i++,n++)memcpy(p+512+n*2,&panel_modes[i].id,2);
        for(unsigned i=0;i<3;i++,n++)memcpy(p+512+n*2,&panel_refused[i],2);
        if(panel_sxga){uint16_t id=0x1a0;memcpy(p+512+n*2,&id,2);n++;}
        uint16_t last=0xffff;memcpy(p+512+n*2,&last,2);r->ax=0x4f;return 0;
    }
    if(r->ax==0x4f01){
        memset(p,0,bytes);r->ax=0x14f;
        for(unsigned i=0;i<PANEL_MODES;i++)if(panel_modes[i].id==(r->cx&0x1ff)){
            unsigned w=panel_modes[i].w,h=panel_modes[i].h,bpp=panel_modes[i].bpp,pitch=w*(bpp/8);
            p[0]=0x9b;p[16]=(uint8_t)pitch;p[17]=(uint8_t)(pitch>>8);
            p[18]=(uint8_t)w;p[19]=(uint8_t)(w>>8);p[20]=(uint8_t)h;p[21]=(uint8_t)(h>>8);
            p[24]=1;p[25]=(uint8_t)bpp;p[27]=bpp==8?4:6;r->ax=0x4f;
        }
        if(panel_sxga && (r->cx&0x1ff)==0x1a0){
            p[0]=0x9b;p[16]=(uint8_t)2800;p[17]=(uint8_t)(2800>>8);p[18]=(uint8_t)1400;p[19]=(uint8_t)(1400>>8);
            p[20]=(uint8_t)1050;p[21]=(uint8_t)(1050>>8);p[24]=1;p[25]=16;p[27]=6;r->ax=0x4f;
        }
        return record(&card_model,BIOS,r->ax,r->bx,r->cx,r->dx);
    }
    if(r->ax==0x4f14 && r->bx==0x0201){r->ax=0x4f;r->di=60;r->dx=0;return record(&card_model,BIOS,r->ax,r->bx,r->cx,r->dx);}
    /* The panel's refresh is fixed: the S3 set-refresh call answers 014Fh. */
    if(r->ax==0x4f14 && r->bx==0x0001){int e=record(&card_model,BIOS,r->ax,r->bx,r->cx,r->dx);r->ax=0x14f;return e;}
    return bios(&card_model,r);
}
static unsigned broker_refusals;
static int model_firmware(struct xddx_regs *r,void *data,unsigned bytes);
/* fx-q3native: the register contract of the real broker (vm/biosvm.c
 * biosvm_xddx_call): the request allowlist refuses with -EINVAL before any
 * execution; a data call runs with ES:DI on the broker scratch (DI=0800h,
 * which the BIOS preserves) and every segment register returns zero. The
 * earlier mock asserted the allowlist on the caller's registers but left
 * DI as the caller passed it, so the 4F01h -> 4F14h/0201h sequence of
 * SavageGetBIOSModes never met the DI the hardware returned. */
static int mock_firmware(void *arg,struct xddx_regs *r,void *data,unsigned bytes)
{
    const struct xddx_bios_lease *l=arg;
    struct biosvm_regs call={.interrupt=r->num,.eax=r->ax,.ebx=r->bx,.ecx=r->cx,.edx=r->dx,.edi=r->di};
    if(!xddx_bios_request(&call,bytes)){broker_refusals++;return -EINVAL;}
    assert(l->deadline_ms>g_ticks);
    for(unsigned i=0;i<4;i++)assert(ledger[l->handles[i]].generation==l->generations[i] && ledger[l->handles[i]].state==RS_ACTIVE);
    if(++bios_calls==fail_bios)return -5;
    if(biosfast_watch && r->ax==0x4f02)biosfast_before_mode();
    if(bytes)r->di=0x800;
    int e=model_firmware(r,data,bytes);
    r->es=0;return e;
}
static int model_firmware(struct xddx_regs *r,void *data,unsigned bytes)
{
    if(panel_catalogue)return panel_firmware(r,data,bytes);
    if(r->ax==0x4f00){
        uint8_t *p=data;memset(p,0,bytes);
        for(unsigned i=0;i<9;i++){uint16_t id=(uint16_t)(0x100+i);memcpy(p+512+i*2,&id,2);}
        uint16_t last=0xffff;memcpy(p+530,&last,2);r->ax=0x4f;return 0;
    }
    return bytes?catalogue_info(&card_model,r,data,bytes):catalogue_bios(&card_model,r);
}
void biosvm_xddx_services(const struct xddx_bios_lease *l,struct xddx_services *out)
{*out=(struct xddx_services){.ctx=(void *)l,.int10_data=mock_firmware};}
static uint8_t host_in(uint16_t port){return vin(&card_model,port);}
static void host_out(uint16_t port,uint8_t v){vout(&card_model,port,v);}
static uint16_t host_inw(uint16_t port){return host_in(port)|(uint16_t)host_in(port+1)<<8;}
static void host_outw(uint16_t port,uint16_t v){host_out(port,(uint8_t)v);host_out(port+1,(uint8_t)(v>>8));}
#define inb host_in
#define outb host_out
#define cpu_inw host_inw
#define cpu_outw host_outw
#include "src/kernel/drivers/video/s3savage/platform.c"
#undef inb
#undef outb
#undef cpu_inw
#undef cpu_outw
static void biosfast_before_mode(void)
{
    /* fx-biosfast round 2: the clear's own mapping covers the frame (a larger
     * reservation kept from an earlier lease is no evidence). */
    assert(linear_mapping && linear_bytes>=biosfast_bytes && linear_capacity>=biosfast_bytes);
    for(unsigned i=0;i<biosfast_bytes;i++)assert(linear_mapping[i]==0);
    biosfast_mode_calls++;
}
static void biosfast_after_snapshot(void)
{
    uint8_t saved[4];assert(ddx && !savage_ddx_saved_panel(ddx,saved));
}
static struct fb_device initial(void)
{
    return (struct fb_device){.width=1024,.height=768,.pitch=4096,.size=3145728,.phys=0xe0000000,
        .present=true,.bpp=32,.mode_id=0x108,.handle=0,.generation=42};
}
static void reset_platform(void)
{
    assert(!ddx);
    for(unsigned i=0;i<RESOURCE_COUNT;i++)resources[i]=(struct xddx_resource){.handle=-1};
    for(unsigned i=0;i<allocation_count;i++)free(allocations[i]);allocation_count=0;
    linear_window=NULL;linear_mapping=NULL;linear_capacity=0;gpu=NULL;published=away=power_saved=false;strikes=0;
    strikes8=0;lease8=false;lease8_bits=0;
    ledger_count=1;bios_calls=map_calls=revoke_calls=0;fail_claim=fail_map=fail_bios=fail_release=UINT32_MAX;
    struct fb_device f=initial();current_fb=f;ledger[0]=(struct resource){RES_MMIO,f.phys,f.phys+f.size,"fbdev",42,RS_QUIESCING,false};
    memset(&g_boot,0,sizeof(g_boot));g_boot.display.tag=CBI_DISPLAY_TAG;g_boot.display.vram_bytes=16u<<20;
    g_boot.display.mode_count=9;
    for(unsigned i=0;i<9;i++)g_boot.display.modes[i]=(struct ciuki_boot_display_mode){(uint16_t)(0x100+i),
        (uint16_t)(i/3==0?640:i/3==1?800:1024),(uint16_t)(i/3==0?480:i/3==1?600:768),
        (uint16_t)(i%3==0?8:i%3==1?16:32),(uint16_t)((i/3==0?640:i/3==1?800:1024)*(i%3==0?1:i%3==1?2:4)),1,0};
    init_model(&card_model,0x8c2e,true);g_ticks=0;
    catalogue_forget();panel_written=false;transaction_lease=false; /* fx-hlshell: every case starts with a fresh boot's catalogue */
    panel_bios_fp=true;panel_vbe_refuse=0;panel_sxga=false;
    panel_bios_block=true;panel_bios_t23=false;panel_refuse_mode=0; /* fx-panelfix */
}
static void panel_platform(void)
{
    /* fx-q3lease: the trial machine. SuperSavage/IX with BAR0 MMIO, BAR1
     * linear framebuffer and no BAR2, 15532032 bytes of VRAM, a 1024x768 TFT
     * panel without EDID, the desktop in BIOS mode 118h. */
    reset_platform();panel_catalogue=true;
    pci.bar[0]=0xc0100000;pci.bar[1]=0xe8000008;pci.bar[2]=0;pci.command=7;
    struct fb_device f=initial();f.phys=0xe8000000;f.mode_id=0x118;current_fb=f;
    ledger[0]=(struct resource){RES_MMIO,f.phys,f.phys+f.size,"fbdev",42,RS_QUIESCING,false};
    g_boot.display.vram_bytes=15532032;g_boot.display.mode_count=PANEL_MODES;
    for(unsigned i=0;i<PANEL_MODES;i++)g_boot.display.modes[i]=(struct ciuki_boot_display_mode){panel_modes[i].id,
        panel_modes[i].w,panel_modes[i].h,panel_modes[i].bpp,(uint16_t)(panel_modes[i].w*(panel_modes[i].bpp/8)),1,0};
    init_model(&card_model,0x8c2e,true);
}
static void panel_restore(void)
{
    panel_catalogue=false;pci.bar[0]=0xe1000000;pci.bar[1]=0xe0000000;pci.bar[2]=0xe2000000;pci.command=3;
}
static void panel_lease(void);
static void q3front_cases(void);
static void savagecob_cases(void);
static void lease8_cases(void);
static void lease_gamma_cases(void); /* fx-d3dsav round 2 */
static void all_released(void)
{for(unsigned i=1;i<ledger_count;i++)assert(ledger[i].state==RS_RELEASED);}
static void exit_release_cases(void);
static void biosfast_cases(void);
static void biosfast_padded_cases(void);
static void hlshell_cases(void);
static void panelfix_cases(void);
static void modeset_cases(void);
static void modeset_round3(void);
int main(void)
{
    setvbuf(stdout,NULL,_IONBF,0);reset_platform();struct fb_device f=initial();
    assert(savage_display_supported(&f,0x111));assert(!savage_display_prepare(&f,0x111));
    assert(!savage_display_begin(0x111));struct display_lfb lfb;
    assert(!savage_display_lfb(&lfb) && lfb.width==640 && lfb.bpp==16 && lfb.pitch==1280);
    assert(!savage_display_set_mode(0x105));assert(!savage_display_lfb(&lfb) && lfb.bpp==32 && lfb.width==800);
    assert(!savage_display_end());savage_display_complete(true);all_released();assert(revoke_calls>=4);
    puts("Runtime Savage DDX: resource-backed ScreenInit/SwitchMode/VT restore, BIOS enumeration and 16/32-bpp LFB PASS");
    /* A published Win32 lease reborrows the current stopped generation and
     * switches without end/ScreenInit or replacing its desktop snapshot. */
    reset_platform();f=initial();
    assert(!savage_display_prepare(&f,0x111) && !savage_display_begin(0x111));
    struct fb_device seam;
    assert(!savage_display_publish(&seam));
    current_fb=seam;current_fb.handle=0;current_fb.generation=44;current_fb.size=f.size;
    ledger[0].generation=44;ledger[0].end=ledger[0].start+f.size;
    int seam_error=savage_display_set_mode(0x105);
    if(seam_error){printf("fx-modeseam published switch error=%d\n%s",seam_error,klog_text);abort();}
    assert(desktop.mode_id==f.mode_id);
    assert(!savage_display_publish(&seam) && seam.width==800 && seam.bpp==32);
    current_fb=seam;current_fb.handle=0;current_fb.generation=45;current_fb.size=f.size;
    ledger[0].generation=45;ledger[0].end=ledger[0].start+f.size;
    assert(!savage_display_set_mode(0x111) && desktop.mode_id==f.mode_id);
    assert(!savage_display_publish(&seam) && seam.width==640 && seam.bpp==16);
    current_fb=seam;current_fb.handle=0;current_fb.generation=46;current_fb.size=f.size;
    ledger[0].generation=46;ledger[0].end=ledger[0].start+f.size;
    assert(!savage_display_end());savage_display_complete(true);all_released();
    puts("PASS fx-modeseam Savage published lease: fresh stopped generations, 640x480x16 -> 800x600x32 -> 640x480x16, original desktop snapshot retained");
    /* fx-gpuhist round 27 (lead decision 5): a 32K-colour mode (0x131, 640x400 RGB 5-5-5) is the DDX's depth 15, as
     * xf86-video-savage 2.3.9 offers it: 16 bits per pixel in memory, CR67 "15bpp" (SavageModeInit 0x20, 0x30 on the
     * mobile series), and the published scanout carries the X1R5G5B5 layout fbdev and the 3D families convert to */
    reset_platform();assert(savage_display_supported(&f,0x131));assert(!savage_display_prepare(&f,0x131));
    assert(!savage_display_begin(0x131));
    assert(!savage_display_lfb(&lfb) && lfb.width==640 && lfb.height==400 && lfb.bpp==16 && lfb.pitch==1280);
    assert((card_model.cr[0][0x67]&0xe0)==0x20 || (card_model.cr[1][0x67]&0xe0)==0x20);
    {
        struct fb_device x555;assert(!savage_display_publish(&x555));all_released();
        assert(x555.bpp==16 && x555.red_size==5 && x555.red_pos==10 && x555.green_size==5 && x555.green_pos==5 &&
               x555.blue_size==5 && !x555.blue_pos && x555.pitch==1280);
        assert(!savage_display_end());savage_display_complete(true);all_released();
    }
    puts("Runtime Savage DDX: 32K-colour mode as depth 15 (CR67 15bpp, X1R5G5B5 scanout) PASS");
    reset_platform();assert(!savage_display_supported(&f,3) && !savage_display_supported(&f,0x13));
    assert(!savage_display_prepare(&f,0x100) && !savage_display_begin(0x100));
    assert(!savage_display_lfb(&lfb) && lfb.bpp==8 && savage_ddx_dac_bits(ddx)==8);
    unsigned before_bios=bios_calls;struct biosvm_regs private_call={.interrupt=0x10,.eax=0x4f14,.ebx=1};
    assert(savage_display_vbe(&private_call,NULL,0)==-EOPNOTSUPP && bios_calls==before_bios);
    struct biosvm_regs mode_info={.interrupt=0x10,.eax=0x4f01,.ecx=0x100};uint8_t mode_bytes[256];
    assert(!savage_display_vbe(&mode_info,mode_bytes,sizeof(mode_bytes)) && mode_info.eax==0x4f && mode_bytes[25]==8);
    uint8_t crtc[59]={0};const unsigned totals[]={800,656,752,525,490,492};
    for(unsigned i=0;i<6;i++){crtc[i*2]=(uint8_t)totals[i];crtc[i*2+1]=(uint8_t)(totals[i]>>8);}
    uint32_t clock=25175000;memcpy(crtc+13,&clock,4);crtc[12]=12;
    assert(!savage_display_set_timing(0x100,crtc));
    crtc[0]=1;crtc[1]=0;before_bios=bios_calls;
    assert(savage_display_set_timing(0x100,crtc)==-EINVAL && bios_calls==before_bios);
    assert(!savage_display_end());all_released();
    puts("Runtime Savage DDX: verified 8-bit DAC/palette, explicit timing validation, guest VBE query and private-service refusal PASS");
    reset_platform();assert(!savage_display_prepare(&f,0x111));assert(!savage_display_begin(0x111));
    struct fb_device next;assert(!savage_display_publish(&next));all_released();assert(!linear_mapping && next.bpp==16);
    current_fb=next;current_fb.handle=0;current_fb.generation=44;
    ledger[0].generation=44;ledger[0].end=ledger[0].start+next.size;
    assert(!savage_display_end());savage_display_complete(true);all_released();
    puts("Runtime Savage DDX: publish revokes aliases, new resource generations restore the retained desktop snapshot PASS");
    reset_platform();assert(!savage_display_dpms(&f,3));assert(ddx);assert(!savage_display_dpms(&f,0));all_released();
    reset_platform();assert(!savage_display_power(&f,false));assert(away && power_saved);assert(!savage_display_power(&f,true));all_released();
    puts("Runtime Savage DDX: DPMS and suspend/resume use upstream hooks PASS");
    for(unsigned kind=0;kind<3;kind++){
        reset_platform();if(kind==0)fail_claim=2;if(kind==1)fail_map=2;if(kind==2)fail_bios=1;
        assert(!savage_display_prepare(&f,0x111));assert(savage_display_begin(0x111)<0);assert(!savage_display_end());all_released();
    }
    reset_platform();assert(!savage_display_prepare(&f,0x111));assert(!savage_display_begin(0x111));
    fail_release=resources[REGISTERS].handle;assert(savage_display_end()==-5);assert(!ddx && !resources[REGISTERS].mapped);
    assert(ledger[fail_release].state==RS_QUARANTINED);
    reset_platform();fail_bios=1;klog_used=0;klog_text[0]=0;
    assert(!savage_display_prepare(&f,0x111));assert(savage_display_begin(0x111)<0);
    assert(strstr(klog_text,"[savage-ddx] step=vbe-info mode=273 error=-5"));assert(!savage_display_end());all_released();
    puts("Runtime Savage DDX: partial claims/maps, firmware failure and release quarantine PASS");
    panel_lease();
    hlshell_cases();
    panelfix_cases();
    biosfast_cases();
    modeset_cases();
    q3front_cases();
    savagecob_cases();
    lease8_cases();
    lease_gamma_cases();
    exit_release_cases();
    reset_platform();for(unsigned i=0;i<allocation_count;i++)free(allocations[i]);return 0;
}
/* fx-kmod K2 (KM10.5, section 11 "Unload returns the MMIO windows"): before K2 a larger lease
 * reserved a new window and kept the smaller one for the boot, so an unload returned only the
 * last window and every reload repeated the loss. */
static void exit_release_cases(void)
{
    reset_platform();window_releases=0;struct fb_device f=initial();
    assert(!savage_display_prepare(&f,0x111) && !savage_display_begin(0x111));      /* 640x480x16 */
    void *small=linear_window;unsigned small_capacity=linear_capacity;
    assert(small && linear_mapping && store);
    savage_platform_module_release();                                                /* in use: kept */
    assert(linear_window==small && store && !window_releases);
    assert(!savage_display_set_mode(0x105)); /* blacking already reserved both frame extents */
    assert(linear_capacity==small_capacity && linear_window==small && !window_releases);
    /* A genuinely larger mapping still returns the smaller reservation. */
    assert(!platform_window(small_capacity+PAGE_SIZE));
    assert(linear_capacity>small_capacity && linear_window!=small && window_releases==1);
    assert(!savage_display_end());savage_display_complete(true);all_released();
    assert(!ddx && !linear_mapping);
    savage_platform_module_release();
    assert(!linear_window && !linear_capacity && !store && window_releases==2);       /* the last window and the store */
    savage_platform_module_release();assert(window_releases==2);                     /* nothing left to give back */
    puts("Runtime Savage DDX: a growing lease returns the smaller window; the module exit returns the last one and the store PASS");
}

static void panel_lease(void)
{
    static const uint16_t leases[]={0x112,0x111,0x115,0x114,0x118,0x117};
    for(unsigned i=0;i<sizeof(leases)/sizeof(leases[0]);i++){
        panel_platform();struct fb_device f=current_fb;uint16_t id=leases[i];
        assert(savage_display_supported(&f,id));assert(!savage_display_prepare(&f,id));
        klog_used=0;klog_text[0]=0;
        int e=savage_display_begin(id);
        if(e){printf("panel lease %#x begin=%d\n%s",id,e,klog_text);abort();}
        struct fb_device next;e=savage_display_publish(&next);
        if(e){printf("panel lease %#x publish=%d\n%s",id,e,klog_text);abort();}
        const struct ciuki_boot_display_mode *b=NULL;
        for(unsigned j=0;j<PANEL_MODES;j++)if(g_boot.display.modes[j].id==id)b=&g_boot.display.modes[j];
        assert(b);
        if(next.width!=b->width || next.height!=b->height || next.bpp!=b->bpp || next.pitch!=b->pitch){
            printf("panel lease %#x published %ux%ux%u pitch %u, listed %ux%ux%u pitch %u\n",id,next.width,next.height,
                next.bpp,next.pitch,b->width,b->height,b->bpp,b->pitch);abort();}
        current_fb=next;current_fb.handle=0;current_fb.generation=44;
        ledger[0].generation=44;ledger[0].end=ledger[0].start+next.size;
        klog_used=0;klog_text[0]=0;
        assert(!savage_display_end());savage_display_complete(true);all_released();assert(!ddx && !strikes);
        char want[64];snprintf(want,sizeof(want),"[savage-ddx] step=leave_vt mode=%u error=0",id);
        assert(strstr(klog_text,want));
        assert(!broker_refusals);
    }
    /* fx-q3native: img55 trial log, step=screen-init mode=274/280 error=-22.
     * The same sequence with the desktop left in a text mode (saved CR31
     * without bits 1/3): LeaveVT restores through SavageSetTextMode, whose
     * AX=0083h the allowlist refused as well. */
    panel_platform();card_model.cr[0][0x31]=0x04;
    {
        struct fb_device f=current_fb;
        assert(!savage_display_prepare(&f,0x112));klog_used=0;klog_text[0]=0;
        if(savage_display_begin(0x112)){printf("%s",klog_text);abort();}
        unsigned before=bios_calls;klog_used=0;klog_text[0]=0;
        assert(!savage_display_end());savage_display_complete(true);all_released();
        assert(strstr(klog_text,"[savage-ddx] step=leave_vt mode=274 error=0") && bios_calls>before);
        assert(!broker_refusals && !ddx && !strikes);
        bool text=false;
        for(unsigned i=0;i<card_model.count;i++)if(card_model.events[i].type==BIOS && card_model.events[i].offset==0x83)text=true;
        assert(text);
    }
    panel_restore();
    puts("Runtime Savage DDX: panel app leases 640x480/800x600/1024x768 at 16/32 bpp on a BIOS-desktop SuperSavage/IX PASS");
}

/* fx-q3front, trial log q3-upd5 / q3-stuck-boot1 (SuperSavage/IX, desktop
 * 118h, Quake III lease 112h through the native DDX). */
static void q3front_lease(uint16_t id,struct fb_device *next)
{
    panel_platform();struct fb_device f=current_fb;
    assert(!savage_display_prepare(&f,id));klog_used=0;klog_text[0]=0;
    if(savage_display_begin(id)){printf("%s",klog_text);abort();}
    assert(!savage_display_publish(next));
    current_fb=*next;current_fb.handle=0;current_fb.generation=44;
    ledger[0].generation=44;ledger[0].end=ledger[0].start+next->size;
    /* The 2D/3D engines ran during the lease: the graphics engine is
     * enabled (CR66 bit 0), so upstream LeaveVT resets it (SavageGEReset,
     * usleep(10000) per step) before restoring; status idle as on the
     * trial machine (ALT_STATUS_WORD0 07e00000). */
    card_model.cr[0][0x66]|=1;card_model.cr[1][0x66]|=1;card_model.mmio[0x48c60/4]=0x07e00000;
    klog_used=0;klog_text[0]=0;
}
static void q3front_cases(void)
{
    /* 1. Black screen: a 32 bpp native mode enables the CLUT in the pixel
     * path (SR1B=18h) and restores an all-black DAC; the TrueColor ramp
     * must follow, as xf86HandleColormaps loads it under X. */
    panel_platform();struct fb_device f=current_fb;
    assert(!savage_display_prepare(&f,0x112));klog_used=0;klog_text[0]=0;
    if(savage_display_begin(0x112)){printf("%s",klog_text);abort();}
    assert((card_model.sr[0x1b]&0x18)==0x18);
    for(unsigned i=0;i<256;i++)for(unsigned c=0;c<3;c++)if(card_model.dac[i*3+c]!=i){
        printf("32 bpp lease CLUT entry %u channel %u = %u (expected the unit ramp)\n%s",i,c,card_model.dac[i*3+c],klog_text);abort();}
    assert(strstr(klog_text,"[savage-ddx] step=colormap mode=274 bpp=32 kind=truecolor-ramp error=0"));
    assert(!savage_display_end());savage_display_complete(true);all_released();
    puts("Runtime Savage DDX: 32 bpp native lease loads the TrueColor ramp into the enabled CLUT PASS");

    /* 2. LeaveVT after the engine ran: upstream usleep(10000) is waited in
     * udelay-sized steps instead of failing -EINVAL (step=leave_vt -22). */
    struct fb_device next;q3front_lease(0x112,&next);
    uint64_t before=card_model.delay;
    point_delay=card_model.delay;point_gap_max=0;points=0;
    int e=savage_display_end();
    if(e || !strstr(klog_text,"[savage-ddx] step=leave_vt mode=274 error=0")){printf("end=%d\n%s",e,klog_text);abort();}
    assert(card_model.delay-before>=10000); /* the GE reset waited its 10 ms steps */
    /* fx-q3audio: the same waits offer a kernel safe point every udelay
     * step. The fx-q3front loop held the CPU for the whole GE reset (one
     * 40 ms stretch here, 161-174 ms on the trial machine), and the audio
     * refill missed its lead at every Quake III lease return. */
    if(point_gap_max>1000 || card_model.delay-point_delay>1000 || points<40){
        printf("LeaveVT busy wait without safe point: max_gap_us=%llu tail_us=%llu points=%u waited_us=%llu\n",
            (unsigned long long)point_gap_max,(unsigned long long)(card_model.delay-point_delay),points,
            (unsigned long long)(card_model.delay-before));abort();}
    {char want[96];snprintf(want,sizeof(want),"waited_us=%llu points=",(unsigned long long)(card_model.delay-before));
     if(!strstr(klog_text,want)){printf("leave_vt record without %s\n%s",want,klog_text);abort();}}
    savage_display_complete(true);all_released();assert(!ddx && !strikes && !broker_refusals);
    puts("Runtime Savage DDX: LeaveVT after 3D (CR66 GE reset, 10 ms upstream waits) restores the desktop PASS");
    puts("Runtime Savage DDX: fx-q3audio LeaveVT waits offer a kernel safe point every <= 1000 us and record waited_us/points PASS");

    /* 3. A LeaveVT that still fails (a device fault in the restore) gives
     * the desktop back through the video BIOS on the same pinned lease. */
    q3front_lease(0x112,&next);delay_calls=0;fail_delay_at=1;
    unsigned bios_before=card_model.count;
    e=savage_display_end();fail_delay_at=UINT32_MAX;
    if(e){printf("end=%d\n%s",e,klog_text);abort();}
    assert(strstr(klog_text,"[savage-ddx] step=leave_vt mode=274 error=-14"));
    assert(strstr(klog_text,"[savage-ddx] step=firmware-restore mode=280 ax=004f"));
    bool restored=false;
    for(unsigned i=bios_before;i<card_model.count;i++)
        if(card_model.events[i].type==BIOS && card_model.events[i].offset==0x4f02 && card_model.events[i].width==(0x118u|0xc000u))restored=true;
    assert(restored);
    savage_display_complete(true);all_released();assert(!ddx && !broker_refusals);
    puts("Runtime Savage DDX: failed native return falls back to the firmware desktop mode PASS");

    /* 4. Neither restore works: the provider lets go of the head (resources
     * quarantined) and answers -ENODEV, so the display recovery continues
     * instead of retrying this end for ever (q3-stuck: end-claim -16 loop). */
    /* fx-panelfix: the 640x480 lease's end first sets the desktop mode
     * through the BIOS (call 1); the firmware restore is call 2. */
    q3front_lease(0x112,&next);delay_calls=0;fail_delay_at=1;fail_bios=bios_calls+2;
    e=savage_display_end();fail_delay_at=UINT32_MAX;fail_bios=UINT32_MAX;
    assert(e<0 && strstr(klog_text,"[savage-ddx] step=abandon mode=274"));
    assert(!ddx && savage_display_end()==-ENODEV);
    for(unsigned i=0;i<RESOURCE_COUNT;i++)assert(resources[i].handle<0 && !resources[i].mapped);
    savage_display_complete(false);ddx=NULL;
    /* The next lease starts clean. */
    q3front_lease(0x112,&next);assert(!abandoned);
    assert(!savage_display_end());savage_display_complete(true);
    panel_restore();
    puts("Runtime Savage DDX: unrecoverable native return abandons the head with -ENODEV for display recovery PASS");
}

/* fx-savagecob: the trial machine's firmware reports 15532032 bytes; CR36
 * CONFG_REG1 says 16 MiB (RamSavageMX code 3). Upstream PreInit sizes the
 * memory from CR36 and leaves DisableCOB off, so the 128 KiB COB sits at
 * 0xFE0000 (cobIndex 2) while the cursor and usable framebuffer keep their
 * firmware-total placement. The old glue requested DisableCOB. */
static void savagecob_cases(void)
{
    panel_platform();card_model.cr[0][0x36]=card_model.cr[1][0x36]=0x06;card_model.cr[0][0x38]=0x00;
    struct fb_device f=current_fb;
    assert(!savage_display_prepare(&f,0x112));klog_used=0;klog_text[0]=0;
    if(savage_display_begin(0x112)){printf("%s",klog_text);abort();}
    if(!strstr(klog_text,"[savage-ddx] step=cob mode=274 offset=00fe0000 entries=32768 index=2 installed=16777216 firmware=15532032 cr36=06")){
        printf("%s",klog_text);abort();}
    assert(card_model.mmio[0x48c14/4]==((0xfe0000u>>11)|(2u<<29)));
    assert((card_model.mmio[0x48c18/4]&0x0cu)==0x0cu);
    bool claimed=false,cursor=false;
    for(unsigned i=1;i<ledger_count;i++){
        if(ledger[i].owner && !strcmp(ledger[i].owner,"savage-ddx-cob")){
            assert(ledger[i].start==0xe8000000u+0xfe0000u && ledger[i].end==ledger[i].start+0x20000u && ledger[i].state==RS_ACTIVE);
            claimed=true;
        }
        /* The cursor page stays inside the firmware-reported memory. */
        if(ledger[i].owner && !strcmp(ledger[i].owner,"savage-ddx-cursor") && ledger[i].state==RS_ACTIVE){
            assert(ledger[i].end<=0xe8000000u+15532032u);cursor=true;
        }
    }
    assert(claimed && cursor);
    struct fb_device next;assert(!savage_display_publish(&next));
    current_fb=next;current_fb.handle=0;current_fb.generation=44;
    ledger[0].generation=44;ledger[0].end=ledger[0].start+next.size;
    assert(!savage_display_end());savage_display_complete(true);all_released();assert(!ddx && !strikes);
    /* A probe below the firmware total is not trusted: the firmware total
     * gives no 4 MiB-aligned COB end, so DisableCOB (upstream option). */
    panel_platform();card_model.cr[0][0x36]=card_model.cr[1][0x36]=0x00;f=current_fb;
    assert(!savage_display_prepare(&f,0x112));klog_used=0;klog_text[0]=0;
    if(savage_display_begin(0x112)){printf("%s",klog_text);abort();}
    assert(strstr(klog_text,"[savage-ddx] step=cob mode=274 offset=00000000 entries=0 index=0 installed=2097152 firmware=15532032 cr36=00"));
    assert(!(card_model.mmio[0x48c18/4]&4u));
    assert(!savage_display_end());savage_display_complete(true);all_released();
    panel_restore();
    puts("Runtime Savage DDX: fx-savagecob upstream COB over the CR36-probed 16 MiB on a 15532032-byte firmware total, DisableCOB only when none fits PASS");
}

/* fx-ddraw8b: 8-bpp Win32 present leases through the native DDX on the trial
 * machine's SuperSavage/IX (panel BIOS catalogue, mode 101h 640x480x8). */
static struct fb_device lease8_desktop;
static void lease8_publish(uint16_t id,struct fb_device *next)
{
    struct fb_device f=current_fb;lease8_desktop=f;
    int e=savage_display_lease_prepare(&f,id);
    if(e){printf("lease8 prepare=%d\n%s",e,klog_text);abort();}
    klog_used=0;klog_text[0]=0;
    e=savage_display_begin(id);
    if(e){printf("lease8 begin=%d\n%s",e,klog_text);abort();}
    e=savage_display_publish(next);
    if(e){printf("lease8 publish=%d\n%s",e,klog_text);abort();}
    current_fb=*next;current_fb.handle=0;current_fb.generation=44;
    ledger[0].generation=44;ledger[0].end=ledger[0].start+next->size;
}
static void lease8_return(void)
{
    klog_used=0;klog_text[0]=0;
    int e=savage_display_end();
    if(e){printf("lease8 end=%d\n%s",e,klog_text);abort();}
    savage_display_complete(true);all_released();assert(!ddx);
    current_fb=lease8_desktop; /* the display service commits the desktop again */
    ledger[0].generation=current_fb.generation;ledger[0].end=ledger[0].start+current_fb.size;
}
static void dac_expect(unsigned first,unsigned count,const uint8_t *bgr0,unsigned bits)
{
    for(unsigned i=0;i<count;i++)for(unsigned c=0;c<3;c++){
        unsigned v=bgr0[i*4+2-c],want=bits==8?v:(v*63u+127u)/255u,got=card_model.dac[(first+i)*3+c];
        if(got!=want){printf("DAC entry %u channel %u = %u, expected %u (%u-bit)\n",first+i,c,got,want,bits);abort();}
    }
}
/* fx-d3dsav round 2 (lead decision 4): the device gamma ramp of a published
 * 32 bpp lease goes into the CLUT that upstream enabled in the pixel path
 * (SR1B = 18h) through the upstream LoadPalette, registers claimed only for
 * the load; a 16 bpp lease (SR1B without bit 3) or no lease refuses without
 * touching the DAC; the next mode transaction loads the unit ramp again. */
static void lease_gamma_cases(void)
{
    uint8_t ramp[1024];
    for(unsigned i=0;i<256;i++){ramp[i*4]=(uint8_t)(i/2);ramp[i*4+1]=(uint8_t)i;ramp[i*4+2]=(uint8_t)(255-i);ramp[i*4+3]=0;}
    panel_platform();
    unsigned writes=card_model.dac_entry_writes;
    assert(savage_display_lease_gamma(ramp)==-EOPNOTSUPP && card_model.dac_entry_writes==writes); /* no lease */
    struct fb_device next;q3front_lease(0x112,&next);
    assert(next.bpp==32 && (card_model.sr[0x1b]&0x18)==0x18);
    all_released();writes=card_model.dac_entry_writes;unsigned before_ledger=ledger_count;
    int e=savage_display_lease_gamma(ramp);
    if(e){printf("lease gamma=%d\n%s",e,klog_text);abort();}
    dac_expect(0,256,ramp,8);
    assert(card_model.dac_entry_writes-writes==256*3); /* one SavageLoadPalette pass */
    all_released();assert(ledger_count>before_ledger);
    assert(!strstr(klog_text,"lease-gamma"));
    assert(savage_display_lease_gamma(NULL)==-EINVAL);
    assert(!savage_display_end());savage_display_complete(true);all_released();assert(!strikes && !strikes8);
    /* A 16 bpp lease: SR1B = 10h upstream, the CLUT is bypassed. */
    q3front_lease(0x111,&next);writes=card_model.dac_entry_writes;
    assert(next.bpp==16 && savage_display_lease_gamma(ramp)==-EOPNOTSUPP && card_model.dac_entry_writes==writes);
    assert(!savage_display_end());savage_display_complete(true);all_released();assert(!strikes && !strikes8);
    /* The next 32 bpp lease starts from the unit TrueColor ramp. */
    q3front_lease(0x112,&next);
    for(unsigned i=0;i<256;i++)for(unsigned c=0;c<3;c++)assert(card_model.dac[i*3+c]==i);
    assert(!savage_display_end());savage_display_complete(true);all_released();
    panel_restore();
    puts("Runtime Savage DDX: fx-d3dsav 32 bpp lease device gamma through SavageLoadPalette into the SR1B=18h CLUT, "
         "16 bpp and no lease refused, unit ramp at the next lease PASS");
}
static void lease8_cases(void)
{
    uint8_t colors[64*4];
    for(unsigned i=0;i<64;i++){colors[i*4]=(uint8_t)(i*4);colors[i*4+1]=(uint8_t)(255-i);colors[i*4+2]=(uint8_t)(i*3+7);colors[i*4+3]=0;}
    for(unsigned bits=6;bits<=8;bits+=2){
        /* 1. The lease: own prepare, ScreenInit in BIOS mode 101h, the system
         * palette at the DAC precision, read back, the RGB332 index layout
         * fbdev commits, and SetEntries loads while the lease is published. */
        panel_platform();
        /* Upstream SavageSetVESAMode selects the 8-bit CLUT (SR1B = 10h)
         * after the BIOS call; the 6-bit case models a DAC without it. */
        card_model.dac_six_only=bits==6;
        struct fb_device f=current_fb;assert(savage_display_supported(&f,0x101));
        struct fb_device next;lease8_publish(0x101,&next);
        char want[160];
        snprintf(want,sizeof(want),"[savage-ddx] step=colormap mode=257 bpp=8 kind=system-palette error=0 dac_bits=%u",bits);
        if(!strstr(klog_text,want)){printf("missing %s\n%s",want,klog_text);abort();}
        assert(lease8 && lease8_bits==bits);
        assert(next.bpp==8 && next.width==640 && next.height==480 && next.pitch==640);
        assert(next.red_size==3 && next.red_pos==5 && next.green_size==3 && next.green_pos==2 && next.blue_size==2 && !next.blue_pos);
        uint8_t system[1024];ciuki_indexed_palette(system);
        for(unsigned i=0;i<1024;i++)if((i&3)!=3)system[i]=dac_scale(system[i],6,8);
        dac_expect(0,256,system,bits);
        all_released(); /* published: no register or framebuffer claim retained */
        unsigned writes=card_model.dac_entry_writes;unsigned before_ledger=ledger_count;
        klog_used=0;klog_text[0]=0;
        int e=savage_display_lease_palette(0x40,64,colors);
        if(e){printf("lease palette=%d\n%s",e,klog_text);abort();}
        dac_expect(0x40,64,colors,bits);
        assert(card_model.dac_entry_writes-writes==64*3); /* one upstream LoadPalette pass */
        all_released();assert(ledger_count>before_ledger);
        assert(!strstr(klog_text,"lease-palette"));
        /* fx-wormsflick: the lease CRTC's retrace (upstream VerticalRetraceWait
         * against the model's toggling 3DAh bit 3): registers claimed and
         * released, no DAC write, no record. */
        writes=card_model.dac_entry_writes;before_ledger=ledger_count;
        assert(!savage_display_lease_vblank());
        assert(card_model.dac_entry_writes==writes && ledger_count>before_ledger && !strstr(klog_text,"lease-vblank"));
        all_released();assert(savage_ddx_state(ddx)!=SAVAGE_DDX_FAULT);
        /* fx-wormsflick round 2 (review finding 3): no retrace observed is
         * no success. A stopped CRTC (CR17 bit 7 clear: upstream's macro
         * does not wait) answers -ENODEV, a 3DAh bit 3 stuck in or out of
         * retrace (upstream's loops run out) -ETIMEDOUT; upstream's
         * savage_ddx_wait_vblank answered 0 for all three. No DAC write, no
         * strike, no fault, registers released, one record each. */
        {
            unsigned g=iga(&card_model);uint8_t cr17=card_model.cr[g][0x17];
            card_model.cr[g][0x17]=(uint8_t)(cr17&~0x80u);klog_used=0;klog_text[0]=0;
            assert(savage_display_lease_vblank()==-ENODEV && strstr(klog_text,"step=lease-vblank mode=257 error=-19 outcome=crtc-off"));
            all_released();card_model.cr[g][0x17]=cr17;
            static const unsigned stuck[]={0,8};
            for(unsigned k=0;k<2;k++){
                card_model.frozen_status=true;card_model.status=stuck[k];klog_used=0;klog_text[0]=0;
                assert(savage_display_lease_vblank()==-ETIMEDOUT && strstr(klog_text,"outcome=timeout"));
                all_released();card_model.frozen_status=false;
            }
            assert(card_model.dac_entry_writes==writes && savage_ddx_state(ddx)!=SAVAGE_DDX_FAULT && !strikes && !strikes8);
            assert(!savage_display_lease_vblank()); /* the CRTC runs again: observed */
            all_released();
        }
        lease8_return();assert(!strikes && !strikes8);
        printf("Runtime Savage DDX: fx-ddraw8b 8-bpp native lease 101h (%u-bit DAC): system palette scaled and read back, "
               "RGB332 index layout published, SetEntries through SavageLoadPalette during the lease, registers released PASS\n",bits);
    }
    /* 2. Qualification failure (the DAC does not read back): begin fails
     * before publish, the desktop is restored, only the 8-bpp path is
     * disabled; the next 8-bpp lease is refused cleanly (video BIOS), the
     * 16/32-bpp native leases keep working. */
    panel_platform();card_model.dac_read_broken=true;
    {
        struct fb_device f=current_fb;
        assert(!savage_display_lease_prepare(&f,0x101));klog_used=0;klog_text[0]=0;
        int e=savage_display_begin(0x101);
        if(e!=-EIO || !strstr(klog_text,"[savage-ddx] step=palette-verify mode=257 entry=1 bits=8 error=-5") ||
            !strstr(klog_text,"[savage-ddx] step=lease8-disabled where=begin mode=257 error=-5 path=firmware-vbe")){
            printf("verify begin=%d\n%s",e,klog_text);abort();}
        assert(!savage_display_end());savage_display_complete(true);all_released();
        assert(strikes8==1 && !strikes);
        assert(savage_display_lease_prepare(&f,0x101)==-EOPNOTSUPP);
        assert(savage_display_supported(&f,0x111) && savage_display_supported(&f,0x112));
        card_model.dac_read_broken=false;
        /* Same session (strikes8 kept): a 32-bpp native lease. */
        assert(!savage_display_prepare(&f,0x112));
        if(savage_display_begin(0x112)){printf("%s",klog_text);abort();}
        struct fb_device next;assert(!savage_display_publish(&next) && next.bpp==32);
        current_fb=next;current_fb.handle=0;current_fb.generation=44;
        ledger[0].generation=44;ledger[0].end=ledger[0].start+next.size;
        assert(!savage_display_end());savage_display_complete(true);all_released();assert(!strikes && strikes8==1);
    }
    puts("Runtime Savage DDX: fx-ddraw8b failed 8-bpp DAC qualification disables only the 8-bpp lease path, 16/32-bpp leases unaffected PASS");
    /* 3. A DAC load that fails during the lease (register claim refused):
     * the lease keeps the screen, the failure disables only later 8-bpp
     * native leases; no device fault, no 16/32-bpp strike. */
    panel_platform();
    {
        struct fb_device next;lease8_publish(0x101,&next);
        fail_claim=ledger_count;klog_used=0;klog_text[0]=0;
        int e=savage_display_lease_palette(0,16,colors);fail_claim=UINT32_MAX;
        assert(e<0 && strstr(klog_text,"[savage-ddx] step=lease-palette mode=257 first=0 count=16 error=-16"));
        assert(strstr(klog_text,"[savage-ddx] step=lease8-disabled where=lease-palette"));
        all_released();assert(savage_ddx_state(ddx)!=SAVAGE_DDX_FAULT);
        lease8_return();assert(strikes8==1 && !strikes);
        struct fb_device f=current_fb;assert(savage_display_lease_prepare(&f,0x101)==-EOPNOTSUPP);
    }
    /* 3b. fx-wormsflick: a retrace wait that fails (register claim refused)
     * is recorded and never strikes the 8-bpp path: the DAC load and the
     * frame still go (only not at the retrace). */
    panel_platform();
    {
        struct fb_device next;lease8_publish(0x101,&next);
        fail_claim=ledger_count;klog_used=0;klog_text[0]=0;
        int e=savage_display_lease_vblank();fail_claim=UINT32_MAX;
        assert(e<0 && strstr(klog_text,"[savage-ddx] step=lease-vblank mode=257 error="));
        assert(!strstr(klog_text,"lease8-disabled"));
        all_released();assert(savage_ddx_state(ddx)!=SAVAGE_DDX_FAULT && !strikes8 && !strikes);
        assert(!savage_display_lease_palette(0,16,colors)); /* the load still goes */
        all_released();
        lease8_return();assert(!strikes8 && !strikes);
    }
    /* 4. A failed return of an 8-bpp lease (complete(false)) is charged to
     * the 8-bpp path; the same failure after a 16-bpp lease still counts. */
    panel_platform();
    {
        struct fb_device next;lease8_publish(0x101,&next);
        assert(!savage_display_end());savage_display_complete(false);all_released();
        assert(strikes8==1 && !strikes);
        current_fb=lease8_desktop;ledger[0].generation=current_fb.generation;ledger[0].end=ledger[0].start+current_fb.size;
        struct fb_device f=current_fb;assert(!savage_display_prepare(&f,0x111));assert(!savage_display_begin(0x111));
        assert(!lease8);assert(!savage_display_end());savage_display_complete(false);assert(strikes==1);
    }
    /* 5. Outside a published 8-bpp lease the DAC hook refuses without
     * touching the hardware (a 16-bpp lease, or no lease at all). */
    panel_platform();
    {
        unsigned writes=card_model.dac_entry_writes;
        assert(savage_display_lease_palette(0,1,colors)==-EBUSY);
        assert(savage_display_lease_vblank()==-EBUSY); /* fx-wormsflick */
        struct fb_device next;q3front_lease(0x111,&next);writes=card_model.dac_entry_writes;
        assert(savage_display_lease_palette(0,1,colors)==-EBUSY && card_model.dac_entry_writes==writes);
        unsigned claims=ledger_count;
        assert(savage_display_lease_vblank()==-EBUSY && ledger_count==claims); /* no claim outside an 8-bpp lease */
        assert(savage_display_lease_palette(255,2,colors)==-EINVAL);
        assert(!savage_display_end());savage_display_complete(true);all_released();assert(!strikes && !strikes8);
        struct fb_device f=current_fb;assert(savage_display_lease_prepare(&f,0x111)==-EOPNOTSUPP); /* not 8 bpp */
    }
    panel_restore();
    puts("Runtime Savage DDX: fx-ddraw8b in-lease DAC failure and failed 8-bpp return charge only the 8-bpp path; DAC hook refuses outside an 8-bpp lease PASS");
    puts("Runtime Savage DDX: fx-wormsflick 8-bpp lease retrace wait (VerticalRetraceWait) claims and releases the registers only, refuses outside an 8-bpp lease, a failed wait never strikes the 8-bpp path PASS");
    puts("Runtime Savage DDX: fx-wormsflick round 2 lease retrace wait answers 0 only for an observed retrace: CRTC off -ENODEV, stuck 3DAh -ETIMEDOUT, no fault, no strike PASS");
}

/* fx-hlshell: the display3d.cfg panel= switch the platform reads. */
static unsigned panel_policy=SYSTEM_PANEL_EXPAND;
unsigned system_panel_setting(void){return panel_policy;}
/* fx-hlshell round 2 (H5): core/display.c's resume count. */
static uint32_t test_resumes;
uint32_t display_power_resumes(void){return test_resumes;}
static void panel_set(uint8_t sr54,uint8_t sr55,uint8_t sr56,uint8_t sr57)
{card_model.sr[0x54]=sr54;card_model.sr[0x55]=sr55;card_model.sr[0x56]=sr56;card_model.sr[0x57]=sr57;}
static bool panel_is(uint8_t sr54,uint8_t sr55,uint8_t sr56,uint8_t sr57)
{return card_model.sr[0x54]==sr54 && card_model.sr[0x55]==sr55 && card_model.sr[0x56]==sr56 && card_model.sr[0x57]==sr57;}
/* One lease of the trial machine's panel model: begin (the BIOS calls it
 * cost), publish, then the return to the desktop's mode (the calls of that). */
static unsigned hl_lease(uint16_t id,unsigned *end_calls,bool check_panel_before_end,
                         uint8_t sr54,uint8_t sr55,uint8_t sr56,uint8_t sr57)
{
    /* Between leases every claim is released: start the ledger again (the
     * model's 64 entries) without touching the platform's boot state. */
    all_released();ledger_count=1;
    for(unsigned i=0;i<RESOURCE_COUNT;i++)resources[i]=(struct xddx_resource){.handle=-1};
    struct fb_device f=current_fb;
    assert(!savage_display_prepare(&f,id));
    unsigned before=bios_calls;
    int e=savage_display_begin(id);
    if(e){printf("hlshell lease %#x begin=%d\n%s",id,e,klog_text);abort();}
    unsigned calls=bios_calls-before;
    if(check_panel_before_end && !panel_is(sr54,sr55,sr56,sr57)){
        printf("hlshell lease %#x panel sr54..57=%02x %02x %02x %02x, expected %02x %02x %02x %02x\n%s",id,
            card_model.sr[0x54],card_model.sr[0x55],card_model.sr[0x56],card_model.sr[0x57],sr54,sr55,sr56,sr57,klog_text);
        abort();
    }
    struct fb_device next;assert(!savage_display_publish(&next));
    struct fb_device desktop_fb=current_fb;
    current_fb=next;current_fb.handle=0;current_fb.generation=44;ledger[0].generation=44;ledger[0].end=ledger[0].start+next.size;
    before=bios_calls;
    assert(!savage_display_end());savage_display_complete(true);all_released();assert(!ddx && !strikes);
    if(end_calls)*end_calls=bios_calls-before;
    current_fb=desktop_fb;ledger[0].generation=desktop_fb.generation;ledger[0].end=ledger[0].start+desktop_fb.size;
    return calls;
}
static void hlshell_round2_cases(void);
static void hlshell_cases(void)
{
    /* 1. The pure register computation (panel_fit.h, S3 RE046-B SR54-SR57). */
    {
        struct savage_panel_regs in={0x10,0,0x10,0},out;
        assert(savage_panel_fit(1024,768,640,480,false,&in,&out) && out.sr54==0x1c && out.sr55==0x04 &&
               out.sr56==0x1c && out.sr57==0x10);
        assert(savage_panel_fit(1024,768,800,600,false,&in,&out) && out.sr55==0x08 && out.sr57==0x20);
        assert(savage_panel_fit(1024,768,320,200,false,&in,&out) && out.sr55==0x04 && out.sr57==0x08);
        assert(savage_panel_fit(1024,768,640,400,false,&in,&out) && out.sr57==0x08);
        assert(savage_panel_fit(1024,768,512,384,false,&in,&out) && out.sr54==0x1c && !out.sr55 && out.sr56==0x1c && !out.sr57);
        assert(savage_panel_fit(1400,1050,1024,768,false,&in,&out) && out.sr55==0x10 && out.sr57==0x40);
        assert(savage_panel_fit(1024,768,1024,600,false,&in,&out) && out.sr54==0x10 && out.sr56==0x1c && out.sr57==0x20);
        assert(!savage_panel_fit(1024,768,1024,768,false,&in,&out) && !memcmp(&in,&out,sizeof(in)));  /* native: untouched */
        assert(!savage_panel_fit(1024,768,1280,1024,false,&in,&out));                                 /* larger: untouched */
        assert(!savage_panel_fit(1024,768,640,480,true,&in,&out) && !memcmp(&in,&out,sizeof(in)));   /* center: firmware's */
        assert(!savage_panel_fit(0,0,640,480,false,&in,&out));                                        /* no panel */
        struct savage_panel_regs bios={0x1f,0x1f,0x1f,0x7f};                                          /* the T23 BIOS, mode 0Dh */
        assert(!savage_panel_fit(1024,768,640,480,false,&bios,&out));                                 /* already expanded */
    }
    puts("Runtime Savage DDX: fx-hlshell panel expansion values (GRAPH EXP 11b + HCE/VCE, 640C/800C/1024C, 200G-768G) PASS");

    /* 2. The SuperSavage at 640x480 on its 1024x768 panel: the firmware's
     * centred mode (SR54/56 GRAPH EXP off; the model's BIOS programs it at
     * every 4F02h, as the T23's does) becomes the expanded one after the
     * mode set; upstream LeaveVT gives the desktop's values back (round 2:
     * nothing of ours is written after it). */
    panel_platform();panel_policy=SYSTEM_PANEL_EXPAND;panel_set(0x10,0x00,0x10,0x00);
    klog_used=0;klog_text[0]=0;
    hl_lease(0x111,NULL,true,0x1c,0x04,0x1c,0x10);
    assert(strstr(klog_text,"[savage-ddx] step=panel-fit mode=273 size=640x480 panel=1024x768 policy=expand written=1 kept=1 sr54=10->1c sr55=04->04 sr56=10->1c sr57=10->10"));
    assert(!strstr(klog_text,"step=panel-restore"));
    assert(panel_is(0x10,0x00,0x10,0x00));
    klog_used=0;klog_text[0]=0;
    hl_lease(0x114,NULL,true,0x1c,0x08,0x1c,0x20);                         /* 800x600x16 */
    assert(panel_is(0x10,0x00,0x10,0x00));
    klog_used=0;klog_text[0]=0;
    hl_lease(0x117,NULL,true,0x10,0x10,0x10,0x40);                         /* 1024x768x16: native, the BIOS's values */
    assert(strstr(klog_text,"policy=expand written=0") && !strstr(klog_text,"step=panel-restore"));
    /* panel=center: the firmware's 1:1 centring stays (the earlier behaviour). */
    panel_policy=SYSTEM_PANEL_CENTER;klog_used=0;klog_text[0]=0;
    hl_lease(0x111,NULL,true,0x10,0x04,0x10,0x10);
    assert(strstr(klog_text,"policy=center written=0") && !strstr(klog_text,"step=panel-restore"));
    panel_policy=SYSTEM_PANEL_EXPAND;
    /* A mode change inside the lease (SwitchMode) expands the new size too
     * and LeaveVT still restores the values from before the lease. */
    {
        panel_set(0x10,0x00,0x10,0x00);struct fb_device f=current_fb;
        assert(!savage_display_prepare(&f,0x117) && !savage_display_begin(0x117) && panel_is(0x10,0x10,0x10,0x40));
        assert(!savage_display_set_mode(0x111) && panel_is(0x1c,0x04,0x1c,0x10));
        assert(!savage_display_set_mode(0x114) && panel_is(0x1c,0x08,0x1c,0x20));
        assert(!savage_display_end());savage_display_complete(true);all_released();
        assert(panel_is(0x10,0x00,0x10,0x00));
    }
    panel_restore();
    puts("Runtime Savage DDX: fx-hlshell SuperSavage 640x480/800x600 expanded on the 1024x768 panel, native and panel=center untouched, desktop values restored at LeaveVT PASS");

    /* 3. Half-Life's game-to-menu switch (T23 boot 141): the game's lease
     * (1024x768x16) returns to the desktop, then the launcher's 640x480x16
     * lease; menu-to-game the reverse. The first lease of the boot asks the
     * BIOS for its catalogue as upstream PreInit does; every later lease of
     * the same depth reuses it (upstream SwitchMode/EnterVT), so a lease
     * costs only its mode-set calls. */
    panel_platform();panel_set(0x10,0x00,0x10,0x00);
    klog_used=0;klog_text[0]=0;
    unsigned end_first=0,end_later=0;
    unsigned first=hl_lease(0x117,&end_first,false,0,0,0,0);              /* the game, first lease of the boot */
    assert(strstr(klog_text,"[savage-ddx] step=cost op=begin mode=279 error=0") && strstr(klog_text,"catalogue=enumerated"));
    assert(strstr(klog_text,"[savage-ddx] step=cost op=end mode=279 error=0"));
    klog_used=0;klog_text[0]=0;
    unsigned menu=hl_lease(0x111,&end_later,true,0x1c,0x04,0x1c,0x10);   /* the launcher's menu */
    assert(strstr(klog_text,"catalogue=reused") && !strstr(klog_text,"catalogue=enumerated"));
    klog_used=0;klog_text[0]=0;
    unsigned game=hl_lease(0x117,NULL,false,0,0,0,0);                      /* back to the game */
    assert(strstr(klog_text,"catalogue=reused"));
    printf("fx-hlshell BIOS calls per lease: first=%u (end %u) menu=%u (end %u) game=%u\n",first,end_first,menu,end_later,game);
    /* fx-panelfix: the menu's return (640x480 on the 1024x768 panel) sets
     * the desktop mode through the BIOS once before LeaveVT; the game's
     * (1024x768, the desktop's size) makes no call. */
    assert(first>=30 && menu<=8 && game<=8 && menu*4<first && end_later==end_first+1);
    /* Another depth is enumerated once, then reused as well. */
    klog_used=0;klog_text[0]=0;unsigned depth32=hl_lease(0x112,NULL,false,0,0,0,0);
    assert(strstr(klog_text,"catalogue=enumerated") && depth32>=30);
    klog_used=0;klog_text[0]=0;assert(hl_lease(0x112,NULL,false,0,0,0,0)<=8 && strstr(klog_text,"catalogue=reused"));
    /* A failed transaction asks the firmware again next time. */
    {
        struct fb_device f=current_fb;assert(!savage_display_prepare(&f,0x111));
        fail_bios=bios_calls+1;assert(savage_display_begin(0x111)<0);fail_bios=UINT32_MAX;
        assert(!savage_display_end());all_released();assert(!catalogue_cache->valid);
        strikes=0; /* the injected fault was a device fault (a strike); this case is about the catalogue */
        klog_used=0;klog_text[0]=0;assert(hl_lease(0x111,NULL,false,0,0,0,0)>=30 && strstr(klog_text,"catalogue=enumerated"));
    }
    /* A resume asks the firmware again. */
    {
        struct fb_device f=current_fb;assert(catalogue_cache->valid);
        assert(!savage_display_power(&f,false));assert(!savage_display_power(&f,true));all_released();
        assert(!catalogue_cache->valid);
    }
    panel_restore();
    puts("Runtime Savage DDX: fx-hlshell game-to-menu lease pair reuses the boot's BIOS catalogue (upstream PreInit once), per-depth, dropped after a failure and a resume PASS");
    hlshell_round2_cases();
}

/* fx-hlshell round 2: the independent review of 9544b016e
 * (build/lead-scratch/hlq3-rev, hlq3-review.md H1-H5). Each case fails on
 * 9544b016e. */
static bool panel_log_has(const char *needle){return strstr(klog_text,needle)!=NULL;}
static void hlshell_round2_cases(void)
{
    /* H1. The desktop's SR54-SR57 come back after a lease when the BIOS
     * programs them on every 4F02h. The review's probe: desktop 10 10 10 40
     * (1024x768 class bits, as the BIOS left mode 118h) became 10 04 10 10
     * (the 640x480 lease's BIOS values) because round 1 wrote back what it
     * read after the lease's mode set, over upstream LeaveVT's restore. */
    panel_platform();panel_policy=SYSTEM_PANEL_EXPAND;panel_set(0x10,0x10,0x10,0x40);
    klog_used=0;klog_text[0]=0;
    hl_lease(0x111,NULL,true,0x1c,0x04,0x1c,0x10);
    if(!panel_is(0x10,0x10,0x10,0x40)){
        printf("H1: desktop sr54..57=%02x %02x %02x %02x after the lease, expected 10 10 10 40\n%s",
            card_model.sr[0x54],card_model.sr[0x55],card_model.sr[0x56],card_model.sr[0x57],klog_text);abort();}
    assert(!panel_log_has("step=panel-restore"));
    /* An 800x600 desktop on the same panel (the second scenario of the
     * review): its values survive a 640x480 lease and a 1024x768 one. */
    panel_set(0x10,0x08,0x10,0x20);
    hl_lease(0x111,NULL,true,0x1c,0x04,0x1c,0x10);assert(panel_is(0x10,0x08,0x10,0x20));
    hl_lease(0x117,NULL,true,0x10,0x10,0x10,0x40);assert(panel_is(0x10,0x08,0x10,0x20));
    /* The firmware recovery (LeaveVT faults, the BIOS sets the desktop mode
     * again): the ScreenInit snapshot, never the lease mode's values. */
    {
        panel_set(0x12,0x01,0x12,0x02);struct fb_device f=current_fb,next;
        all_released();ledger_count=1;for(unsigned i=0;i<RESOURCE_COUNT;i++)resources[i]=(struct xddx_resource){.handle=-1};
        assert(!savage_display_prepare(&f,0x112));klog_used=0;klog_text[0]=0;
        if(savage_display_begin(0x112)){printf("%s",klog_text);abort();}
        assert(panel_is(0x1c,0x04,0x1c,0x10));
        assert(!savage_display_publish(&next));
        struct fb_device desktop_fb=current_fb;
        current_fb=next;current_fb.handle=0;current_fb.generation=44;ledger[0].generation=44;ledger[0].end=ledger[0].start+next.size;
        card_model.cr[0][0x66]|=1;card_model.cr[1][0x66]|=1;card_model.mmio[0x48c60/4]=0x07e00000;
        delay_calls=0;fail_delay_at=1;
        int e=savage_display_end();fail_delay_at=UINT32_MAX;
        if(e || !panel_log_has("step=firmware-restore mode=280 ax=004f")){printf("end=%d\n%s",e,klog_text);abort();}
        if(!panel_is(0x12,0x01,0x12,0x02) || !panel_log_has("step=panel-restore mode=274 source=screen-init sr54=12 sr55=01 sr56=12 sr57=02")){
            printf("H1 firmware path: sr54..57=%02x %02x %02x %02x, expected the ScreenInit snapshot 12 01 12 02\n%s",
                card_model.sr[0x54],card_model.sr[0x55],card_model.sr[0x56],card_model.sr[0x57],klog_text);abort();}
        savage_display_complete(true);all_released();assert(!ddx && !panel_written);
        current_fb=desktop_fb;ledger[0].generation=desktop_fb.generation;ledger[0].end=ledger[0].start+desktop_fb.size;
    }
    panel_restore();
    puts("Runtime Savage DDX: fx-hlshell round 2 H1 desktop SR54-SR57 restored by upstream LeaveVT alone (BIOS that programs them per 4F02h: 1024x768 and 800x600 desktops), firmware recovery writes the ScreenInit snapshot PASS");

    /* H2. An SXGA+ panel: SavageGetPanelInfo reads 1408 (SR61=AFh, SR66
     * bit 1 clear: (175+1)*8) by 1050 (SR69=19h, SR6E=40h); upstream's
     * savage_streams.c 492 fix-up makes it 1400. A 640x480 lease expands
     * against 1400x1050, and the panel's own 1400x1050 mode is native. */
    {
        panel_platform();panel_policy=SYSTEM_PANEL_EXPAND;
        panel_sxga=true;card_model.sr[0x61]=0xaf;card_model.sr[0x66]&=(uint8_t)~2u;card_model.sr[0x69]=0x19;card_model.sr[0x6e]=0x40;
        g_boot.display.modes[g_boot.display.mode_count++]=(struct ciuki_boot_display_mode){0x1a0,1400,1050,16,2800,1,0};
        klog_used=0;klog_text[0]=0;
        hl_lease(0x111,NULL,true,0x1c,0x04,0x1c,0x10);
        if(!panel_log_has("size=640x480 panel=1400x1050 policy=expand written=1")){printf("H2 640x480:\n%s",klog_text);abort();}
        panel_set(0x10,0x00,0x10,0x00);klog_used=0;klog_text[0]=0;
        hl_lease(0x1a0,NULL,false,0,0,0,0);
        if(!panel_log_has("size=1400x1050 panel=1400x1050 policy=expand written=0")){printf("H2 1400x1050:\n%s",klog_text);abort();}
        assert(!panel_written);
        panel_restore();
    }
    puts("Runtime Savage DDX: fx-hlshell round 2 H2 SXGA+ panel read as 1408 is 1400 (upstream savage_streams.c fix-up): native 1400x1050 untouched, 640x480 expanded PASS");

    /* H3. The power and DPMS transactions this file opens on the desktop
     * mode never write expansion, and none of their state reaches the next
     * lease. An 800x600x32 desktop (smaller than the panel): the BIOS's
     * centred values stay through suspend, resume and DPMS. */
    {
        panel_platform();panel_policy=SYSTEM_PANEL_EXPAND;
        current_fb.mode_id=0x115;current_fb.width=800;current_fb.height=600;current_fb.pitch=3200;current_fb.size=3200*600;
        ledger[0].end=ledger[0].start+current_fb.size;
        panel_set(0x10,0x08,0x10,0x20);   /* as the BIOS left the 800x600 desktop */
        struct fb_device f=current_fb;klog_used=0;klog_text[0]=0;
        assert(!savage_display_power(&f,false));assert(away && power_saved);
        if(panel_log_has("written=1") || !panel_is(0x10,0x08,0x10,0x20)){
            printf("H3 suspend: sr54..57=%02x %02x %02x %02x\n%s",card_model.sr[0x54],card_model.sr[0x55],card_model.sr[0x56],card_model.sr[0x57],klog_text);abort();}
        assert(!savage_display_power(&f,true));all_released();
        if(panel_written || panel_log_has("written=1")){printf("H3 resume: panel_written=%u\n%s",(unsigned)panel_written,klog_text);abort();}
        klog_used=0;klog_text[0]=0;
        assert(!savage_display_dpms(&f,3));assert(ddx);
        assert(!panel_log_has("written=1") && panel_is(0x10,0x08,0x10,0x20));
        assert(!savage_display_dpms(&f,0));all_released();assert(!panel_written);
        current_fb=initial();current_fb.phys=0xe8000000;current_fb.mode_id=0x118;
        ledger[0].end=ledger[0].start+current_fb.size;
        panel_restore();
    }
    puts("Runtime Savage DDX: fx-hlshell round 2 H3 suspend/resume and DPMS transactions on an 800x600 desktop write no expansion and leave no lease state PASS");

    /* H4. A resume (EnterVT: SavageModeInit and the BIOS 4F02h, which writes
     * its centred values) inside a lease transaction gets the expansion
     * again. No caller reaches it today (begin refuses while leased); the
     * transaction is driven to the state the power path requires. */
    {
        panel_platform();panel_policy=SYSTEM_PANEL_EXPAND;struct fb_device f=current_fb;
        assert(!savage_display_prepare(&f,0x111) && !savage_display_begin(0x111));
        assert(panel_is(0x1c,0x04,0x1c,0x10));
        assert(!savage_ddx_leave_vt(ddx));away=true;power_saved=true;
        assert(!savage_display_power(&f,true));all_released();
        if(!panel_is(0x1c,0x04,0x1c,0x10)){
            printf("H4: sr54..57=%02x %02x %02x %02x after EnterVT in a lease\n%s",card_model.sr[0x54],card_model.sr[0x55],
                card_model.sr[0x56],card_model.sr[0x57],klog_text);abort();}
        assert(!ddx && !panel_written);
        panel_restore();
    }
    puts("Runtime Savage DDX: fx-hlshell round 2 H4 EnterVT inside a lease re-applies the expansion after the BIOS mode set PASS");

    /* H5. The boot's BIOS list is forgotten on another active output (CR6B:
     * Fn+F7 to the CRT, a TV) and after any resume of the display (the
     * resume count of core/display.c, whichever path ran it); a refused or
     * empty 4F00h answer is never kept. */
    {
        panel_platform();panel_policy=SYSTEM_PANEL_EXPAND;
        klog_used=0;klog_text[0]=0;assert(hl_lease(0x111,NULL,false,0,0,0,0)>=30 && panel_log_has("catalogue=enumerated"));
        klog_used=0;klog_text[0]=0;assert(hl_lease(0x111,NULL,false,0,0,0,0)<=8 && panel_log_has("catalogue=reused"));
        card_model.cr[0][0x6b]=0x07;  /* the TV joins the outputs */
        klog_used=0;klog_text[0]=0;unsigned calls=hl_lease(0x111,NULL,false,0,0,0,0);
        if(calls<30 || !panel_log_has("step=catalogue-forget mode=273 reason=output output=03->07") || !panel_log_has("catalogue=enumerated")){
            printf("H5 output: calls=%u\n%s",calls,klog_text);abort();}
        klog_used=0;klog_text[0]=0;assert(hl_lease(0x111,NULL,false,0,0,0,0)<=8 && panel_log_has("catalogue=reused"));
        test_resumes++;   /* a resume the Savage power hook did not see (KMS, firmware or retained path) */
        klog_used=0;klog_text[0]=0;calls=hl_lease(0x111,NULL,false,0,0,0,0);
        if(calls<30 || !panel_log_has("reason=resume") || !panel_log_has("catalogue=enumerated")){printf("H5 resume: calls=%u\n%s",calls,klog_text);abort();}
        /* A refused 4F00h: this lease runs without BIOS modes (the register
         * path, as before the cache) and the next one asks again. */
        catalogue_forget();panel_vbe_refuse=1;
        klog_used=0;klog_text[0]=0;(void)hl_lease(0x111,NULL,false,0,0,0,0);
        if(catalogue_cache->valid || !panel_log_has("catalogue=none")){printf("H5 refused: valid=%u\n%s",(unsigned)catalogue_cache->valid,klog_text);abort();}
        klog_used=0;klog_text[0]=0;calls=hl_lease(0x111,NULL,false,0,0,0,0);
        if(calls<30 || !panel_log_has("catalogue=enumerated") || !catalogue_cache->valid){printf("H5 after refusal: calls=%u\n%s",calls,klog_text);abort();}
        card_model.cr[0][0x6b]=3;
        panel_restore();
    }
    puts("Runtime Savage DDX: fx-hlshell round 2 H5 BIOS list forgotten on an output change (CR6B) and on any display resume, a refused 4F00h never cached PASS");
}

/* fx-panelfix (T23 boot 143, upd13o): after Half-Life's 640x480x16 menu
 * lease (mode 111h, BIOS catalogue enumerated, step=panel-fit written=0
 * sr54..57=1f/1f/1f/7f) the native return to the 1024x768x32 desktop (mode
 * 118h, LeaveVT, bios_calls=0) left the panel garbled. The model's BIOS
 * programs the whole flat-panel block per mode (panel_bios_block_set); the
 * desktop is the boot loader's BIOS 4F02h of 118h. Every return from a
 * lease smaller than the desktop must leave the block as the desktop's mode
 * set did. Fails on 924fbebf5 (the block keeps the 640x480 values). */
static uint8_t fp_desktop[0x70-0x54],fp_desktop30,fp_desktop31;
static void fp_boot_desktop(void)
{
    struct xddx_regs r={.num=0x10,.ax=0x4f02,.bx=0xc118};
    assert(!panel_firmware(&r,NULL,0) && r.ax==0x4f);
    memcpy(fp_desktop,&card_model.sr[0x54],sizeof(fp_desktop));
    fp_desktop30=card_model.sr[0x30];fp_desktop31=card_model.sr[0x31];
}
static bool fp_is_desktop(void)
{
    return !memcmp(fp_desktop,&card_model.sr[0x54],sizeof(fp_desktop)) &&
           card_model.sr[0x30]==fp_desktop30 && card_model.sr[0x31]==fp_desktop31;
}
static void fp_dump(const char *what)
{
    printf("%s: sr54..6f=",what);
    for(unsigned i=0;i<sizeof(fp_desktop);i++)printf("%02x",card_model.sr[0x54+i]);
    printf(" desktop=");for(unsigned i=0;i<sizeof(fp_desktop);i++)printf("%02x",fp_desktop[i]);
    printf("\n%s",klog_text);
}
/* The lease of hl_lease, with the block checked while the lease's mode is
 * shown and after the return. set_id: a SwitchMode inside the lease first
 * (0: none). */
static void fp_lease(uint16_t id,uint16_t set_id,unsigned w,unsigned h,const char *what)
{
    all_released();ledger_count=1;
    for(unsigned i=0;i<RESOURCE_COUNT;i++)resources[i]=(struct xddx_resource){.handle=-1};
    struct fb_device f=current_fb;klog_used=0;klog_text[0]=0;
    assert(!savage_display_prepare(&f,id));
    if(savage_display_begin(id)){printf("%s begin\n%s",what,klog_text);abort();}
    if(set_id && savage_display_set_mode(set_id)){printf("%s set %#x\n%s",what,set_id,klog_text);abort();}
    /* The lease's mode is shown with its own panel state (expanded by the
     * BIOS on the T23). */
    if(card_model.sr[0x62]!=(uint8_t)(w/8-1) || card_model.sr[0x6a]!=(uint8_t)(h-1)){fp_dump(what);abort();}
    struct fb_device next;assert(!savage_display_publish(&next));
    struct fb_device desktop_fb=current_fb;
    current_fb=next;current_fb.handle=0;current_fb.generation=44;ledger[0].generation=44;ledger[0].end=ledger[0].start+next.size;
    int e=savage_display_end();
    if(e){printf("%s end=%d\n",what,e);fp_dump(what);abort();}
    savage_display_complete(true);all_released();assert(!ddx && !strikes);
    current_fb=desktop_fb;ledger[0].generation=desktop_fb.generation;ledger[0].end=ledger[0].start+desktop_fb.size;
    if(!fp_is_desktop()){fp_dump(what);abort();}
}
static void panelfix_cases(void)
{
    /* 1. Boot 143: the first lease of the boot, 640x480x16 at 1f/1f/1f/7f,
     * then the desktop; panel=expand (display3d.cfg) and panel=center. */
    for(unsigned policy=0;policy<2;policy++){
        panel_platform();panel_bios_t23=true;fp_boot_desktop();
        panel_policy=policy?SYSTEM_PANEL_CENTER:SYSTEM_PANEL_EXPAND;
        fp_lease(0x111,0,640,480,policy?"boot 143 640x480 center":"boot 143 640x480 expand");
        char want[160];
        snprintf(want,sizeof(want),"[savage-ddx] step=panel-fit mode=273 size=640x480 panel=1024x768 policy=%s written=0 kept=1 sr54=1f->1f sr55=1f->1f sr56=1f->1f sr57=7f->7f",
            policy?"center":"expand");
        if(!panel_log_has(want) ||
           !panel_log_has("[savage-ddx] step=panel-return mode=273 desktop=280 size=640x480 desktop_size=1024x768 panel=1024x768 ax=004f error=0") ||
           !panel_log_has("step=panel-regs mode=273 phase=lease") || !panel_log_has("step=panel-regs mode=273 phase=bios") ||
           !panel_log_has("step=panel-regs mode=273 phase=desktop") || !panel_log_has("[savage-ddx] step=leave_vt mode=273 error=0")){
            printf("panelfix records (policy %u):\n%s",policy,klog_text);abort();}
        /* The BIOS's desktop set precedes LeaveVT: the register restore
         * stays last. */
        assert(strstr(klog_text,"step=panel-return")<strstr(klog_text,"step=leave_vt"));
        /* The cost record counts that one call. */
        assert(panel_log_has("[savage-ddx] step=cost op=end mode=273 error=0") && panel_log_has("bios_calls=1 "));
        /* A second menu lease (catalogue reused) returns the same way. */
        fp_lease(0x111,0,640,480,"second 640x480 lease");
        assert(panel_log_has("catalogue=reused") && panel_log_has("step=panel-return mode=273"));
        panel_restore();
    }
    panel_policy=SYSTEM_PANEL_EXPAND;
    puts("Runtime Savage DDX: fx-panelfix boot 143 640x480x16 menu lease (BIOS 1f/1f/1f/7f) returns to the 1024x768x32 desktop with the desktop's whole flat-panel block (BIOS 4F02h 118h, then LeaveVT), panel=expand and panel=center PASS");

    /* 2. The menu then the game mode: 640x480x16, then SwitchMode to
     * 1024x768x16 (the BIOS programs the panel for it), then the desktop
     * (same size: no extra BIOS call); and the game's own lease after a menu
     * lease. */
    for(unsigned policy=0;policy<2;policy++){
        panel_platform();panel_bios_t23=true;fp_boot_desktop();
        panel_policy=policy?SYSTEM_PANEL_CENTER:SYSTEM_PANEL_EXPAND;
        fp_lease(0x111,0x117,1024,768,"640x480 then 1024x768x16 in one lease");
        if(panel_log_has("step=panel-return")){printf("same-size return made a BIOS call:\n%s",klog_text);abort();}
        fp_lease(0x111,0,640,480,"menu lease");
        assert(panel_log_has("step=panel-return mode=273"));
        fp_lease(0x117,0,1024,768,"game lease 1024x768x16");
        if(panel_log_has("step=panel-return") || !panel_log_has("bios_calls=0 ")){printf("game return:\n%s",klog_text);abort();}
        /* 800x600x16 (Quake III's mode 276 on the same panel). */
        fp_lease(0x114,0,800,600,"800x600x16 lease");
        assert(panel_log_has("step=panel-return mode=276 desktop=280 size=800x600"));
        panel_restore();
    }
    panel_policy=SYSTEM_PANEL_EXPAND;
    puts("Runtime Savage DDX: fx-panelfix 640x480 then 1024x768x16 (game mode) in one lease and as separate leases, and 800x600x16: the desktop's flat-panel block after each return, no BIOS call for a same-size return PASS");

    /* 3. A BIOS that refuses the desktop's 4F02h: recorded, LeaveVT still
     * restores the desktop registers, no strike, the next lease is normal. */
    {
        panel_platform();panel_bios_t23=true;fp_boot_desktop();
        all_released();ledger_count=1;
        for(unsigned i=0;i<RESOURCE_COUNT;i++)resources[i]=(struct xddx_resource){.handle=-1};
        struct fb_device f=current_fb,next,desktop_fb=current_fb;klog_used=0;klog_text[0]=0;
        assert(!savage_display_prepare(&f,0x111) && !savage_display_begin(0x111) && !savage_display_publish(&next));
        current_fb=next;current_fb.handle=0;current_fb.generation=44;ledger[0].generation=44;ledger[0].end=ledger[0].start+next.size;
        panel_refuse_mode=0x118;
        int e=savage_display_end();
        if(e || !panel_log_has("step=panel-return mode=273 desktop=280 size=640x480 desktop_size=1024x768 panel=1024x768 ax=014f error=-5") ||
           !panel_log_has("step=leave_vt mode=273 error=0") || !panel_log_has("step=panel-regs mode=273 phase=desktop")){
            printf("refused desktop set: end=%d\n%s",e,klog_text);abort();}
        savage_display_complete(true);all_released();assert(!ddx && !strikes);
        current_fb=desktop_fb;ledger[0].generation=desktop_fb.generation;ledger[0].end=ledger[0].start+desktop_fb.size;
        fp_lease(0x111,0,640,480,"lease after a refused desktop set");
        panel_restore();
    }
    puts("Runtime Savage DDX: fx-panelfix a refused desktop 4F02h is recorded, LeaveVT still restores the desktop, no strike PASS");

    /* 4. No flat panel (CR6B: CRT only): the return stays the register
     * restore alone, as before. */
    {
        panel_platform();panel_bios_t23=true;fp_boot_desktop();card_model.cr[0][0x6b]=0x01;card_model.cr[1][0x6b]=0x01;
        all_released();ledger_count=1;
        for(unsigned i=0;i<RESOURCE_COUNT;i++)resources[i]=(struct xddx_resource){.handle=-1};
        struct fb_device f=current_fb,next,desktop_fb=current_fb;klog_used=0;klog_text[0]=0;
        assert(!savage_display_prepare(&f,0x111) && !savage_display_begin(0x111) && !savage_display_publish(&next));
        current_fb=next;current_fb.handle=0;current_fb.generation=44;ledger[0].generation=44;ledger[0].end=ledger[0].start+next.size;
        unsigned before=bios_calls;
        assert(!savage_display_end());savage_display_complete(true);all_released();
        if(panel_log_has("step=panel-return") || bios_calls!=before){printf("CRT return:\n%s",klog_text);abort();}
        current_fb=desktop_fb;ledger[0].generation=desktop_fb.generation;ledger[0].end=ledger[0].start+desktop_fb.size;
        card_model.cr[0][0x6b]=card_model.cr[1][0x6b]=3;
        panel_restore();
    }
    puts("Runtime Savage DDX: fx-panelfix no flat panel (CRT only): the return makes no BIOS call PASS");
}

/* fx-modeset (T23 boot 143: the 255 ms desktop restore after Half-Life's
 * 640x480x16 menu spent 118 ms in the framebuffer stop before the
 * provider's 117 ms end). During the lease the desktop's 2D owner attaches
 * its engine DDX to the lease scanout (engine_ddx.c: savage_ddx_open with
 * UseBIOS off, savage_ddx_attach, whose SavageSave snapshots the lease
 * mode). Before: its stop ran upstream LeaveVT (SavageGEReset 40.1 ms, two
 * VerticalRetraceWait) and the provider's end ran LeaveVT again from the
 * desktop's ScreenInit snapshot. After: while the provider restores the
 * desktop (savage_display_lease_restores) the owner hides the cursor and
 * unmaps only (savage_ddx_commit).
 * Round 2 (review of e91ea99fc): only inside an open return
 * (savage_display_return_open, F1) and never for a reduced lease on the
 * panel, whose end sets the desktop through the BIOS first (F2): that
 * 4F02h keeps the qualified order, after the owner's own LeaveVT. Every
 * case runs in firmware state B and A. The owner's stop below is the
 * owner's decision (owner.c stop_engine_as) on the engine DDX:
 * path 0 forces the LeaveVT (before this lane), path 1 follows the answer.
 * The end's LeaveVT result reaches owner.c savage2d_lease_end (wrapped). */
static _Alignas(64) uint8_t modeset_engine_storage[32768];
static struct { uint8_t cr[2][256],sr[256],misc,enable,dac[768]; uint32_t mmio[0x80000/4]; } modeset_state[2];
static unsigned modeset_lease_end_calls;
static int modeset_lease_end_error;
void __real_savage2d_lease_end(int);
void __wrap_savage2d_lease_end(int e)
{ modeset_lease_end_calls++;modeset_lease_end_error=e;__real_savage2d_lease_end(e); }
struct modeset_result { bool handover; uint64_t engine_us,end_us; unsigned engine_retrace,end_bios,cycles; int lease_end; };
static unsigned modeset_retrace_reads(void)
{
    unsigned n=0;
    for(unsigned i=0;i<card_model.count;i++)
        if(card_model.events[i].type==READ && card_model.events[i].offset==0x83da)n++;
    return n;
}
/* The owner's engine DDX as engine_ddx.c opens it, on the model's ports and MMIO. */
static struct savage_ddx *modeset_engine(const struct fb_device *f,unsigned bpp)
{
    assert(savage_ddx_context_bytes()<=sizeof(modeset_engine_storage));
    struct savage_ddx_config c=config(0x8c2e);c.use_bios=false;c.disable_tile=true;
    struct savage_ddx_services sv=services(&card_model);
    struct savage_ddx *e=NULL;
    assert(!savage_ddx_open(modeset_engine_storage,sizeof(modeset_engine_storage),&c,&sv,&e));
    struct savage_ddx_mode m=mode(f->width==640?0:f->width==800?1:2);
    assert(!savage_ddx_attach(e,&m,bpp,f->pitch) && savage_ddx_state(e)==SAVAGE_DDX_ACTIVE);
    return e;
}
static struct modeset_result modeset_return(uint16_t id,unsigned bpp,unsigned path,bool state_a,bool fail_leave,int slot)
{
    struct modeset_result r={0};
    panel_platform();panel_bios_t23=true;
    modeset_state_a=false;card_model.sr[0x31]|=0x10; /* the boot lit the panel */
    fp_boot_desktop();
    /* The T23's BIOS modes run with CR66 bit 0 set: every LeaveVT of its
     * logs waited 40100 us (SavageWriteMode calls SavageGEReset on it). */
    card_model.cr[0][0x66]|=1;
    modeset_state_a=state_a;modeset_panel_cycles=0;
    all_released();ledger_count=1;
    for(unsigned i=0;i<RESOURCE_COUNT;i++)resources[i]=(struct xddx_resource){.handle=-1};
    struct fb_device f=current_fb,next,desktop_fb=current_fb;klog_used=0;klog_text[0]=0;
    assert(!savage_display_prepare(&f,id) && !savage_display_begin(id));
    savage_display_return_open(true);assert(!return_window);     /* nothing published: nothing to return */
    assert(!savage_display_lease_restores(&f));                 /* the desktop's scanout */
    assert(!savage_display_publish(&next));
    current_fb=next;current_fb.handle=0;current_fb.generation=44;ledger[0].generation=44;ledger[0].end=ledger[0].start+next.size;
    /* F1: the published lease alone (a fault recovery, power stop or
     * diagnostic stop during it) is no return. */
    assert(!savage_display_lease_restores(&next));
    savage_display_return_open(true);assert(return_window);
    bool same=next.width==desktop_fb.width && next.height==desktop_fb.height;
    r.handover=savage_display_lease_restores(&next);
    if(r.handover!=same){printf("fx-modeset: mode %x handover=%u same_size=%u\n%s",id,r.handover,same,klog_text);abort();}
    struct fb_device other=next;other.width=800;assert(!savage_display_lease_restores(&other));
    other=next;other.pitch=next.pitch*2;assert(!savage_display_lease_restores(&other));
    assert(!savage_display_lease_restores(&desktop_fb) && !savage_display_lease_restores(NULL));
    struct savage_ddx *e=modeset_engine(&next,bpp);
    /* The owner's stop. */
    clear_trace(&card_model);
    if(path && r.handover){assert(!savage_ddx_cursor_quiesce(e));assert(!savage_ddx_commit(e));}
    else assert(!savage_ddx_close(e));
    assert(savage_ddx_state(e)==SAVAGE_DDX_CLOSED);
    r.engine_us=card_model.delay;r.engine_retrace=modeset_retrace_reads();
    /* The provider's end: panel-return 4F02h (reduced lease), its LeaveVT. */
    clear_trace(&card_model);unsigned before=bios_calls,cycles=modeset_panel_cycles,calls=modeset_lease_end_calls;
    if(fail_leave){delay_calls=0;fail_delay_at=1;}
    int end=savage_display_end();fail_delay_at=UINT32_MAX;
    if(end){printf("modeset %x path %u end=%d\n%s",id,path,end,klog_text);abort();}
    assert(!return_window);                                      /* closed by the end */
    assert(modeset_lease_end_calls==calls+1);r.lease_end=modeset_lease_end_error;
    savage_display_complete(true);all_released();assert(!ddx && !strikes);
    r.end_us=card_model.delay;r.end_bios=bios_calls-before;r.cycles=modeset_panel_cycles-cycles;
    assert(!savage_display_lease_restores(&next));              /* the lease is over */
    savage_display_return_open(true);assert(!return_window);     /* no lease: no return */
    current_fb=desktop_fb;ledger[0].generation=desktop_fb.generation;ledger[0].end=ledger[0].start+desktop_fb.size;
    if(!fp_is_desktop()){fp_dump("modeset return");abort();}
    char want[64];
    if(fail_leave){
        snprintf(want,sizeof(want),"[savage-ddx] step=leave_vt mode=%u error=-14",id);
        assert(panel_log_has(want) && panel_log_has("[savage-ddx] step=firmware-restore mode=280 ax=004f"));
    } else {
        snprintf(want,sizeof(want),"[savage-ddx] step=leave_vt mode=%u error=0",id);assert(panel_log_has(want));
        snprintf(want,sizeof(want),"[savage-ddx] step=panel-return mode=%u",id);assert(panel_log_has(want)==!same);
    }
    if(slot>=0){
        memcpy(modeset_state[slot].cr,card_model.cr,sizeof(card_model.cr));memcpy(modeset_state[slot].sr,card_model.sr,sizeof(card_model.sr));
        modeset_state[slot].misc=card_model.misc;modeset_state[slot].enable=card_model.enable;
        memcpy(modeset_state[slot].dac,card_model.dac,sizeof(card_model.dac));
        memcpy(modeset_state[slot].mmio,card_model.mmio,sizeof(card_model.mmio));
    }
    modeset_state_a=false;
    panel_restore();
    return r;
}
static void modeset_compare(const char *what)
{
    for(unsigned g=0;g<2;g++)for(unsigned i=0;i<256;i++)if(modeset_state[0].cr[g][i]!=modeset_state[1].cr[g][i]){
        printf("fx-modeset %s: CR%02x (bank %u) %02x before, %02x after\n",what,i,g,modeset_state[0].cr[g][i],modeset_state[1].cr[g][i]);abort();}
    for(unsigned i=0;i<256;i++)if(modeset_state[0].sr[i]!=modeset_state[1].sr[i]){
        printf("fx-modeset %s: SR%02x %02x before, %02x after\n",what,i,modeset_state[0].sr[i],modeset_state[1].sr[i]);abort();}
    for(unsigned i=0;i<0x80000/4;i++)if(modeset_state[0].mmio[i]!=modeset_state[1].mmio[i]){
        printf("fx-modeset %s: MMIO %05x %08x before, %08x after\n",what,i*4,modeset_state[0].mmio[i],modeset_state[1].mmio[i]);abort();}
    assert(modeset_state[0].misc==modeset_state[1].misc && modeset_state[0].enable==modeset_state[1].enable);
    assert(!memcmp(modeset_state[0].dac,modeset_state[1].dac,sizeof(modeset_state[0].dac)));
}
static void modeset_cases(void)
{
    static const char *const fw[2]={"B","A"};
    for(unsigned a=0;a<2;a++){
        /* 1. Half-Life's game lease (1024x768x16, the panel's size) on the
         * T23 model, before and after: the same final state, one LeaveVT. */
        struct modeset_result before=modeset_return(0x117,16,0,a,false,0),after=modeset_return(0x117,16,1,a,false,1);
        modeset_compare("1024x768x16 return");
        printf("fx-modeset model, firmware state %s, 1024x768x16 game lease -> 1024x768x32 desktop: owner engine stop before waits_us=%llu retrace_reads=%u, after waits_us=%llu retrace_reads=%u; provider end bios_calls=%u/%u waits_us=%llu/%llu panel_cycles=%u/%u\n",
            fw[a],(unsigned long long)before.engine_us,before.engine_retrace,(unsigned long long)after.engine_us,after.engine_retrace,
            before.end_bios,after.end_bios,(unsigned long long)before.end_us,(unsigned long long)after.end_us,before.cycles,after.cycles);
        assert(after.handover && before.engine_us==40100 && before.engine_retrace>=2 && !after.engine_us && !after.engine_retrace);
        assert(!before.end_bios && !after.end_bios && before.end_us==after.end_us && after.end_us==40100);
        assert(!before.cycles && !after.cycles && !after.lease_end);   /* no BIOS call, no panel cycle; LeaveVT confirmed */
        /* 2. Half-Life's 640x480x16 menu lease (F2): no handover; the
         * owner's LeaveVT (engine reset, registers restored) precedes the
         * end's BIOS 4F02h, then the provider's LeaveVT, as fx-panelfix
         * qualified. State A: one panel cycle (that 4F02h), state B: none. */
        struct modeset_result menu=modeset_return(0x111,16,1,a,false,-1);
        printf("fx-modeset model, firmware state %s, 640x480x16 menu lease -> desktop: handover=%u owner engine stop waits_us=%llu retrace_reads=%u; provider end bios_calls=%u waits_us=%llu panel_cycles=%u\n",
            fw[a],menu.handover,(unsigned long long)menu.engine_us,menu.engine_retrace,menu.end_bios,(unsigned long long)menu.end_us,menu.cycles);
        assert(!menu.handover && menu.engine_us==40100 && menu.engine_retrace>=2);
        assert(menu.end_bios==1 && menu.end_us==40100 && menu.cycles==a && !menu.lease_end);
        /* 3. F4: the provider's LeaveVT fails after a handover: the firmware
         * restore gives the desktop back and the owner learns the failure
         * (savage2d_lease_end(-14): its next attach resets the engine). */
        struct modeset_result fault=modeset_return(0x117,16,1,a,true,-1);
        printf("fx-modeset model, firmware state %s, 1024x768x16 return with a failed provider LeaveVT: handover=%u lease_end=%d bios_calls=%u panel_cycles=%u\n",
            fw[a],fault.handover,fault.lease_end,fault.end_bios,fault.cycles);
        assert(fault.handover && fault.lease_end==-14 && fault.end_bios==1 && fault.cycles==a);
    }
    puts("Runtime Savage DDX: fx-modeset same-size lease return with the owner's engine DDX on the lease: one LeaveVT (the provider's), the same CR/SR/MMIO/DAC state as two, 40.1 ms and two retrace waits less, firmware states A and B PASS");
    puts("Runtime Savage DDX: fx-modeset round 2 F2 reduced (640x480) lease on the panel keeps the owner's LeaveVT before the BIOS 4F02h, one panel cycle in state A and none in B PASS");
    puts("Runtime Savage DDX: fx-modeset round 2 F4 a failed provider LeaveVT after a handover reaches the owner (savage2d_lease_end) and the firmware restore, states A and B PASS");

    /* 4. No handover outside an open return of a published, healthy lease. */
    for(unsigned a=0;a<2;a++){
        panel_platform();panel_bios_t23=true;fp_boot_desktop();modeset_state_a=a;
        all_released();ledger_count=1;
        for(unsigned i=0;i<RESOURCE_COUNT;i++)resources[i]=(struct xddx_resource){.handle=-1};
        struct fb_device f=current_fb;
        assert(!savage_display_lease_restores(&f));                 /* no transaction */
        savage_display_return_open(true);assert(!return_window);
        assert(!savage_display_prepare(&f,0x117) && !savage_display_begin(0x117));
        transaction_error=-EIO;struct fb_device next;assert(!savage_display_publish(&next));
        savage_display_return_open(true);
        assert(!savage_display_lease_restores(&next));              /* a failed transaction */
        transaction_error=0;assert(savage_display_lease_restores(&next));
        savage_display_return_open(false);
        assert(!savage_display_lease_restores(&next));              /* F1: the window closed (recovery, power stop, diagnostic) */
        savage_display_return_open(true);
        transaction_lease=false;assert(!savage_display_lease_restores(&next)); /* a desktop (power/DPMS) transaction */
        transaction_lease=true;
        current_fb=next;current_fb.handle=0;current_fb.generation=44;ledger[0].generation=44;ledger[0].end=ledger[0].start+next.size;
        assert(!savage_display_end());savage_display_complete(true);all_released();
        assert(!return_window);
        current_fb=f;ledger[0].generation=f.generation;ledger[0].end=ledger[0].start+f.size;
        /* A new transaction never inherits an open window. */
        return_window=true;
        assert(!savage_display_prepare(&f,0x117) && !savage_display_begin(0x117) && !return_window);
        assert(!savage_display_end());savage_display_complete(true);all_released();
        modeset_state_a=false;
        panel_restore();
    }
    puts("Runtime Savage DDX: fx-modeset handover only inside an open return of a published lease of this provider (not before publish, without the return window, after a failure, for a desktop transaction, another scanout, after the end or in a new transaction) PASS");
    modeset_round3();
}
/* fx-modeset round 3 (review 2 of 590e8bd11, N4 and N1), end to end on the
 * model: the provider's real begin/publish (BIOS 4F02h of the lease), the
 * desktop's 2D owner (owner.c savage2d_start: engine_ddx.c's upstream
 * ScreenInit on the lease scanout, then the owner's idle proofs), the
 * owner's real accel_ops.stop (stop_engine -> lease_handover -> this
 * platform.c's savage_display_lease_restores) and the provider's real end.
 * fbdev.c is not linked here: modeset_admission mirrors change_admit (its
 * fbdev_change_stopping answer around the stop); savage2d_test.c
 * modeset_round3 drives the real fbdev.c entry points. */
static bool modeset_admission;
bool fbdev_change_stopping(void){return modeset_admission;}
bool fbdev_rect_valid(const struct fb_rect *r){(void)r;abort();}          /* no drawing here */
uint32_t swdib_pack(const struct fb_device *d,uint32_t c){(void)d;(void)c;abort();}
static uint32_t modeset_io_read32(void *c,uint32_t o){uint32_t v=0;assert(!rd(c,o,4,&v));return v;}
static void modeset_io_write32(void *c,uint32_t o,uint32_t v){assert(!wr(c,o,4,v));}
static uint16_t modeset_io_read16(void *c,uint32_t o){uint32_t v=0;assert(!rd(c,o,2,&v));return (uint16_t)v;}
static void modeset_io_write16(void *c,uint32_t o,uint16_t v){assert(!wr(c,o,2,v));}
/* The register model has no attribute controller (3C0h/3C1h). The owner's
 * engine DDX saves it (xddx_vga_save, upstream vgaHWSave): AR10 bit 0 is set
 * in the BIOS's VESA graphics modes (41h, as savage2d_test.c's model), so no
 * font planes are captured. A 3DAh read resets the index/data flip-flop. */
static struct { uint8_t index,regs[32]; bool data; } modeset_attr;
static uint8_t modeset_io_port_read(void *c,uint16_t port)
{
    if(port==0x3da || port==0x3ba)modeset_attr.data=false;
    if(port==0x3c0)return modeset_attr.index;
    if(port==0x3c1)return modeset_attr.regs[modeset_attr.index&31];
    return vin(c,port);
}
static void modeset_io_port_write(void *c,uint16_t port,uint8_t v)
{
    if(port==0x3c0){if(modeset_attr.data)modeset_attr.regs[modeset_attr.index&31]=v;else modeset_attr.index=v;
        modeset_attr.data=!modeset_attr.data;return;}
    vout(c,port,v);
}
static uint64_t modeset_io_now(void *c){return ((struct model *)c)->delay;}
static int modeset_io_delay(void *c,uint32_t us){((struct model *)c)->delay+=us;return 0;}
static void modeset_io_drain(void *c){(void)c;}
static void modeset_io_fault(void *c){(void)c;}
static struct savage2d modeset_owner;
static struct fb_device modeset_lease;
static void modeset_owner_start(void)
{
    struct savage_io io={.ctx=&card_model,.read32=modeset_io_read32,.write32=modeset_io_write32,.now_us=modeset_io_now,
        .delay_us=modeset_io_delay,.drain=modeset_io_drain,.fault=modeset_io_fault,.read_port=modeset_io_port_read,
        .write_port=modeset_io_port_write,.read16=modeset_io_read16,.write16=modeset_io_write16};
    memset(&modeset_owner,0,sizeof(modeset_owner));
    memset(&modeset_attr,0,sizeof(modeset_attr));modeset_attr.regs[16]=0x41;
    clear_trace(&card_model);
    int e=savage2d_start(&modeset_owner,&io,&modeset_lease,true,NULL,0);
    if(e){printf("fx-modeset round 3: owner start error=%d reason=%s\n%s",e,modeset_owner.reason?modeset_owner.reason:"-",klog_text);abort();}
    assert(modeset_owner.active && modeset_owner.ddx && savage_ddx_state(modeset_owner.ddx)==SAVAGE_DDX_ACTIVE);
}
/* The owner's stop: as change_admit runs it (admission) or as any other
 * stop (a restart's fbdev_power_stop). Its model time, in microseconds. */
static uint64_t modeset_owner_stop(bool admission)
{
    clear_trace(&card_model);
    modeset_admission=admission;
    int e=modeset_owner.ops.stop(modeset_owner.ops.ctx);
    modeset_admission=false;
    if(e){printf("fx-modeset round 3: owner stop error=%d\n%s",e,klog_text);abort();}
    assert(!modeset_owner.ddx && !modeset_owner.active);
    return card_model.delay;
}
static unsigned modeset_log_count(const char *needle)
{ unsigned n=0;for(const char *at=klog_text;(at=strstr(at,needle));at++)n++;return n; }
/* how: 0 the game-lease return (the trial's 1024x768x16, same size);
 * 1 a restart's power stop while that return waits for its admission (N1);
 * 2 a handover whose admission then fails (no end), the owner's next
 * activation on the lease, then the return. */
static void modeset_e2e(unsigned how,bool state_a)
{
    panel_platform();panel_bios_t23=true;
    modeset_state_a=false;card_model.sr[0x31]|=0x10;
    fp_boot_desktop();
    card_model.cr[0][0x66]|=1;          /* the T23's BIOS modes: CR66 bit 0, a LeaveVT waits 40100 us */
    modeset_state_a=state_a;modeset_panel_cycles=0;
    all_released();ledger_count=1;
    for(unsigned i=0;i<RESOURCE_COUNT;i++)resources[i]=(struct xddx_resource){.handle=-1};
    struct fb_device f=current_fb,desktop_fb=current_fb;klog_used=0;klog_text[0]=0;
    assert(!savage_display_prepare(&f,0x117) && !savage_display_begin(0x117));
    assert(!savage_display_publish(&modeset_lease));
    current_fb=modeset_lease;current_fb.handle=0;current_fb.generation=44;ledger[0].generation=44;ledger[0].end=ledger[0].start+modeset_lease.size;
    modeset_lease.present=true;          /* fbdev_change_commit's device, as the owner sees it */
    modeset_owner_start();
    unsigned calls=modeset_lease_end_calls;
    uint64_t stop_us=0,attach_us=0;
    if(how==1){
        /* N1: the return opened its window (display.c, before
         * fbdev_change_begin); a restart's power stop takes the presenter
         * first: the owner's own LeaveVT (SavageGEReset, registers
         * restored), no debt. The return's admission is then refused
         * (changing): no provider end; display.c closes the window. */
        klog_used=0;klog_text[0]=0;
        savage_display_return_open(true);assert(return_window);
        stop_us=modeset_owner_stop(false);
        assert(!modeset_log_count("[accel] savage stop leave_vt=provider") && stop_us>=40100);
        savage_display_return_open(false);
        assert(!modeset_log_count("reset=owed"));
    } else {
        if(how==2){
            /* A handover in the return's admission, then that admission
             * fails (ENOMEM change_window, scanout_revoke,
             * registry_quiesce): no provider end, the window closes, the
             * lease goes on and the owner's next activation on it resets
             * the engine first (upstream EnterVT's SavageGEReset). */
            klog_used=0;klog_text[0]=0;
            savage_display_return_open(true);
            stop_us=modeset_owner_stop(true);
            assert(modeset_log_count("[accel] savage stop leave_vt=provider")==1 && stop_us<40100);
            savage_display_return_open(false);
            assert(modeset_lease_end_calls==calls);              /* no end ran */
            klog_used=0;klog_text[0]=0;
            modeset_owner_start();
            attach_us=card_model.delay;
            assert(modeset_log_count("[accel] savage attach-reset reason=handover error=0")==1);
        }
        /* The return: window, the admission's stop (handover), the end. */
        klog_used=0;klog_text[0]=0;
        savage_display_return_open(true);assert(return_window);
        stop_us=modeset_owner_stop(true);
        assert(modeset_log_count("[accel] savage stop leave_vt=provider")==1 && stop_us<40100);
    }
    clear_trace(&card_model);unsigned before=bios_calls,cycles=modeset_panel_cycles;
    int end=savage_display_end();
    if(end){printf("fx-modeset round 3 e2e %u end=%d\n%s",how,end,klog_text);abort();}
    assert(!return_window && modeset_lease_end_calls==calls+1 && !modeset_lease_end_error);
    uint64_t end_us=card_model.delay;unsigned end_bios=bios_calls-before,end_cycles=modeset_panel_cycles-cycles;
    assert(panel_log_has("[savage-ddx] step=leave_vt mode=279 error=0") && !panel_log_has("[savage-ddx] step=panel-return"));
    assert(!modeset_log_count("reset=owed") && !end_bios && !end_cycles && end_us==40100);
    savage_display_complete(true);all_released();assert(!ddx && !strikes);
    current_fb=desktop_fb;ledger[0].generation=desktop_fb.generation;ledger[0].end=ledger[0].start+desktop_fb.size;
    if(!fp_is_desktop()){fp_dump("modeset e2e");abort();}
    if(how<2){ /* slot 0: the handover (one LeaveVT), slot 1: the owner's own LeaveVT, then the provider's */
        memcpy(modeset_state[how].cr,card_model.cr,sizeof(card_model.cr));memcpy(modeset_state[how].sr,card_model.sr,sizeof(card_model.sr));
        modeset_state[how].misc=card_model.misc;modeset_state[how].enable=card_model.enable;
        memcpy(modeset_state[how].dac,card_model.dac,sizeof(card_model.dac));
        memcpy(modeset_state[how].mmio,card_model.mmio,sizeof(card_model.mmio));
    }
    /* The next activation after a confirmed LeaveVT does not reset. */
    klog_used=0;klog_text[0]=0;
    modeset_lease=current_fb;modeset_lease.present=true;modeset_owner_start();
    assert(!modeset_log_count("[accel] savage attach-reset"));
    modeset_owner.quarantined=false;(void)savage_ddx_close(modeset_owner.ddx);modeset_owner.ddx=NULL;modeset_owner.active=false;
    static const char *const what[]={"game-lease return","restart power stop during the return's admission","failed admission after a handover, then the return"};
    printf("fx-modeset round 3 end to end, firmware state %s, 1024x768x16 %s: owner stop waits_us=%llu%s, provider end bios_calls=%u waits_us=%llu panel_cycles=%u\n",
        state_a?"A":"B",what[how],(unsigned long long)stop_us,how==2?" (after the re-activation's attach reset)":how==1?" (own LeaveVT)":" (handover)",
        end_bios,(unsigned long long)end_us,end_cycles);
    if(how==2)printf("fx-modeset round 3 end to end, firmware state %s: re-activation with the owed reset model_us=%llu\n",state_a?"A":"B",(unsigned long long)attach_us);
    modeset_state_a=false;
    panel_restore();
}
static void modeset_round3(void)
{
    for(unsigned a=0;a<2;a++){
        for(unsigned how=0;how<3;how++)modeset_e2e(how,a!=0);
        modeset_compare("round 3 end to end, handover against the owner's own LeaveVT");
    }
    puts("Runtime Savage DDX: fx-modeset round 3 end to end (provider begin/publish, owner.c savage2d_start on the lease, its accel_ops.stop, platform.c savage_display_lease_restores, the provider's end): the admission's stop hands over and one LeaveVT restores the desktop, the same CR/SR/MMIO/DAC state as the owner's own LeaveVT before it; a power stop during the return's admission keeps the owner's own LeaveVT (N1); a failed admission after a handover makes the next activation reset the engine once (N4); firmware states A and B PASS");
}

/* fx-biosfast: no-clear firmware must never see old pixels at its new
 * geometry. Start every CPU mapping with garbage, then inspect the actual
 * alias at the firmware boundary (before the mode change, not afterwards). */
static void biosfast_three_calls(uint16_t id)
{
    const unsigned ax[]={0x4f14,0x4f14,0x4f02},bx[]={0x0103,1,(unsigned)id|0x8000};
    unsigned n=0;
    for(unsigned i=0;i<card_model.count;i++){
        const struct event *e=&card_model.events[i];if(e->type!=BIOS)continue;
        assert(n<3 && e->offset==ax[n]);
        /* SavageWriteMode enables linear addressing after the BIOS call. */
        assert(e->width==bx[n]);
        if(n==1)assert(e->value==id && e->extra<=255); /* fixed LCD may report refresh 0 */
        n++;
    }
    assert(n==3);
}
static void biosfast_cases(void)
{
    const uint16_t ids[]={0x111,0x114,0x117};
    for(unsigned state_a=0;state_a<2;state_a++)for(unsigned mode=0;mode<3;mode++){
        panel_platform();panel_bios_t23=true;card_model.sr[0x31]|=0x10;fp_boot_desktop();
        modeset_state_a=state_a;
        /* Populate the real per-depth catalogue first. */
        struct fb_device f=current_fb;
        assert(!savage_display_prepare(&f,ids[mode]) && !savage_display_begin(ids[mode]));
        assert(!savage_display_end());savage_display_complete(true);all_released();
        klog_used=0;klog_text[0]=0;clear_trace(&card_model);
        biosfast_seed=biosfast_watch=true;biosfast_bytes=f.size;biosfast_mode_calls=0;
        unsigned before=bios_calls;
        assert(!savage_display_prepare(&f,ids[mode]) && !savage_display_begin(ids[mode]));
        assert(bios_calls-before==3 && biosfast_mode_calls==1);biosfast_three_calls(ids[mode]);
        assert(strstr(klog_text,"step=bios-call") && strstr(klog_text,"step=bios-time") &&
               strstr(klog_text,"step=bios-exits") && strstr(klog_text,"step=bios-screen") &&
               strstr(klog_text,"step=blank") && strstr(klog_text,"sr54=1f1f1f7f->1f1f1f7f"));
        /* SwitchMode uses the same three calls and clears the old picture. */
        memset((void *)linear_mapping,0xa5,biosfast_bytes);clear_trace(&card_model);before=bios_calls;
        assert(!savage_display_set_mode(ids[mode]));
        assert(bios_calls-before==3 && biosfast_mode_calls==2);biosfast_three_calls(ids[mode]);
        struct fb_device next;assert(!savage_display_publish(&next));
        current_fb=next;current_fb.handle=0;current_fb.generation=44;
        ledger[0].generation=44;ledger[0].end=ledger[0].start+next.size;
        before=bios_calls;unsigned cycles=modeset_panel_cycles;
        assert(!savage_display_end());savage_display_complete(true);all_released();
        for(unsigned i=0;i<biosfast_bytes;i++)assert(((uint8_t *)linear_window)[i]==0);
        assert(bios_calls-before==(mode<2?1u:0u));
        assert(biosfast_mode_calls==(mode<2?3u:2u));
        assert(modeset_panel_cycles-cycles==(state_a && mode<2?1u:0u));
        assert(fp_is_desktop());
        biosfast_seed=biosfast_watch=false;modeset_state_a=false;panel_restore();
    }
    puts("Runtime Savage DDX: fx-biosfast 273/276/279 begin, SwitchMode and published native-return: neutral old/new extents before BIOS, exact three upstream calls, reduced-LCD return only, power states A/B preserved PASS");
    /* A failed extra claim must never authorize writes beyond an existing
     * smaller mapping. A growing alias must revalidate/extend its EXTRA. */
    reset_platform();struct fb_device f=initial();
    assert(!savage_display_prepare(&f,0x111) && !savage_display_begin(0x111));
    memset((void *)linear_mapping,0xa5,linear_capacity);
    fail_claim=ledger_count;
    struct fb_device beyond={.size=linear_capacity+PAGE_SIZE};
    assert(platform_blank("fault",&beyond)<0 && linear_mapping[0]==0xa5);
    fail_claim=UINT32_MAX;
    unsigned larger=linear_capacity+PAGE_SIZE;assert(!platform_window(larger));
    int old=resources[EXTRA].handle;assert(old>=0);
    assert(!platform_window(larger+PAGE_SIZE) && ledger[old].state==RS_RELEASED);
    assert(registry_get(resources[EXTRA].handle)->end>=desktop.phys+larger+PAGE_SIZE);
    resources[EXTRA].generation++;assert(platform_window(larger+PAGE_SIZE)==-EIO);
    resources[EXTRA].generation--;assert(!savage_display_end());savage_display_complete(true);all_released();
    puts("Runtime Savage DDX: fx-biosfast failed claims never clear through a stale alias; growth extends EXTRA, stale generations refuse PASS");
    biosfast_padded_cases();
}
/* fx-biosfast round 2 (review P2): from an 800x600x32 desktop (1920000
 * bytes) into the SXGA+ panel's 1400x1050x16 (1A0h). Upstream SavageSetGBD
 * pads the untiled row to 32 bytes (2800 -> 2816, savage_accel.c 266-267),
 * so the new frame covers 2956800 bytes; c6f0280fc cleared the packed
 * 2940000 (2940928 in pages) and left 15872 bytes of the old picture in the
 * new frame's last rows. Both the begin (ScreenInit) and a SwitchMode from a
 * smaller lease are checked at the 4F02h boundary. */
static void biosfast_padded_lease(uint16_t first)
{
    panel_platform();panel_policy=SYSTEM_PANEL_EXPAND;
    panel_sxga=true;card_model.sr[0x61]=0xaf;card_model.sr[0x66]&=(uint8_t)~2u;card_model.sr[0x69]=0x19;card_model.sr[0x6e]=0x40;
    g_boot.display.modes[g_boot.display.mode_count++]=(struct ciuki_boot_display_mode){0x1a0,1400,1050,16,2800,1,0};
    current_fb.mode_id=0x115;current_fb.width=800;current_fb.height=600;current_fb.pitch=3200;current_fb.size=3200*600;
    ledger[0].end=ledger[0].start+current_fb.size;
    struct fb_device f=current_fb;
    /* The first lease enumerates the catalogue; the measured one reuses it. */
    assert(!savage_display_prepare(&f,first) && !savage_display_begin(first));
    assert(!savage_display_end());savage_display_complete(true);all_released();
    klog_used=0;klog_text[0]=0;
    const unsigned padded=2816u*1050u;
    biosfast_seed=biosfast_watch=true;biosfast_mode_calls=0;
    biosfast_bytes=first==0x1a0?padded:1920000u;
    /* The old picture fills every byte the boot's window can alias. */
    assert(linear_window && linear_capacity>=1920000u);memset(linear_window,0xa5,linear_capacity);
    assert(!savage_display_prepare(&f,first) && !savage_display_begin(first));
    assert(biosfast_mode_calls==1);
    if(first!=0x1a0){
        memset((void *)linear_mapping,0xa5,linear_bytes);biosfast_bytes=padded;
        assert(!savage_display_set_mode(0x1a0) && biosfast_mode_calls==2);
    }
    assert(savage_ddx_pitch(ddx)==2816 && scanout.size==padded && scanout.width==1400 && scanout.bpp==16);
    assert(savage_ddx_frame_bytes(ddx,1400,1050,16)==padded);
    char want[96];snprintf(want,sizeof(want),"step=blank mode=416 where=%s bytes=%u wanted=%u error=0",
        first==0x1a0?"begin":"set",PAGE_ALIGN_UP(padded),PAGE_ALIGN_UP(padded));
    if(!strstr(klog_text,want)){printf("biosfast padded %#x: no \"%s\"\n%s",first,want,klog_text);abort();}
    assert(!savage_display_end());savage_display_complete(true);all_released();
    biosfast_seed=biosfast_watch=false;panel_restore();
}
static void biosfast_padded_cases(void)
{
    biosfast_padded_lease(0x1a0); /* begin: 800x600x32 desktop -> 1400x1050x16 */
    biosfast_padded_lease(0x111); /* SwitchMode: 640x480x16 lease -> 1400x1050x16 */
    puts("Runtime Savage DDX: fx-biosfast round 2 begin and SwitchMode into 1400x1050x16 from an 800x600x32 desktop clear the 2816-byte-pitch frame (2956800 bytes, upstream SetGBD padding) before the 4F02h PASS");
}
