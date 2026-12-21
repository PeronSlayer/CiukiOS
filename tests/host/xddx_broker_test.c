/* Production borrowed broker transaction; canonical INT10 transport modeled. */
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <ciuki/kernel.h>
#include <ciuki/v86.h>
#include <ciuki/sync.h>
#include <ciuki/mm.h>
#include <ciuki/vga_ports.h>
#include "src/kernel/drivers/video/xddx/include/bios.h"
#include "src/kernel/drivers/video/xddx/include/ddc_broker.h"
struct task *g_current;
static struct task *vm_thread=(void *)2;
static struct kmutex request_mutex;
static bool initialized=true,fullscreen_video,video_claimed,video_active,video_recovering,disabled,deny_lock;
static unsigned flags=V86_IF,locked,calls,variant,invalidations;
static uint64_t now;
static uint32_t low_pt=0x4000,ddx_budget;
static uint8_t memory[0x100000];
#define P2V(p) ((void *)(memory+(p)))
static void *vm_memory(unsigned segment, uint32_t linear, uint32_t bytes, bool write)
{ assert(!segment && !write); return linear <= sizeof(memory) && bytes <= sizeof(memory) - linear ? memory + linear : NULL; }
#include "xddx_real.inc"
static struct resource ledger[4];
const struct resource *registry_get(unsigned h){return h<4?&ledger[h]:NULL;}
int registry_quarantine(int h,gen_t g){assert(h>=0 && h<4);if(ledger[h].generation!=g)return -EINVAL;ledger[h].state=RS_QUARANTINED;return 0;}
static unsigned read_eflags(void){return flags;}
uint64_t deadline_after_ms(uint32_t ms){return now+ms;}
bool kmutex_lock_until(struct kmutex *m,uint64_t deadline){assert(m==&request_mutex && !locked && deadline>now);if(deny_lock)return false;locked=1;return true;}
void kmutex_unlock(struct kmutex *m){assert(m==&request_mutex && locked);locked=0;}
enum {BIOS_VIDEO};
static bool family_disabled(unsigned family){assert(family==BIOS_VIDEO);return disabled;}
static void quarantine_family(unsigned family,const char *why){assert(family==BIOS_VIDEO && why);disabled=true;}
static void ddx_enter(bool logged,bool lenient){assert(locked && !video_active && !logged && !lenient);video_active=true;}
static void ddx_leave(void){assert(locked && video_active);video_active=false;ddx_budget=0;}
static void ddx_hardware_changed(void){invalidations++;}
static const char *ddx_panel_phase; /* fx-panelbios: the transaction's path for the panel record */
static bool xddx_native_io;
static struct v86 firmware;
static uint64_t firmware_clock_us(void){return now*1000u;}
#include "xddx_meter.inc"
static int ddx_int10(void *ctx,struct xddx_regs *r)
{
    assert(!ctx && locked && video_active && ddx_budget>0 && ddx_budget<=2000);calls++;
    assert(xddx_native_io && video_meter.on);
    assert(ddx_panel_phase && !strcmp(ddx_panel_phase,"savage-ddx"));
    if(variant==1)return -V86_ETIMEDOUT;
    if(variant==2)ledger[3].generation++;
    uint8_t *p=P2V((uint32_t)r->es*16+r->di);
    if(r->ax==0x4f00){
        uint32_t far=variant==3?0xfffffff0:0xc0002000;
        memcpy(p+14,&far,4);uint16_t modes[]={0x101,0x111,0xffff};
        memcpy(memory+0xc2000,modes,sizeof(modes));
        if(variant==4)memset(memory+0xc2000,0,514);
    }
    if(r->ax==0x4f09)assert(p[0]==7 && p[1]==11 && p[2]==19);
    r->ax=0x004f;return 0;
}
#include "xddx_broker.inc"
static struct xddx_bios_lease lease;
static struct xddx_services services;
static void reset(void)
{
    assert(!locked && !video_active);g_current=(void *)1;disabled=deny_lock=false;
    fullscreen_video=video_claimed=video_recovering=false;calls=variant=invalidations=0;flags=V86_IF;now=10;
    const uint32_t start[]={CIUKI_VGA_MONO_FIRST,CIUKI_VGA_COLOR_FIRST,0xa0000,0xe1000000};
    const uint32_t end[]={CIUKI_VGA_MONO_END,CIUKI_VGA_COLOR_END,0xc0000,0xe1080000};
    for(unsigned i=0;i<4;i++){
        ledger[i]=(struct resource){i<2?RES_PORT:RES_MMIO,start[i],end[i],"ddx",42+i,RS_ACTIVE,false};
        lease.handles[i]=(int)i;lease.generations[i]=42+i;
    }
    lease.deadline_ms=deadline_after_ms(4500);memset(memory,0,sizeof(memory));
    for(unsigned i=0;i<256;i++)((uint32_t *)P2V(low_pt))[i]=1;
    biosvm_xddx_services(&lease,&services);
}
int main(void)
{
    reset();uint8_t info[XDDX_VBE_INFO_BYTES];struct xddx_regs r={.num=0x10,.ax=0x4f00};
    assert(!services.int10_data(services.ctx,&r,info,sizeof(info)) && r.ax==0x4f && !r.es);
    uint16_t id;memcpy(&id,info+512,2);assert(id==0x101);uint32_t far;memcpy(&far,info+14,4);assert(!far);
    assert(calls==1 && !disabled && !video_active && !locked && invalidations==1);
    assert(!xddx_native_io && !video_meter.on);
    r=(struct xddx_regs){.num=0x10,.ax=0x4f09,.cx=1};uint8_t palette[]={7,11,19,0};
    assert(!services.int10_data(services.ctx,&r,palette,sizeof(palette)));
    /* fx-q3native: xf86-video-savage SavageGetBIOSModes, verbatim register
     * reuse. 4F01h returns the broker scratch offset in DI; the following
     * 4F14h/0201h refresh query (no SavageClearVM86Regs) must execute. */
    uint8_t mode_info[256];r=(struct xddx_regs){.num=0x10,.ax=0x4f01,.cx=0x112,.es=0x1000};
    assert(!services.int10_data(services.ctx,&r,mode_info,sizeof(mode_info)) && r.di==0x800 && !r.es);
    unsigned before=calls;r.ax=0x4f14;r.bx=0x0201;r.cx=0x112;r.dx=0;
    assert(!services.int10(services.ctx,&r) && calls==before+1 && !disabled);
    r=(struct xddx_regs){.num=0x10,.ax=0x83};assert(!services.int10(services.ctx,&r) && calls==before+2);
    for(unsigned fault=0;fault<9;fault++){
        reset();r=(struct xddx_regs){.num=0x10,.ax=0x4f14,.bx=1,.cx=0x111};
        switch(fault){case 0:lease.generations[1]++;break;case 1:ledger[0].state=RS_QUIESCING;break;
        case 2:lease.deadline_ms=now;break;case 3:lease.deadline_ms=now+5001;break;case 4:deny_lock=true;break;
        case 5:flags=0;break;case 6:fullscreen_video=true;break;case 7:disabled=true;break;case 8:r.ax=0x4f99;break;}
        assert(services.int10(services.ctx,&r)<0 && !calls && !locked && !video_active);
    }
    for(unsigned fault=1;fault<=4;fault++){
        reset();variant=fault;r=(struct xddx_regs){.num=0x10,.ax=0x4f00};
        /* Generation mutation is observed and contained after execution. */
        assert(services.int10_data(services.ctx,&r,info,sizeof(info))<0);
        assert(calls==1 && disabled);for(unsigned i=0;i<4;i++)assert(ledger[i].state==(fault==2 && i==3?RS_ACTIVE:RS_QUARANTINED));
        assert(!video_active && !locked);
    }
    reset();assert(!biosvm_xddx_quarantine(&lease) && disabled);
    reset();biosvm_xddx_ddc_services(&lease,&services);
    uint32_t linear=0;
    uint8_t *page=services.real_alloc(services.ctx,1,&linear);
    assert(page && linear==BIOSVM_VIDEO_STATE && ddx_pages);
    assert(services.real_view(services.ctx,linear)==page);
    assert(services.real_view(services.ctx,linear+4095)==page+4095);
    assert(!services.real_view(services.ctx,linear+4096) && !services.real_view(services.ctx,0xc0000));
    r=(struct xddx_regs){.num=0x10,.ax=0x4f00,.es=(uint16_t)(linear>>4)};
    assert(!services.int10(services.ctx,&r) && r.ax==0x4f && r.es==linear>>4 && calls==1);
    memcpy(&far,page+14,4);assert(!far); /* normalized broker scrubbed the mode-list pointer */
    r=(struct xddx_regs){.num=0x10,.ax=0x4f15};
    assert(!services.int10(services.ctx,&r) && r.ax==0x4f && calls==2);
    r=(struct xddx_regs){.num=0x10,.ax=0x4f02};
    assert(services.int10(services.ctx,&r)==-EINVAL && calls==2);
    r=(struct xddx_regs){.num=0x10,.ax=0x4f00,.es=(uint16_t)(linear>>4),.di=1};
    assert(services.int10(services.ctx,&r)==-EINVAL && calls==2);
    services.real_free(services.ctx,page,1);assert(!ddx_pages);
    assert(!services.real_view(services.ctx,linear));
    puts("Shared canonical firmware broker: exact leases, queue/transaction deadlines, scratch/palette, sanitized far pointers and executed-error quarantine PASS");
}
