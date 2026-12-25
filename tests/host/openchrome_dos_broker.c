/* Production BIOS broker, VESA DDX and registry from the V86 harness.
 * Its CPU/BIOS/scheduler are modeled. No alternate handback state machine.
 * SPDX-License-Identifier: GPL-2.0-only */
#define main chrome_bios_regression_main
#include "v86_test.c"
#undef main
#include <assert.h>
#include "openchrome_dos_broker.h"
static struct resource boot_resources[64];
static unsigned boot_resource_count;
static bool refuse_session_claim;
void chrome_bios_refuse_session_claim(void) { refuse_session_claim=true; }

void chrome_bios_init(unsigned bpp)
{
    video_fixture();
    /* Native input needs neither firmware IRQ reservation. Keep one actual
     * registry for the DDX and broker, initialized before either claims it. */
    registry_init();
    g_boot.input_policy=CBI_INPUT_NATIVE;
    g_boot.flags &= ~(CBI_F_INPUT_FORCED|CBI_F_INPUT_DETECTED|CBI_F_SAFE_MODE);
    /* fx-chromerec Part 8: the same VGA-compatible VBE controller record
     * the display side boots with (chrome_display_bind), so the last-resort
     * text console (biosvm_video_text) runs as on the hardware. */
    g_boot.flags |= CBI_F_VBE_CTRL_VALID;
    g_boot.vbe_mode=bpp==16?0x111:0x112;
    video_current_mode=g_boot.vbe_mode;
    boot_resource_count=registry_count();
    assert(boot_resource_count<=ARRAY_SIZE(boot_resources));
    memcpy(boot_resources,res,boot_resource_count*sizeof(*res));
    assert(!failures);
}
unsigned chrome_bios_calls(void) { return video_call_count; }
unsigned chrome_bios_leases(void) { return video_lease_count; }
int chrome_bios_prepare(void) { return biosvm_video_prepare(); }
int chrome_bios_begin_info(bool owner_live,uint16_t mode,uint8_t info[256])
{
    fake_accel_live=owner_live;
    unsigned restores=video_state.restores;
    int error=biosvm_video_fullscreen_begin(mode,info);
    if(!error) {
        assert(fullscreen_video && video_claimed && video_current_mode==mode);
        /* Integration's DOS handover releases the initialized VESA screen
         * without restoring the desktop just before the guest overwrites
         * it. Suspend still owns the original LeaveVT restore path. */
        struct vesa_ddx_status status;vesa_ddx_status(&status);
        assert(ddx_ran(VESA_DDX_SCREENINIT) && status.state==VESA_DDX_AWAY);
        assert(!ddx_ran(VESA_DDX_LEAVEVT) && video_state.restores==restores);
        assert(!video_active && !firmware.io);
    }
    assert(!failures);
    return error;
}
int chrome_bios_begin(bool owner_live,uint16_t mode)
{ return chrome_bios_begin_info(owner_live,mode,NULL); }
int chrome_bios_end_info(uint16_t mode,uint8_t info[256])
{
    int error=biosvm_video_fullscreen_end(mode,info);
    if(!error) {
        assert(!fullscreen_video && !video_claimed && !video_lease_count);
        assert(video_current_mode==g_boot.vbe_mode && ddx_ran(VESA_DDX_ENTERVT));
        assert((info[18]|(unsigned)info[19]<<8)==640 &&
               (info[20]|(unsigned)info[21]<<8)==480);
    }
    assert(!failures);
    return error;
}
int chrome_bios_end(void)
{ uint8_t info[256];return chrome_bios_end_info(g_boot.vbe_mode,info); }
int chrome_bios_switch(uint16_t mode,uint8_t info[256])
{ fake_accel_live=false;return biosvm_video_switch(mode,info); }
/* fx-chromerec Part 8: the held session's text step and its VGA guard
 * reach the production broker, and its BIOS video family state is read. */
int chrome_bios_text(void) { fake_accel_live=false;return biosvm_video_text(); }
bool chrome_bios_vga_free(void) { return biosvm_video_vga_free(); }
bool chrome_bios_video_quarantined(void) { return family_disabled(BIOS_VIDEO); }
void chrome_bios_finish(void)
{
    assert(!fullscreen_video && !video_claimed && !video_lease_count);
    if(ddx_opened)vesa_ddx_shutdown();
    assert(!ddx_pages && !failures);
    assert(!memcmp(boot_resources,res,boot_resource_count*sizeof(*res)));
}
struct resource *chrome_bios_registry_entries(void) { return res; }
unsigned chrome_bios_registry_count(void) { return registry_count(); }
int chrome_bios_registry_claim(enum res_type t,uint32_t a,uint32_t b,const char *name,bool share)
{
    if (refuse_session_claim && !strcmp(name,"unichrome-dos-session")) {
        refuse_session_claim=false;return -ENOMEM;
    }
    return registry_claim(t,a,b,name,share);
}
int chrome_bios_registry_claim_reserved(int h,gen_t g,const char *name)
{ return registry_claim_reserved(h,g,name); }
int chrome_bios_registry_activate(int h,gen_t g) { return registry_activate(h,g); }
int chrome_bios_registry_quiesce_cancel(int h,gen_t g) { return registry_quiesce_cancel(h,g); }
int chrome_bios_registry_quiesce(int h,gen_t g,registry_idle_proof_fn proof)
{ return registry_quiesce(h,g,proof); }
int chrome_bios_registry_release(int h,gen_t g) { return registry_release(h,g); }
int chrome_bios_registry_quarantine(int h,gen_t g) { return registry_quarantine(h,g); }
bool chrome_bios_registry_valid(int h,gen_t g) { return registry_valid(h,g); }
