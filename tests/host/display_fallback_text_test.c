/* Production BIOS text transaction with firmware/scheduler boundaries only. */
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <ciuki/biosvm.h>
#include <ciuki/boot_info.h>
#include <ciuki/sync.h>
#include <ciuki/v86.h>
#include <ciuki/kernel.h>
static struct ciuki_boot_info g_test_boot;
#define g_boot g_test_boot
static void *g_current=(void *)1,*vm_thread=(void *)2;
static struct kmutex request_mutex;
static struct { int (*io)(void *,uint16_t,unsigned,bool,uint32_t *); unsigned max_call_ms; } firmware;
static uint32_t table[1024],low_pt=1;
#define P2V(p) ((void *)(assert((p)==low_pt),table))
#define PAGE_SIZE 4096u
#define PTE_P 1u
#define PTE_W 2u
#define PTE_U 4u
#define PTE_PCD 16u
#define PTE_PWT 8u
#define BIOS_VIDEO 2
static bool fullscreen_video,video_recovering,video_active,disabled;
static unsigned flags=V86_IF,calls,locked,init_calls,finish_calls;
static int init_error,owner_error,claim_error,set_error,get_error,finish_error;
static uint64_t ticks,set_ticks=1;
static unsigned readback=0x5003,readback_page;
static unsigned read_eflags(void) { return flags; }
static bool family_disabled(unsigned family) { assert(family==BIOS_VIDEO); return disabled; }
static bool drivers_input_firmware(void) { return true; }
int biosvm_init_for(bool enabled) { assert(enabled); init_calls++; return init_error; }
void kmutex_lock(struct kmutex *m) { assert(m==&request_mutex && !locked);locked=1; }
void kmutex_unlock(struct kmutex *m) { assert(m==&request_mutex && locked);locked=0; }
static unsigned hardware_changes;
static void ddx_hardware_changed(void) { assert(locked && video_active);hardware_changes++; } /* fx-vesaddx: the VESA driver forgets its screen */
static int video_owner(const char *call) { assert(locked && !strcmp(call,"text"));return owner_error; }
static int claim_video(void) { assert(locked);return claim_error; }
static int video_io(void *a,uint16_t p,unsigned w,bool wr,uint32_t *v)
{ (void)a;(void)p;(void)w;(void)wr;(void)v;return 0; }
uint64_t deadline_after_ms(uint32_t ms) { return ticks+ms; }
bool deadline_passed(uint64_t end) { return ticks>=end; }
static int submit(struct biosvm_regs *r,uint32_t ms,unsigned spare)
{
    assert(locked && video_active && firmware.io==video_io && firmware.max_call_ms==2000 && !spare);
    for(unsigned p=0xa0000;p<0xc0000;p+=PAGE_SIZE) assert(table[p>>12]&PTE_P);
    assert(r->interrupt==0x10); calls++;
    if(calls==1) { assert(r->eax==3 && ms==2000); ticks+=set_ticks;return set_error; }
    assert(r->eax==0x0f00 && ms==1999);r->eax=readback;r->ebx=readback_page<<8;return get_error;
}
static int video_finish(int error,bool recovering)
{
    assert(locked && !video_active && !firmware.io && !firmware.max_call_ms && recovering==video_recovering);
    for(unsigned p=0xa0000;p<0xc0000;p+=PAGE_SIZE) assert(!table[p>>12]);
    finish_calls++;return finish_error ? finish_error : error;
}
#include "display_fallback_text.inc"
static void reset(void)
{
    g_boot.flags=CBI_F_VBE_CTRL_VALID;g_boot.vbe_ctrl[10]=0; g_current=(void *)1;
    flags=V86_IF;fullscreen_video=video_recovering=disabled=false;
    init_error=owner_error=claim_error=set_error=get_error=finish_error=0;
    calls=init_calls=finish_calls=hardware_changes=0;ticks=0;set_ticks=1;readback=0x5003;readback_page=0;
}
int main(void)
{
    reset();assert(!biosvm_video_text() && calls==2 && finish_calls==1 && !locked && hardware_changes==1);
    reset();video_recovering=true;assert(!biosvm_video_text() && calls==2);
    reset();g_boot.vbe_ctrl[10]=2;assert(biosvm_video_text()==-EOPNOTSUPP && !init_calls && !calls);
    reset();g_boot.flags=0;assert(biosvm_video_text()==-EOPNOTSUPP && !init_calls);
    reset();g_current=vm_thread;assert(biosvm_video_text()==-EINVAL && !init_calls);
    reset();g_current=NULL;assert(biosvm_video_text()==-EINVAL && !init_calls);
    reset();flags=0;assert(biosvm_video_text()==-EINVAL && !init_calls);
    reset();init_error=-EIO;assert(biosvm_video_text()==-EIO && !calls);
    reset();disabled=true;assert(biosvm_video_text()==-V86_EIO && !calls && !finish_calls);
    reset();fullscreen_video=true;assert(biosvm_video_text()==-V86_EIO && !calls);
    reset();owner_error=-EBUSY;assert(biosvm_video_text()==-EBUSY && !calls);
    reset();claim_error=-EBUSY;assert(biosvm_video_text()==-EBUSY && !calls && !hardware_changes);
    reset();set_error=-EIO;assert(biosvm_video_text()==-EIO && calls==1 && finish_calls==1);
    reset();set_ticks=2000;assert(biosvm_video_text()==-V86_ETIMEDOUT && calls==1 && finish_calls==1);
    reset();get_error=-EIO;assert(biosvm_video_text()==-EIO && calls==2 && finish_calls==1);
    reset();readback=0x5007;assert(biosvm_video_text()==-V86_EIO && finish_calls==1);
    reset();readback=0x2803;assert(biosvm_video_text()==-V86_EIO && finish_calls==1);
    reset();readback_page=1;assert(biosvm_video_text()==-V86_EIO && finish_calls==1);
    reset();finish_error=-EIO;assert(biosvm_video_text()==-EIO && finish_calls==1);
    assert(!locked);puts("PASS production VGA text: ownership, compatibility, mode/columns readback, deadline, family quarantine and mapping cleanup");
}
