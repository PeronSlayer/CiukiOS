/* Physical transport seams. The production state machine is included below. */
#include "../../src/kernel/arch/vga_io.h"
#include <ciuki/display.h>
#include <ciuki/bootlog.h>
#include <ciuki/biosvm.h>
bool dosvm_fullscreen_owner_active(void);
static uint8_t fs_bitmap[8193];
static cvga_state fs_card;
static bool fs_ports,fs_display,fs_refuse;
static bool fs_stuck_blank;
static unsigned fs_begins,fs_ends;
static uint16_t fs_current_mode;
static unsigned fs_mode_sets,fs_mode_busy,fs_begin_busy;
static int fs_mode_error;
static int fs_end_result;
static unsigned fs_exit_stage;
static bool fs_return_order;
static unsigned fs_watchdog_returns;
static struct dosvm *fs_expected_owner;
static uint32_t fs_expected_ptes[32];
static const char *fs_fail_checkpoint;
static void (*fs_checkpoint_hook)(const char *);
static unsigned fs_checkpoints;
static bool fs_test_checkpoint_pin;
static unsigned fs_recovery_ms;
static unsigned fs_end_sleeps; /* fx-22: safe points inside the native restore */
static bool fs_vbe_available;
static unsigned fs_dac_bits=8;
/* fx-e500dos: the firmware's DAC as on the Armada E500 trial (upd13r boot
 * 152): fs_vbe_dac_reset returns it to 6 bits at every VBE mode set (VBE
 * 3.0 p. 26, biosvm.c fullscreen_set_mode); fs_dac_fixed answers 4F08h with
 * the next lower width it has, 6 (VBE 3.0 Function 08h, p. 53). fs_lfb_bytes
 * is the BIOS's TotalMemory figure when it differs from the aperture
 * (8323072 = 127 x 64 KiB on the E500's 8 MiB Rage Mobility). */
static bool fs_vbe_dac_reset,fs_dac_fixed;
/* fx-e500dos round 2 (review F2): fs_dac_set_refused refuses the 4F08h set
 * (BL=00) and still answers the get (BL=01). fs_dac_display_model makes
 * display_fullscreen_dac_bits() answer what display.c knows rather than the
 * card's width: 6 after a VBE mode set (biosvm's VBE reset rule), then the
 * BH of each 004Fh answer to 4F08h (display.c display_fullscreen_vbe). */
static bool fs_dac_set_refused,fs_dac_display_model;
static unsigned fs_dac_recorded=6;
static unsigned fs_lfb_bytes;
static unsigned fs_palette_writes;
static unsigned fs_mask_writes;
static uint8_t fs_palette_bytes[256*3];
static void (*fs_dac_hook)(void);
unsigned display_fullscreen_dac_bits(void) { CHECK(fs_display); return fs_dac_display_model ? fs_dac_recorded : fs_dac_bits; }
static uint8_t fs_linear[DOS_VBE_BYTES];
static unsigned fs_linear_writes;
static unsigned fs_linear_bytes;
static int fs_linear_error;
static bool fs_direct_available;
static bool fs_banked_available;
static uint32_t fs_direct_phys,fs_direct_cache;
static unsigned fs_direct_bad;
/* Codex review of 1bb063bd0, P1: a provider alias outside P2V, as for the
 * T23's framebuffer BAR at E8000000h (P2V covers only RAM). */
static uint8_t *fs_direct_mmio;
bool vmm_cache_alias_ok(uint32_t physical,uint32_t bytes,uint32_t cache)
{ return physical==fs_direct_phys && bytes<=DOS_VBE_BYTES && cache==fs_direct_cache && fs_direct_bad!=5; }
void framebuffer_write_drain(void) {}
int display_fullscreen_lfb(struct display_lfb *out)
{
    if (!fs_direct_available && !fs_banked_available) return -EOPNOTSUPP;
    const struct dos_video_mode *m=dos_video_mode(fs_expected_owner->vbe_mode);
    CHECK(fs_display && m);
    *out=(struct display_lfb){.physical=fs_direct_phys,.mapped=fs_direct_mmio ? fs_direct_mmio : P2V(fs_direct_phys),
        .bytes=fs_direct_bad==1 ? PAGE_SIZE : fs_lfb_bytes ? fs_lfb_bytes : DOS_VBE_BYTES,.width=m->width,
        .height=m->height,.pitch=m->pitch,.bpp=m->bpp,.cache_flags=fs_direct_cache};
    if (g_boot.flags&CBI_F_VBE_CTRL_VALID) for (unsigned i=0;i<g_boot.display.mode_count;i++)
        if (g_boot.display.modes[i].id==m->number && !g_boot.display.modes[i].linear) {
            out->physical=0;out->mapped=NULL;
        }
    if (fs_direct_bad==2) out->pitch++;
    if (fs_direct_bad==3) out->physical++;
    if (fs_direct_bad==4) out->bpp=32;
    if (fs_banked_available) { out->physical=0;out->mapped=NULL; }
    return 0;
}
bool display_fullscreen_supported(uint16_t mode)
{
    const struct dos_video_mode *m=dos_video_mode(mode);
    if (!fs_vbe_available || !m) return false;
    if (g_boot.flags&CBI_F_VBE_CTRL_VALID) {
        struct ciuki_monitor_info panel={.flags=CIUKI_MONITOR_PANEL|CIUKI_MONITOR_PANEL_ACTIVE,
            .native_width=g_boot.panel_width,.native_height=g_boot.panel_height};
        return ciuki_monitor_mode_allows(&panel,m->width,m->height,m->firmware_mode==g_boot.vbe_mode);
    }
    return true;
}
int display_fullscreen_write(uint32_t offset,const void *p,uint32_t bytes)
{
    CHECK(fs_display && offset<=DOS_VBE_BYTES && bytes<=DOS_VBE_BYTES-offset);
    if (fs_linear_error) return fs_linear_error;
    memcpy(fs_linear+offset,p,bytes);
    if (fs_direct_available) memcpy(fs_direct_mmio ? fs_direct_mmio+offset : P2V(fs_direct_phys+offset),p,bytes);
    fs_linear_writes++;fs_linear_bytes+=bytes;return 0;
}
void display_fullscreen_return_request(void) {}
/* T23 c42f556e: storage that does not drain makes a durable checkpoint wait
 * the whole BOOTLOG_SYNC_TIMEOUT_MS and fail with -EAGAIN (display.c,
 * bootlog_sync); a running full screen's record never waits. */
static unsigned fs_checkpoint_wait_ms;
static unsigned fs_entry_requests,fs_records;
void display_fullscreen_entry_request(void) { fs_entry_requests++; }
int display_fullscreen_record(const char *step,int result)
{
    (void)result; fs_records++;
    if (fs_checkpoint_hook) fs_checkpoint_hook(step);
    return 0;
}
int display_fullscreen_checkpoint(const char *step,int result)
{
    if(!strcmp(step,"vga-load") || !strcmp(step,"guest-grant"))
        CHECK(dosvm_fullscreen_owner_active());
    (void)result; fs_checkpoints++;
    if (fs_checkpoint_wait_ms) {
        g_ticks+=fs_checkpoint_wait_ms;
        if (fs_checkpoint_hook) fs_checkpoint_hook(step);
        return -EAGAIN;
    }
    if (!strcmp(step,"watchdog-return")) fs_watchdog_returns++;
    if (fs_return_order && !strcmp(step,"guest-revoke")) {
        CHECK(!fs_exit_stage);fs_exit_stage=1;
    }
    if (fs_return_order && !strcmp(step,"vga-capture")) {
        CHECK(fs_exit_stage==1 && !fs_ports && !fs_expected_owner->fullscreen);
        for (unsigned i=0;i<32;i++) {
            uint32_t pte;as_lookup(&fs_expected_owner->as,0xA0000+i*4096,&pte);
            CHECK((pte&~0x60u)==(fs_expected_ptes[i]&~0x60u));
        }
        fs_exit_stage=2;
    }
    if (fs_test_checkpoint_pin && !strcmp(step,"vm-park"))
        CHECK(dosvm_destroy(dosvm_focused_key(),true)==-EBUSY);
    if (fs_checkpoint_hook) fs_checkpoint_hook(step);
    return fs_fail_checkpoint && !strcmp(step,fs_fail_checkpoint) ? -EIO : 0;
}
uint32_t grants_display_pid(void) { return 10; }
/* fx-war2ret: QEMU's std VGA by default answers Input Status 1 with VR and
 * DE inverted on every read (hw/display/vga.c vga_dumb_retrace); the read
 * still resets the attribute flip-flop. fs_status_reads counts adapter reads. */
static bool fs_dumb_retrace;
static uint8_t fs_st01;
static unsigned fs_status_reads;
/* Optional independent register/DAC bus; never calls the virtual VGA
 * implementation used by the guest shadow. Aperture seams stay separate. */
static uint8_t (*fs_port_in)(uint16_t);
static void (*fs_port_out)(uint16_t,uint8_t);
static uint8_t inb(uint16_t p)
{
    uint8_t byte=fs_port_in ? fs_port_in(p) : cvga_read_port(&fs_card,p,0);
    if (p==0x3BA || p==0x3DA) {
        fs_status_reads++;
        if (fs_dumb_retrace) byte=fs_st01^=9;
    }
    return fs_stuck_blank && p==0x3C5 && fs_card.seq_index==1 ? byte|0x20 : byte;
}
static void outb(uint16_t p,uint8_t b) {
    if (p==0x3C6) fs_mask_writes++;
    if (p==0x3C9) fs_palette_bytes[fs_palette_writes++%sizeof(fs_palette_bytes)]=b;
    if (fs_port_out) fs_port_out(p,b);
    else cvga_write_port(&fs_card,p,b);
    if (p==0x3C9 && fs_dac_hook) fs_dac_hook();
}
void arch_vga_io(bool on) { fs_ports=on; arch_vga_bitmap(fs_bitmap,on); }
/* fx-t30-dosvga: the owner's profile; fs_native selects the filtered one
 * (a native provider's lease), the default is the firmware provider's
 * direct ownership. fs_grant keeps the last grant for the tests. */
static bool fs_native,fs_vbe_passthrough;
static unsigned fs_bios_calls[12],fs_bios_fail,fs_bios_pitch,fs_bios_start,fs_bios_pending;
static uint64_t fs_bios_due;
static unsigned fs_bios_mode_flags=0x049B,fs_bios_crtc_sets,fs_bios_prepares,fs_bios_page_limit;
/* One oversized pitch, followed by an exact, failed or rounded rollback. */
static unsigned fs_bios_pitch_fault;
static unsigned fs_bios_max_clock=135000000;
static bool fs_bios_palette_fail;
static uint8_t fs_bios_crtc[59];
static struct arch_vga_grant fs_grant;
static const char *fs_driver_id; /* "s3savage" arms the sequencer guard */
const char *display_fullscreen_driver_id(void) { return fs_driver_id; }
/* The audited expectation of the direct profile, written out port by port
 * (IBM VGA Technical Reference register addresses), independent of the
 * production table: the owner holds 3BAh, 3C0h-3C2h, 3C4h-3CAh, 3CCh,
 * 3CEh/3CFh and 3DAh; the CRTC pair 3B4h/3B5h, 3D4h/3D5h (review 2: S3
 * CR38h/CR39h), 3C3h (subsystem enable), the undecoded addresses, the
 * parallel port 3BCh-3BFh and every other port stay denied. */
static bool t30_direct_denied(unsigned p)
{
    if (p==0x3BA || p==0x3DA) return false;
    if (p>=0x3C0 && p<=0x3CF) return p==0x3C3 || p==0x3CB || p==0x3CD;
    return true;
}
bool display_fullscreen_native(void) { return fs_display && (fs_native || (!fs_vbe_passthrough && dos_video_mode(fs_current_mode))); }
void arch_vga_grant(const struct arch_vga_grant *g) { fs_grant=*g; fs_ports=g->owner; arch_vga_bitmap_grant(fs_bitmap,g); }
void *vmm_map_mmio(uint32_t p,uint32_t bytes,bool uncached)
{ CHECK(p==0xA0000 && bytes==0x20000 && uncached); return P2V(p); }
/* fx-egavideo round 2: the firmware provider's mode set is the card's own
 * BIOS (biosvm_video_fullscreen_begin / _timing): for a standard VGA mode
 * it programs the IBM parameter-table registers and loads the mode's
 * default DAC through the ports (the planes are not modelled: the aperture
 * seam is separate), as an IBM-compatible VGA BIOS does (IBM VGA
 * Technical Reference, BIOS mode set; SeaVGABIOS vgabios.c vga_set_mode).
 * fs_firmware_panel then applies what a given card's BIOS sets differently
 * (an S3 panel BIOS's timing, for example). A VBE mode keeps the card. */
static void (*fs_firmware_panel)(uint16_t mode);
/* A fixture that writes the model's registers directly in place of the
 * guest's port writes (tweak_mode, copied CRTC tables) states that the
 * guest programmed them: the full-screen entry then loads them over the
 * firmware's mode set like port writes (vga_hardware.h vga_written). */
static void guest_programmed_all(struct dosvm *v)
{
#ifndef EGAVIDEO_BASELINE
    memset(&v->video_written,0xFF,sizeof(v->video_written));
#else
    (void)v;
#endif
}
static unsigned fs_firmware_sets;
/* The BIOS's own port cycles reach whichever adapter the test routes the
 * ports to (fs_port_in/out: an independent bus such as QEMU's std VGA
 * model), without the guest-cycle counters of inb/outb. */
static uint8_t fs_firmware_in(uint16_t p) { return fs_port_in ? fs_port_in(p) : cvga_read_port(&fs_card,p,0); }
static void fs_firmware_out(uint16_t p,uint8_t b) { if (fs_port_out) fs_port_out(p,b); else cvga_write_port(&fs_card,p,b); }
static void fs_firmware_mode_set(uint16_t mode)
{
    const cvga_mode_params *m=cvga_find_mode(mode&0x7F);
    if (!m || (mode&0x7F)>0x13) return;
    static cvga_state table;
    static uint8_t palette[768];
    cvga_init(&table); CHECK(cvga_set_bios_mode(&table,mode&0x7F,1));
    uint16_t c=table.misc&1 ? 0x3D4 : 0x3B4;
    fs_firmware_out(0x3C4,0); fs_firmware_out(0x3C5,1);
    fs_firmware_out(0x3C2,table.misc);
    for (unsigned i=1;i<5;i++) { fs_firmware_out(0x3C4,(uint8_t)i); fs_firmware_out(0x3C5,table.seq[i]); }
    fs_firmware_out(0x3C4,0); fs_firmware_out(0x3C5,3);
    fs_firmware_out(c,0x11); fs_firmware_out(c+1,table.crtc[0x11]&0x7F);
    for (unsigned i=0;i<25;i++) if (i!=0x11) { fs_firmware_out(c,(uint8_t)i); fs_firmware_out(c+1,table.crtc[i]); }
    fs_firmware_out(c,0x11); fs_firmware_out(c+1,table.crtc[0x11]);
    for (unsigned i=0;i<9;i++) { fs_firmware_out(0x3CE,(uint8_t)i); fs_firmware_out(0x3CF,table.gc[i]); }
    (void)fs_firmware_in(c+6);
    for (unsigned i=0;i<21;i++) { fs_firmware_out(0x3C0,(uint8_t)i); fs_firmware_out(0x3C0,table.attr[i]); }
    fs_firmware_out(0x3C0,0x20);
    unsigned count=cvbios_default_palette(m->palette,palette);
    fs_firmware_out(0x3C6,255); fs_firmware_out(0x3C8,0);
    for (unsigned i=0;i<256;i++) for (unsigned k=0;k<3;k++) fs_firmware_out(0x3C9,i<count ? palette[i*3+k] : 0);
    fs_card.dac_mask=255; fs_firmware_sets++;
    if (fs_firmware_panel) fs_firmware_panel(mode&0x7F);
}
int display_fullscreen_begin(uint16_t mode)
{ CHECK(cvga_find_mode(mode) || (fs_vbe_available && dos_video_mode(mode))); fs_begins++;
  if (fs_begin_busy) { fs_begin_busy--; return -EBUSY; }
  if (fs_refuse) return DISPLAY_FULLSCREEN_WINDOWED; CHECK(!fs_display); fs_display=true;fs_current_mode=mode;
  if (fs_vbe_dac_reset && dos_video_mode(mode)) fs_dac_bits=6;
  if (dos_video_mode(mode)) fs_dac_recorded=6;
  fs_card.dac_mask=255; if (!display_fullscreen_native()) fs_firmware_mode_set(mode); return 0; }
int display_fullscreen_set_mode(uint16_t mode)
{
    CHECK(fs_display && (cvga_find_mode(mode) || (fs_vbe_available && dos_video_mode(mode))));
    CHECK(!fs_expected_owner || fs_expected_owner->fullscreen || fs_expected_owner->fullscreen_hold);
    fs_mode_sets++;
    if (fs_mode_busy) { fs_mode_busy--; return -EBUSY; }
    if (!fs_mode_error) { fs_current_mode=mode;fs_card.dac_mask=255; if (!display_fullscreen_native()) fs_firmware_mode_set(mode); }
    if (!fs_mode_error && fs_vbe_dac_reset && dos_video_mode(mode)) fs_dac_bits=6;
    if (!fs_mode_error && dos_video_mode(mode)) fs_dac_recorded=6;
    return fs_mode_error;
}
int display_fullscreen_vbe_prepare(uint16_t mode)
{ fs_native=false;fs_bios_prepares++;return display_fullscreen_set_mode(mode); }
int display_fullscreen_vbe_mode(uint16_t mode,const uint8_t crtc[59])
{ if (crtc) { memcpy(fs_bios_crtc,crtc,59);fs_bios_crtc_sets++; }return display_fullscreen_set_mode(mode); }
static int (*fs_bios_hook)(struct biosvm_regs *); /* register state at the firmware boundary */
/* fx-vbefull: the firmware's ModeInfoBlock (VBE Function 01h). One builder
 * for the answer of a full-screen call and for the loader's boot capture of
 * the same firmware (dos_video_firmware_info in dosvm_test.c). */
static void (*fs_bios_info_hook)(const struct dos_video_mode *,uint8_t *);
static void fs_bios_mode_info(const struct dos_video_mode *m,uint8_t *p)
{
    memset(p,0,256);vm_w16(p,fs_bios_mode_flags);
    if (g_boot.flags&CBI_F_VBE_CTRL_VALID) for (unsigned i=0;i<g_boot.display.mode_count;i++)
        if (g_boot.display.modes[i].id==m->number && !g_boot.display.modes[i].linear)
            vm_w16(p,vm_u16(p)&~0x80u);
    unsigned pages=DOS_VBE_BYTES/(((unsigned)m->pitch*m->height+65535u)&~65535u);
    if (fs_bios_page_limit && pages>fs_bios_page_limit) pages=fs_bios_page_limit;
    p[29]=p[52]=p[53]=(uint8_t)(pages>256 ? 255 : pages-1);
    vm_w32(p+62,fs_bios_max_clock); /* triple buffering, no stereo */
    if (fs_bios_info_hook) fs_bios_info_hook(m,p);
}
int display_fullscreen_vbe(struct biosvm_regs *r,void *data,unsigned bytes)
{
    CHECK(fs_display && fs_vbe_passthrough && fs_expected_owner);
    if (fs_bios_hook) {
        int e=fs_bios_hook(r);
        if (e) return e;
    }
    unsigned ax=(uint16_t)r->eax,bl=r->ebx&255;
    CHECK(ax>=0x4F01 && ax<=0x4F0B);fs_bios_calls[ax-0x4F00]++;
    if (fs_bios_fail==ax) { r->eax=0x014F;return 0; }
    const struct dos_video_mode *m=dos_video_mode(fs_expected_owner->vbe_mode);
    if (ax==0x4F01) {
        m=dos_video_mode((uint16_t)r->ecx);CHECK(bytes==256 && m);
        fs_bios_mode_info(m,data);
    } else if (ax==0x4F06) {
        if (!fs_bios_pitch) fs_bios_pitch=m->pitch;
        if (bl==0 || bl==2) {
            if (fs_bios_pitch_fault==2 && fs_bios_pitch==65528) { r->eax=0x014F;return 0; }
            unsigned extra=fs_bios_pitch_fault==3 && fs_bios_pitch==65528 ? 8 : 0;
            fs_bios_pitch=((r->ecx*(bl==0 ? (m->bpp+7u)/8u : 1u)+7u)&~7u)+extra;
        }
        r->ebx=bl==3 ? 4096 : fs_bios_pitch;r->ecx=r->ebx/((m->bpp+7)/8);r->edx=DOS_VBE_BYTES/r->ebx;
    } else if (ax==0x4F07) {
        if (bl==4) { if (g_ticks>=fs_bios_due) fs_bios_start=fs_bios_pending;r->ecx=g_ticks>=fs_bios_due; }
        else if (bl==5 || bl==6) {}
        else if (bl==1) { r->ecx=fs_bios_start%(fs_bios_pitch ? fs_bios_pitch : m->pitch)/((m->bpp+7)/8);r->edx=fs_bios_start/(fs_bios_pitch ? fs_bios_pitch : m->pitch); }
        else {
            fs_bios_pending=bl&2 ? r->ecx : r->edx*(fs_bios_pitch ? fs_bios_pitch : m->pitch)+r->ecx*((m->bpp+7)/8);
            fs_bios_due=g_ticks+17;
            if (bl&0x80) task_sleep_ms(17);
            if (!(bl&2) || (bl&0x80)) fs_bios_start=fs_bios_pending;
        }
    } else if (ax==0x4F08) {
        if (!bl && fs_dac_set_refused) { r->eax=0x014F;return 0; }
        if (!bl) fs_dac_bits=(r->ebx>>8)>=8 && !fs_dac_fixed ? 8 : 6;
        r->ebx=(fs_dac_bits<<8)|bl; fs_dac_recorded=fs_dac_bits;
    } else if (ax==0x4F09) {
        CHECK(bytes==r->ecx*4);if (bl==0x80) task_sleep_ms(17);
        /* SeaBIOS vbe_104f09/stdvga_dac_write: each entry selects 3C8h,
         * then writes RGB through 3C9h, disturbing the physical cursor. */
        const uint8_t *palette=data;fs_card.dac_bits=fs_dac_bits;
        for (unsigned i=0;i<r->ecx;i++) {
            cvga_write_port(&fs_card,0x3C8,(uint8_t)(r->edx+i));
            for (unsigned k=0;k<3;k++) cvga_write_port(&fs_card,0x3C9,palette[4*i+2-k]);
        }
        if (fs_bios_palette_fail) { r->eax=0x014F;return 0; }
    }
    r->eax=0x004F;return 0;
}
static void (*fs_end_hook)(void); /* fx-dosblack: what the provider's restore leaves on the adapter */
int display_fullscreen_end(void) {
    CHECK(fs_display);
    if (fs_end_hook) fs_end_hook();
    if (fs_direct_available && fs_expected_owner)
        CHECK(!fs_expected_owner->vbe_direct.pages && !fs_expected_owner->vbe_direct.copying);
    if (fs_return_order) { CHECK(fs_exit_stage==2 && !fs_ports);fs_exit_stage=3; }
    g_ticks+=fs_recovery_ms;
    for (unsigned i=0;i<fs_end_sleeps;i++) task_sleep_ms(1);
    fs_display=false;fs_current_mode=0; fs_ends++; return fs_end_result;
}
