/* Production firmware reset broker with strict generation/lease boundaries.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <ciuki/kernel.h>
#include <ciuki/biosvm.h>
#include <ciuki/registry.h>
#include <ciuki/sync.h>
#include <ciuki/vga_ports.h>
#include <ciuki/v86.h>
struct task *g_current;
static struct task *vm_thread=(struct task *)2;
static struct kmutex request_mutex;
static unsigned locked,flags=V86_IF;
static bool refuse_lock,stall_after_reset;
static unsigned read_eflags(void) { return flags; }
void kmutex_lock(struct kmutex *m) { assert(m==&request_mutex && !locked);locked=1; }
void kmutex_unlock(struct kmutex *m) { assert(m==&request_mutex && locked);locked=0; }
uint64_t deadline_after_ms(uint32_t ms) { return ms; }
bool kmutex_lock_until(struct kmutex *m,uint64_t deadline)
{ assert(deadline==2000);if(refuse_lock)return false;kmutex_lock(m);return true; }
void klog(const char *fmt,...) { (void)fmt; }
static bool drivers_input_firmware(void) { return true; }
int biosvm_init_for(bool input) { assert(input); return 0; }
enum bios_family { BIOS_INPUT, BIOS_APM, BIOS_VIDEO };
static bool quarantined,synthetic,fullscreen_video,video_active,request_pending,video_claimed,video_recovering;
static bool family_quarantined[3];
static bool video_resetting;
static unsigned video_recoveries;
#define VIDEO_RECOVERIES 2u
static uint32_t continuation,low_pt=1,table[1024];
#define PAGE_SIZE 4096u
#define P2V(p) ((void *)(assert((p)==low_pt),table))
static struct { void *io; unsigned state; } firmware;
static struct { int handle; gen_t generation; } video_leases[4];
static unsigned video_lease_count;
static unsigned video_bar_count; /* fx-e500vid: release_video clears the adapter I/O BAR leases */
/* fx-e500vid round 2: and the unclaimed-port leases and the BIOS's card. */
static unsigned video_free_count;
static struct { uint8_t bus, dev, fn; bool valid; } video_card;
static struct resource resources[16];
static const char *offers[16];
static unsigned slots,next_generation,offer_count,reset_calls;
static int callback_error;
static bool keep_access;
const struct resource *registry_get(unsigned h) { return h<slots ? &resources[h] : NULL; }
int registry_claim(enum res_type type,uint32_t start,uint32_t end,const char *owner,bool share)
{
    assert(!share);
    for (unsigned i=0;i<slots;i++) {
        struct resource *r=&resources[i];
        if (r->state==RS_RELEASED || r->type!=type || start>=r->end || end<=r->start) continue;
        if (r->type==type && r->start==start && r->end==end && r->state==RS_QUARANTINED &&
            offers[i] && !strcmp(offers[i],owner)) {
            offers[i]=NULL; r->generation=++next_generation; r->owner=owner; r->state=RS_CLAIMED;
            return (int)i;
        }
        return -EBUSY;
    }
    assert(slots<16);
    unsigned h=slots++;
    resources[h]=(struct resource){type,start,end,owner,++next_generation,RS_CLAIMED,false};
    return (int)h;
}
int registry_activate(int h,gen_t g)
{
    if (h<0 || (unsigned)h>=slots || resources[h].generation!=g || resources[h].state!=RS_CLAIMED) return -EINVAL;
    resources[h].state=RS_ACTIVE;return 0;
}
int registry_quarantine(int h,gen_t g)
{
    if (h<0 || (unsigned)h>=slots || resources[h].generation!=g || resources[h].state==RS_RELEASED) return -EINVAL;
    resources[h].state=RS_QUARANTINED;offers[h]=NULL;return 0;
}
int registry_offer_takeover(int h,gen_t g,const char *successor,registry_idle_proof_fn proof)
{
    assert(locked && !continuation && !video_active && !firmware.io && !request_pending);
    if (registry_quarantine(h,g)) return -EINVAL;
    if (!proof(h,g)) return -EFAULT;
    offers[h]=successor;offer_count++;return 0;
}
int registry_quiesce(int h,gen_t g,registry_idle_proof_fn proof)
{
    if (h<0 || (unsigned)h>=slots || resources[h].generation!=g || resources[h].state!=RS_ACTIVE) return -EINVAL;
    resources[h].state=RS_QUIESCING;return proof(h,g) ? 0 : -EIO;
}
int registry_release(int h,gen_t g)
{
    if (h<0 || (unsigned)h>=slots || resources[h].generation!=g || resources[h].state!=RS_QUIESCING) return -EINVAL;
    resources[h].state=RS_RELEASED;return 0;
}
#include "biosvm_video_family.inc"
static void quarantine_family(unsigned f,const char *why)
{
    (void)why;family_quarantined[f]=true;
    for (unsigned i=0;i<video_lease_count;i++) registry_quarantine(video_leases[i].handle,video_leases[i].generation);
}
static unsigned hardware_changes;
static void ddx_hardware_changed(void) { hardware_changes++; } /* fx-vesaddx: the reset reprogrammed the adapter behind the VESA driver */
#include "biosvm_video_reset.inc"
static unsigned fullscreen_ends;
int biosvm_video_fullscreen_end(uint16_t mode, uint8_t info[256])
{
    assert(!locked && fullscreen_video && mode==0x114);
    fullscreen_ends++;
    memset(info,0,256);
    fullscreen_video=false;
    kmutex_lock(&request_mutex);
    int e=release_video();
    kmutex_unlock(&request_mutex);
    return e;
}
#include "biosvm_video_handoff.inc"
static int reset_device(void)
{
    assert(!locked && video_resetting && video_reset_idle(0,0));reset_calls++;
    assert(family_disabled(BIOS_VIDEO) && !family_disabled(BIOS_INPUT));
    assert(biosvm_video_reset("savage-vga",reset_device,NULL)==-EBUSY);
    int h=registry_claim(RES_PORT,CIUKI_VGA_COLOR_FIRST,CIUKI_VGA_COLOR_END,"savage-vga",false);
    assert(h>=0);gen_t g=registry_get(h)->generation;
    assert(!registry_activate(h,g));
    if (!keep_access) { assert(!registry_quiesce(h,g,video_reset_idle));assert(!registry_release(h,g)); }
    if(stall_after_reset)refuse_lock=true;
    return callback_error;
}
static void fixture(bool disabled)
{
    assert(!locked);g_current=(struct task *)1;flags=V86_IF;
    quarantined=synthetic=fullscreen_video=video_active=request_pending=video_recovering=video_resetting=false;
    memset(family_quarantined,0,sizeof(family_quarantined));
    family_quarantined[BIOS_VIDEO]=disabled;continuation=0;firmware.io=NULL;firmware.state=V86_IDLE;
    memset(table,0,sizeof(table));memset(resources,0,sizeof(resources));memset(offers,0,sizeof(offers));
    slots=0;next_generation=40;video_hardware_resets=video_recoveries=0;
    reset_calls=offer_count=0;callback_error=0;keep_access=refuse_lock=stall_after_reset=false;
    video_lease_count=3;video_claimed=true;locked=1;
    const uint32_t first[]={CIUKI_VGA_MONO_FIRST,CIUKI_VGA_COLOR_FIRST,0xA0000};
    const uint32_t end[]={CIUKI_VGA_MONO_END,CIUKI_VGA_COLOR_END,0xC0000};
    for(unsigned i=0;i<3;i++) {
        int h=registry_claim(i==2 ? RES_MMIO : RES_PORT,first[i],end[i],"firmware-video",false);
        video_leases[i].handle=h;video_leases[i].generation=registry_get(h)->generation;
        assert(!registry_activate(h,video_leases[i].generation));
        if(disabled)assert(!registry_quarantine(h,video_leases[i].generation));
    }
    locked=0;
}
int main(void)
{
    fixture(false);video_bar_count=1;video_free_count=2;video_card.valid=true;
    assert(!biosvm_video_handoff_finish(0x114) && !locked && !video_claimed && !video_lease_count && !video_bar_count &&
           !video_free_count && !video_card.valid);
    for(unsigned i=0;i<3;i++)assert(resources[i].state==RS_RELEASED);
    assert(!biosvm_video_handoff_finish(0x114)); /* aborted entry with no broker claims */
    for(unsigned fault=0;fault<4;fault++) {
        fixture(false);
        if(fault==0)video_active=true;
        if(fault==1)request_pending=true;
        if(fault==2)firmware.io=(void *)1;
        if(fault==3)family_quarantined[BIOS_VIDEO]=true;
        assert(biosvm_video_handoff_finish(0x114)==-V86_EIO && !locked && video_lease_count==3);
        for(unsigned i=0;i<3;i++)assert(resources[i].state==RS_ACTIVE);
    }
    fixture(false);fullscreen_video=true;fullscreen_ends=0;
    assert(!biosvm_video_handoff_finish(0x114) && fullscreen_ends==1 && !fullscreen_video && !video_claimed);
    puts("PASS KMS broker handoff: aborted entry releases VGA claims; live/disabled broker retains them; active session ends before return");
    fixture(true);gen_t old=video_leases[1].generation;
    hardware_changes=0;
    assert(!biosvm_video_reset("savage-vga",reset_device,NULL));
    assert(hardware_changes==1); /* the driver must start from a fresh ScreenInit */
    assert(!family_disabled(BIOS_VIDEO) && video_recovering && reset_calls==1 && offer_count>=3);
    assert(video_leases[1].generation!=old);
    locked=1;assert(!video_finish(0,true));locked=0;
    assert(!video_claimed && !video_lease_count && !video_recovering);
    puts("PASS quarantined firmware: stopped CPU handoff, fresh generations, complete readback then release");
    fixture(true);callback_error=-EIO;
    assert(biosvm_video_reset("savage-vga",reset_device,NULL)==-EIO && family_disabled(BIOS_VIDEO) && !video_recovering);
    for(unsigned i=0;i<3;i++)assert(registry_get(video_leases[i].handle)->state==RS_QUARANTINED);
    fixture(false);callback_error=-EIO;
    assert(biosvm_video_reset("savage-vga",reset_device,NULL)==-EIO && !family_disabled(BIOS_VIDEO) && !video_lease_count);
    puts("PASS failed reset retains firmware quarantine; healthy stopped firmware remains available for text");
    for(unsigned fault=0;fault<9;fault++) {
        fixture(true);
        switch(fault) {
        case 0:continuation=1;break;case 1:request_pending=true;break;
        case 2:video_active=true;break;case 3:firmware.io=(void *)1;break;
        case 4:table[0xa0000>>12]=1;break;case 5:quarantined=true;break;
        case 6:fullscreen_video=true;break;case 7:synthetic=true;break;
        case 8:resources[1].generation++;break;
        }
        assert(biosvm_video_reset("savage-vga",reset_device,NULL)<0 && !reset_calls && !offer_count && !locked);
    }
    fixture(true);keep_access=true;
    bool reset_done=false;
    assert(biosvm_video_reset("savage-vga",reset_device,&reset_done)<0 && reset_done &&
        !video_recovering && family_disabled(BIOS_VIDEO));
    fixture(true);refuse_lock=true;reset_done=true;
    assert(biosvm_video_reset("savage-vga",reset_device,&reset_done)==-V86_ETIMEDOUT && !reset_done && !reset_calls);
    fixture(true);stall_after_reset=true;
    assert(biosvm_video_reset("savage-vga",reset_device,&reset_done)==-V86_ETIMEDOUT && reset_done &&
        video_resetting && !locked && !video_recovering);
    fixture(true);video_hardware_resets=2;
    assert(biosvm_video_reset("savage-vga",reset_device,NULL)==-EAGAIN && !reset_calls);
    fixture(true);assert(!biosvm_video_reset("savage-vga",reset_device,NULL));
    locked=1;assert(video_finish(-EIO,true)==-EIO);locked=0;
    assert(family_disabled(BIOS_VIDEO) && !video_recovering);
    puts("PASS live/stale/shared-corrupt/retained-access refusal, finite budget and failed readback quarantine");
}
