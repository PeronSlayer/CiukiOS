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
static struct model card_model;
static struct resource ledger[32];
static unsigned ledger_count,bios_calls,map_calls,revoke_calls,fail_claim,fail_map,fail_bios,fail_release;
static void *allocations[64];static unsigned allocation_count;
static uint8_t aperture_bytes[0x20000];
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
    assert(ledger_count<32);unsigned h=ledger_count++;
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
void *vmm_replace_mmio(void *w,uint32_t cap,uint32_t physical,uint32_t bytes)
{
    assert(bytes<=cap);if(++map_calls==fail_map)return NULL;
    if(physical==0xa0000)return aperture_bytes;
    if(physical==0xe1000000)return card_model.mmio;
    return w;
}
void *vmm_replace_framebuffer(void *w,uint32_t cap,uint32_t physical,uint32_t bytes)
{ (void)physical;assert(bytes<=cap);if(++map_calls==fail_map)return NULL;return w; }
void vmm_revoke_mmio(void *p,uint32_t bytes){assert(p && bytes);revoke_calls++;}
bool vmm_cache_alias_ok(uint32_t physical,uint32_t bytes,uint32_t flags){(void)physical;(void)bytes;return !flags;}
void framebuffer_write_drain(void){}
uint64_t deadline_after_ms(uint32_t ms){return g_ticks+ms;}
bool deadline_passed(uint64_t d){return g_ticks>=d;}
int udelay(uint32_t us){card_model.delay+=us;return 0;}
void kpreempt_point(void){}
int biosvm_video_prepare(void){return 0;}
int biosvm_xddx_quarantine(const struct xddx_bios_lease *l)
{for(unsigned i=0;i<4;i++)registry_quarantine(l->handles[i],l->generations[i]);return 0;}
static int mock_firmware(void *arg,struct xddx_regs *r,void *data,unsigned bytes)
{
    const struct xddx_bios_lease *l=arg;
    struct biosvm_regs call={.interrupt=r->num,.eax=r->ax,.ebx=r->bx,.ecx=r->cx,.edx=r->dx,.edi=r->di};
    assert(xddx_bios_request(&call,bytes));assert(l->deadline_ms>g_ticks);
    for(unsigned i=0;i<4;i++)assert(ledger[l->handles[i]].generation==l->generations[i] && ledger[l->handles[i]].state==RS_ACTIVE);
    if(++bios_calls==fail_bios)return -5;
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
    ledger_count=1;bios_calls=map_calls=revoke_calls=0;fail_claim=fail_map=fail_bios=fail_release=UINT32_MAX;
    struct fb_device f=initial();current_fb=f;ledger[0]=(struct resource){RES_MMIO,f.phys,f.phys+f.size,"fbdev",42,RS_QUIESCING,false};
    memset(&g_boot,0,sizeof(g_boot));g_boot.display.tag=CBI_DISPLAY_TAG;g_boot.display.vram_bytes=16u<<20;
    g_boot.display.mode_count=9;
    for(unsigned i=0;i<9;i++)g_boot.display.modes[i]=(struct ciuki_boot_display_mode){(uint16_t)(0x100+i),
        (uint16_t)(i/3==0?640:i/3==1?800:1024),(uint16_t)(i/3==0?480:i/3==1?600:768),
        (uint16_t)(i%3==0?8:i%3==1?16:32),(uint16_t)((i/3==0?640:i/3==1?800:1024)*(i%3==0?1:i%3==1?2:4)),1,0};
    init_model(&card_model,0x8c2e,true);g_ticks=0;
}
static void all_released(void)
{for(unsigned i=1;i<ledger_count;i++)assert(ledger[i].state==RS_RELEASED);}
int main(void)
{
    setvbuf(stdout,NULL,_IONBF,0);reset_platform();struct fb_device f=initial();
    assert(savage_display_supported(&f,0x111));assert(!savage_display_prepare(&f,0x111));
    assert(!savage_display_begin(0x111));struct display_lfb lfb;
    assert(!savage_display_lfb(&lfb) && lfb.width==640 && lfb.bpp==16 && lfb.pitch==1280);
    assert(!savage_display_set_mode(0x105));assert(!savage_display_lfb(&lfb) && lfb.bpp==32 && lfb.width==800);
    assert(!savage_display_end());savage_display_complete(true);all_released();assert(revoke_calls>=4);
    puts("Runtime Savage DDX: resource-backed ScreenInit/SwitchMode/VT restore, BIOS enumeration and 16/32-bpp LFB PASS");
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
    puts("Runtime Savage DDX: partial claims/maps, firmware failure and release quarantine PASS");
    reset_platform();for(unsigned i=0;i<allocation_count;i++)free(allocations[i]);return 0;
}
