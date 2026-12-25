/* Single physical VGA owner. Transfers run in thread context, guest access
 * is revoked before capture/restore. Windowed rendering remains in dosvm_vga.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/cpu.h>
#include <ciuki/display.h>
#include <ciuki/biosvm.h>
#include <ciuki/input.h>
#include <ciuki/sync.h>
#include <ciuki/task.h>
#include <ciuki/vga_ports.h>
#include <ciuki/panel.h>
#include "dosvm_internal.h"
#include "vga_hardware.h"
#include "vga_sentry.h"
#include "../arch/vga_io.h"
#include <ciuki/audio.h>
static struct dosvm *fullscreen_owner;
static bool fullscreen_busy;
bool dosvm_fullscreen_owner_active(void)
{ return __atomic_load_n(&fullscreen_busy,__ATOMIC_ACQUIRE) ||
    __atomic_load_n(&fullscreen_owner,__ATOMIC_ACQUIRE)!=NULL; }
/* fx-chromerec Part 10 (owner decision 2026-12-22): the language of the DOS
 * session that last took the full screen (its CIUKI_DOSVM_BOOT_ITALIAN boot
 * flag, country 39), kept after it relinquishes the owner: display.c's
 * recovery screen of a held session falls back to it until the desktop has
 * reported its UI language (CIUKI_DISPLAY_LANGUAGE). */
static bool fullscreen_italian;
bool dosvm_fullscreen_italian(void) { return __atomic_load_n(&fullscreen_italian,__ATOMIC_ACQUIRE); }
/* fx-t30-dosvga (T23 img30 18cc885e, Duke Nukem 3D: 125096 vga_io exits
 * and 971 ms per 5 s window in a VGA full screen, 3C4h 117176 of them):
 * the owner of a VGA full screen behind the firmware provider holds the
 * hot VGA ports and the aperture directly, as Windows 98's VDD does not
 * trap the ports of the VM that owns the display (Q75008). Nothing is
 * shadowed while it runs; the switch away reads the adapter back
 * (registers, DAC, written planes: vga_hardware_capture_pages). The CRTC
 * pair keeps the shadow in every profile (S3 CR38h/CR39h never reach the
 * adapter); the S3 sequencer extensions a direct owner can unlock are
 * snapshotted at the grant and restored at the revocation (sr_guard),
 * since the return is VBE 4F04h DL=02h + 4F02h + the 2D driver's
 * re-initialisation, not a full reprogramming. A native provider keeps the
 * filtered shadow policy (arch/vga_io.h). */
static bool fullscreen_direct;
/* fx-t30-dosvga review 2: the S3 sequencer extension registers that hold
 * mode state, from X.Org xf86-video-savage SavageSave/SavageWriteMode
 * ("save seq extended regs for DCLK PLL programming": SR0Eh, SR0Fh,
 * SR12h, SR13h, SR29h; MCLK SR10h/SR11h; SR15h, SR18h, SR1Bh, SR30h;
 * "flat panel expansion registers" SR54h-SR5Bh on the mobile series) and
 * the native provider's own list (supersavage_mode.c sr_regs: SR58h-SR5Ah
 * are computed status, SR5Bh bit 0 the one control). SR08h=06h unlocks
 * the space (RE046-B; X.Org "unlock extended seq regs"); the lock value
 * itself is restored last. Only with the s3savage driver bound: unlocking
 * SR08h is S3 programming, another chipset's sequencer is not touched. */
struct fs_sr_row { uint8_t index, mask; };
/* fx-dosblack (T23 upd12p boot 66, Quake in a VGA full screen: the panel
 * went dark while the game ran, stayed dark after the return and across a
 * warm reboot; only a power cycle relit it). Rows 16-22 are the panel and
 * output-device state the original list missed, from the same upstream
 * sources: SR0Dh (DPMS/sync control, X.Org SavageDPMS and Linux
 * savagefb_blank), SR31h (bit 4 "FP enable", the panel output, same
 * functions), SR39h (panel technology, SavageGetPanelInfo), SR61h/SR66h/
 * SR69h/SR6Eh (the panel size the video BIOS programs, SavageGetPanelInfo;
 * the boot panel probe reads them). Indexes 16+ keep the published bit
 * numbers of rows 0-15 (docs/validation/fx-t30-dosvga.md). */
static const struct fs_sr_row fs_sr_guard[]={
    {0x0E,0xFF},{0x0F,0xFF},{0x10,0xFF},{0x11,0xFF},{0x12,0xFF},{0x13,0xFF},{0x15,0xFF},{0x18,0xFF},
    {0x1B,0xFF},{0x29,0xFF},{0x30,0xFF},{0x54,0xFF},{0x55,0xFF},{0x56,0xFF},{0x57,0xFF},{0x5B,0x01},
    {0x0D,0xFF},{0x31,0xFF},{0x39,0xFF},{0x61,0xFF},{0x66,0xFF},{0x69,0xFF},{0x6E,0xFF}};
#define FS_SR_ROWS (sizeof(fs_sr_guard)/sizeof(fs_sr_guard[0]))
_Static_assert(FS_SR_ROWS<=32,"the record's row mask is 32 bits");
/* fx-dosblack: while a direct owner runs, SR08h holds a lock value, as the
 * sequencer extension space is locked unless SR08h = 06h (S3 RE046-B;
 * X.Org "unlock extended seq regs"): a game that writes the sequencer
 * through 3C4h/3C5h reaches only SR00h-SR04h unless it unlocks the S3
 * extensions itself. The BIOS's value (fs_sr08) is put back at every
 * revocation, before any firmware call. */
#define FS_SR_GUEST_LOCK 0x00u
static uint8_t fs_sr_saved[FS_SR_ROWS], fs_sr08;
static bool fs_sr_armed;
/* Register-only firmware calls retain the guard's recovery snapshot. */
static bool fs_sr_firmware;
static uint8_t fs_sr_guest_lock, fs_sr_guest_index;
static bool fullscreen_return;
/* Power owns this inhibition until reversible rollback/resume completes;
 * a terminal quiesce retains it for the rest of the boot. */
static bool fullscreen_power;
/* Clearing the VM owner is not proof that the desktop was restored. Only
 * a successful end of an actual display lease clears a failed restoration. */
static int fullscreen_restore_error;
/* The guest's mode-change continuation can overlap a sleeping display
 * worker. Each owns its pin; neither may restore the other's busy state. */
static struct dosvm *fullscreen_mode_vm;
static bool fullscreen_park_timeout; /* retained across a deferred leave */
static bool fullscreen_background;
static unsigned desktop_pending,desktop_next;
static struct dosvm_key fullscreen_request;
static uint32_t fullscreen_ptes[32];
static void *fullscreen_mapping;
static uint64_t fullscreen_frame_deadline;
static uint64_t fullscreen_guest_cycles;
#define FS_PROGRESS_MS 15000u
/* Provisional safety ceiling; four-title loader qualification is recorded
 * in docs/validation/fx-fsframe.md. Progress never removes this ceiling. */
#define FS_FIRST_FRAME_MAX_MS 120000u
static bool fullscreen_frame_seen;
static bool fullscreen_palette_frame;
static bool fullscreen_linear,fullscreen_model_changed;
/* fx-dosvesa: the linear port profile (arch/vga_io.h). linear_ports: the
 * VBE owner holds Input Status 1 directly; linear_dac: and the DAC ports;
 * linear_stale: the model's DAC (v->vga) may lag the adapter, so nothing
 * loads the model into the adapter until linear_reclaim has read it back.
 * Windows 98's VDD likewise stops trapping the ports of the VM that owns the
 * display and reads the state back when that VM loses it (Microsoft Q75008;
 * Windows 95 DDK Disable_Local_Trapping/Enable_Local_Trapping). */
static bool linear_ports,linear_dac,linear_stale,linear_logged;
static unsigned linear_grants,linear_reclaims;
#define FS_LINEAR_DAC_RECLAIMS 32u /* past this, a session keeps the DAC trapped */
static void linear_close(struct dosvm *);
static uint64_t fullscreen_sample_tick;
static bool fullscreen_sample_frame;
static uint32_t fullscreen_palette;
static const struct task *fullscreen_service_task;
/* fx-war2cur: a windowed VBE mode (Warcraft II's 101h) or a copy scanout
 * reaches the panel only through the display worker's dosvm_vbe_flush.
 * The worker runs at P_NORMAL below the foreground VM (base 9) and got the
 * CPU only through the desktop share or the 100 ms starvation dispatch
 * (upd12r, War2 in play: 97 flushes in 5 s, gap_max_ms=111, the pointer
 * the game draws moved in steps). Windows 98's VDD gives a full-screen VM
 * the adapter itself, so its stores are visible at once; here the copy
 * keeps the worker's own full-screen cadence (display.c watchdog_main,
 * 10 ms) through the bounded presenter turn of fx-doswin3. Last flush: */
#define FS_SCANOUT_MS 10u
static uint64_t fullscreen_scanout_tick;
#pragma weak display_worker_task
/* f3-61: what requested the pending return (enum dosvm_fullscreen_cause).
 * The record keeps reason=return-or-fault and names the cause. */
static uint8_t fullscreen_cause_next;
static const char *const fullscreen_causes[DOSVM_FS_CAUSES]={
    "none","hotkey","background","mode-change","present-error","stopping",
    "first-frame-timeout","guest-progress-timeout","owner-lost","request"};
static void return_cause(uint8_t cause) { if (!fullscreen_cause_next) fullscreen_cause_next=cause; }
/* fx-22 (T23 f441c5bd, e831e685; supersavage-fullscreen.md fx-22 amendment).
 * revoked: the owner VM's continuation has lost the adapter (park ended or
 * timed out, stop, VBE mode change); hold alone only asks it to park.
 * transfer_vm: a synthetic VGA BIOS transfer (model_begin..model_end) is in
 * flight and completes before the revoke, within FS_PARK_TRANSFER_MS.
 * fullscreen_dirty: guest aperture pages A0000h..BFFFFh (bit n = page n)
 * written since the last full synchronisation of model and adapter. */
static bool fullscreen_revoked;
static struct dosvm *transfer_vm;
static uint32_t fullscreen_dirty;
/* fx-22 policy: begin (sliced into tests/host/t23_fullscreen_return_test.c) */
#define FS_PARK_MS 250u
#define FS_PARK_TRANSFER_MS 750u
#define FS_CAPTURE_MS 750u
#define FS_PARK_RECHECK_MS 20u
/* Win95 DDK Adjust_Exec_Priority/Time_Critical_Boost: the switch runs above
 * every ordinary time slice (the desktop share and the focused-VM
 * preference start below SCHED_BOOST_CAP), below device service. */
struct fs_boost { struct task *t; enum task_prio prio; uint8_t configured; bool raised; };
static struct fs_boost boost_begin(void)
{
    struct fs_boost b={g_current,P_NORMAL,0,false};
    if (b.t && b.t->prio!=P_DEVICE && b.t->configured_priority<SCHED_BOOST_CAP) {
        b.prio=b.t->prio; b.configured=b.t->configured_priority; b.raised=true;
        task_set_base(b.t,b.prio,SCHED_BOOST_CAP);
    }
    return b;
}
static void boost_end(const struct fs_boost *b) { if (b->raised) task_set_base(b->t,b->prio,b->configured); }
/* fx-22 policy: end */
/* A VM may yield halfway through a synthetic VGA BIOS transfer. After a
 * forced return its C continuation may finish, but must never touch the
 * restored adapter. The display worker retains its independent access. */
static bool fs_access(void) {
    return g_current==fullscreen_service_task ||
        (fullscreen_owner && fullscreen_owner->task==g_current &&
         fullscreen_owner->fullscreen && !fullscreen_revoked);
}
static uint8_t fs_in(void *arg, uint16_t p) { (void)arg; return fs_access() ? inb(p) : 0xFF; }
static void fs_out(void *arg, uint16_t p, uint8_t v) { (void)arg; if (fs_access()) outb(p,v); }
static uint8_t fs_read(void *arg, unsigned a) { return fs_access() ? ((volatile uint8_t *)arg)[a] : 0xFF; }
static void fs_write(void *arg, unsigned a, uint8_t v) { if (fs_access()) ((volatile uint8_t *)arg)[a]=v; }
static struct vga_hardware_bus hardware;
static bool sr_guard_adapter(void)
{
    const char *id=display_fullscreen_driver_id();
    return id && !strncmp(id,"s3savage",9);
}
static uint8_t sr_read(uint8_t index) { hardware.out(hardware.arg,0x3C4,index); return hardware.in(hardware.arg,0x3C5); }
static void sr_write(uint8_t index, uint8_t value) { hardware.out(hardware.arg,0x3C4,index); hardware.out(hardware.arg,0x3C5,value); }
/* fx-dosblack: the panel rule of the firmware provider's S3 owner. The
 * video BIOS calls of an entry or a guest mode set (VBE 4F04h DL=02h,
 * 4F02h, INT 10h AH=00h) and a direct owner's sequencer writes must never
 * change the output device: whenever the full-screen service holds the
 * adapter (grant, guest mode set, revocation, return) the active flat panel
 * is switched on as the upstream drivers' DPMS "on" does
 * (ciuki_panel_savage_power, ciuki/panel.h), and the record names what the
 * service found, so a dark panel is visible in the log. A native provider
 * restores its own register list (filtered profile) and is not touched. */
static bool panel_applies(void) { return sr_guard_adapter() && !display_fullscreen_native(); }
static uint8_t panel_in(void *ctx, uint16_t p) { (void)ctx; return hardware.in(hardware.arg,p); }
static void panel_out(void *ctx, uint16_t p, uint8_t v) { (void)ctx; hardware.out(hardware.arg,p,v); }
static unsigned panel_enable(struct ciuki_panel_power *out)
{
    const struct ciuki_panel_io io={0,panel_in,panel_out};
    uint32_t flags=irq_save();
    unsigned action=ciuki_panel_savage_power(&io,1,out);
    irq_restore(flags);
    return action;
}
static void panel_record(struct dosvm_key key, const char *phase, const struct ciuki_panel_power *p)
{
    klog("[dosvm] fullscreen_panel vm=%u generation=%u phase=%s cr6b=%02x sr31=%02x->%02x sr0d=%02x sr30=%02x sr08=%02x action=%s",
        key.id,key.generation,phase,p->cr6b,p->sr31,p->sr31_after,p->sr0d,p->sr30,p->sr08,
        ciuki_panel_action_name(p->action));
}
static void panel_guard(struct dosvm_key key, const char *phase)
{
    if (!panel_applies()) return;
    struct ciuki_panel_power p;
    (void)panel_enable(&p);
    panel_record(key,phase,&p);
}
/* At the grant, after the guest's mode is loaded: the adapter's values.
 * fx-dosblack: the panel first (a BIOS mode set that left it off is
 * corrected before the snapshot, so the revocation restores it on), then
 * the guest's lock value. */
static void sr_guard_save(struct dosvm_key key, const char *phase)
{
    fs_sr_armed=false;
    panel_guard(key,phase);
    if (!fullscreen_direct || !sr_guard_adapter()) return;
    uint32_t flags=irq_save();
    uint8_t index=hardware.in(hardware.arg,0x3C4);
    fs_sr08=sr_read(0x08);
    sr_write(0x08,0x06);
    for (unsigned i=0;i<FS_SR_ROWS;i++) fs_sr_saved[i]=sr_read(fs_sr_guard[i].index);
    sr_write(0x08,FS_SR_GUEST_LOCK);
    hardware.out(hardware.arg,0x3C4,index);
    irq_restore(flags);
    fs_sr_armed=true;
    /* fx-egavideo: the S3 clock and flat-panel state the video BIOS left
     * for this mode (SR15h/SR30h, the expansion registers SR54h-SR57h and
     * SR5Bh that X.Org's SavageSave keeps, the panel size SR61h/SR66h/
     * SR69h/SR6Eh), the evidence for how the panel shows a low-resolution
     * mode such as 0Dh. Row numbers: fs_sr_guard. */
    klog("[dosvm] fullscreen_s3_mode vm=%u generation=%u phase=%s sr15=%02x sr30=%02x sr54=%02x sr55=%02x sr56=%02x sr57=%02x sr5b=%02x sr61=%02x sr66=%02x sr69=%02x sr6e=%02x",
        key.id,key.generation,phase,fs_sr_saved[6],fs_sr_saved[10],fs_sr_saved[11],fs_sr_saved[12],
        fs_sr_saved[13],fs_sr_saved[14],fs_sr_saved[15],fs_sr_saved[19],fs_sr_saved[20],fs_sr_saved[21],fs_sr_saved[22]);
}
/* fx-egavideo: what the firmware's mode set left in the standard registers
 * against the model the guest's VM held. A bit set in a d_* mask (bit n:
 * SRn, GRn, CRn, AR10h+n) is a register whose firmware value differs from
 * the model's: the guest's own programming, or a firmware value that
 * differs from the IBM parameter table of the synthetic BIOS (virtual_vga.c
 * modes[]). The firmware's CRTC follows (regs=) as 25 hex bytes when any
 * differs.
 * Round 2 (lead decision 2026-11-29, driver rule 1: trust the hardware):
 * behind the firmware provider the model then takes the firmware's value
 * in every register bit the guest did not program since its last BIOS mode
 * set (vga_written_adopt), so the load writes back what the real BIOS set
 * and only the guest's own registers over it, as Windows 98 runs the game
 * on the adapter its BIOS programmed. fullscreen_firmware_guest names the
 * registers the guest programmed (g_*, any bit; g_dac entries), the CRTC
 * registers whose differing firmware value the guest's replaces
 * (loaded_cr = d_cr & g_cr; every other differing one is kept) and what
 * the model took (adopt: bit 0 registers, 1 internal palette, 2 DAC). A
 * native provider's mode set is its own: no adoption there (provider=native,
 * adopt=0). */
static struct vga_hardware_regs firmware_regs;
static void firmware_mode_adopt(struct dosvm *v, uint16_t mode)
{
    cvga_state *m=&v->vga;
    const struct vga_written *w=&v->video_written;
    unsigned seq=0,gc=0,attr=0,crtc=0;
    char hex[2*25+1];
    vga_hardware_read_mode(&firmware_regs,&hardware);
    for (unsigned i=0;i<5;i++) if (firmware_regs.seq[i]!=m->seq[i]) seq|=1u<<i;
    for (unsigned i=0;i<9;i++) if (firmware_regs.gc[i]!=m->gc[i]) gc|=1u<<i;
    for (unsigned i=0;i<25;i++) if (firmware_regs.crtc[i]!=m->crtc[i]) crtc|=1u<<i;
    for (unsigned i=16;i<21;i++) if (firmware_regs.attr[i]!=m->attr[i]) attr|=1u<<(i-16);
    for (unsigned i=0;i<25;i++) {
        static const char digits[]="0123456789abcdef";
        hex[2*i]=digits[firmware_regs.crtc[i]>>4]; hex[2*i+1]=digits[firmware_regs.crtc[i]&15];
    }
    hex[50]=0;
    /* At most about 190 bytes: the ordinary log line holds 256. */
    klog("[dosvm] fullscreen_firmware vm=%u generation=%u mode=%u misc=%02x/%02x sr=%02x%02x%02x%02x%02x d_sr=%02x d_gr=%03x d_cr=%07x d_ar=%02x regs=%s",
        v->info.key.id,v->info.key.generation,mode,firmware_regs.misc,m->misc,firmware_regs.seq[0],firmware_regs.seq[1],
        firmware_regs.seq[2],firmware_regs.seq[3],firmware_regs.seq[4],seq,gc,crtc,attr,crtc ? hex : "same");
    unsigned g_sr=0,g_gr=0,g_cr=0,g_ar=0,g_dac=0;
    for (unsigned i=0;i<5;i++) if (w->seq[i]) g_sr|=1u<<i;
    for (unsigned i=0;i<9;i++) if (w->gc[i]) g_gr|=1u<<i;
    for (unsigned i=0;i<25;i++) if (w->crtc[i]) g_cr|=1u<<i;
    for (unsigned i=0;i<21;i++) if (w->attr[i]) g_ar|=1u<<i;
    for (unsigned i=0;i<8;i++) for (uint32_t d=w->dac[i];d;d&=d-1) g_dac++;
    bool adopt=!display_fullscreen_native();
    unsigned took=adopt ? vga_written_adopt(m,w,&firmware_regs,&hardware) : 0;
    klog("[dosvm] fullscreen_firmware_guest vm=%u generation=%u mode=%u g_misc=%02x g_sr=%02x g_gr=%03x g_cr=%07x g_ar=%06x g_dac=%u loaded_cr=%07x adopt=%u provider=%s",
        v->info.key.id,v->info.key.generation,mode,w->misc,g_sr,g_gr,g_cr,g_ar,g_dac,crtc&g_cr,took,
        adopt ? "firmware" : "native");
}
/* At the revocation, before the provider's 4F04h restore: what the guest
 * changed goes back, the BIOS's lock last; the record names the rows (bit
 * n: fs_sr_guard[n]) and the lock values (found->restored). A lock other
 * than the one the grant left means the guest unlocked the extensions. */
static void sr_guard_restore(struct dosvm_key key)
{
    if (fs_sr_armed) {
        fs_sr_armed=false;
        uint32_t flags=irq_save();
        uint8_t index=hardware.in(hardware.arg,0x3C4);
        uint8_t lock=sr_read(0x08);
        sr_write(0x08,0x06);
        unsigned diff=0, rows=0;
        for (unsigned i=0;i<FS_SR_ROWS;i++) {
            uint8_t now=sr_read(fs_sr_guard[i].index), mask=fs_sr_guard[i].mask;
            if (!((now^fs_sr_saved[i])&mask)) continue;
            sr_write(fs_sr_guard[i].index,(uint8_t)((now&~mask)|(fs_sr_saved[i]&mask)));
            diff++; rows|=1u<<i;
        }
        sr_write(0x08,fs_sr08);
        hardware.out(hardware.arg,0x3C4,index);
        irq_restore(flags);
        if (lock!=FS_SR_GUEST_LOCK) diff++;
        klog("[dosvm] fullscreen_sr_restore vm=%u generation=%u guard=s3 diff=%u rows=%04x lock=%02x->%02x",
            key.id,key.generation,diff,rows,lock,fs_sr08);
    }
    panel_guard(key,"revoke");
}
/* fx-dosblack: what the VGA state shows, from a model that matches the
 * adapter (after the load and its read-back at a grant, or after the
 * capture at a revocation). dark: bit 0 SR01h bit 5 (screen off), bit 1 DAC
 * pel mask 00h, bit 2 attribute address bit 5 clear (palette address
 * source: display disabled), bit 3 CR17h bit 7 clear (sync outputs held),
 * bit 4 every DAC entry black (IBM VGA Technical Reference register
 * descriptions; cvga_get_geometry's blank rule is bits 0, 2 and 3). */
static unsigned scanout_dark(const cvga_state *g, unsigned *nonzero)
{
    unsigned count=0, dark=0;
    for (unsigned i=0;i<256;i++) count+=(g->dac[i][0]|g->dac[i][1]|g->dac[i][2])!=0;
    if (g->seq[1]&0x20) dark|=1;
    if (!g->dac_mask) dark|=2;
    if (!(g->attr_index&0x20)) dark|=4;
    if (!(g->crtc[0x17]&0x80)) dark|=8;
    if (!count) dark|=16;
    *nonzero=count;
    return dark;
}
static void scanout_record(const struct dosvm *v, const char *phase, const char *source)
{
    const cvga_state *g=&v->vga;
    unsigned nonzero=0, dark=scanout_dark(g,&nonzero);
    klog("[dosvm] fullscreen_scanout vm=%u generation=%u phase=%s source=%s misc=%02x sr01=%02x pel=%02x pas=%u start=%04x offset=%02x cr17=%02x dac_nonzero=%u dark=%x",
        v->info.key.id,v->info.key.generation,phase,source,g->misc,g->seq[1],g->dac_mask,(unsigned)((g->attr_index>>5)&1),
        (unsigned)(g->crtc[0x0C]<<8|g->crtc[0x0D]),g->crtc[0x13],g->crtc[0x17],nonzero,dark);
}
/* fx-war2ret (acc-dos-games war2, Beta ee36794b, run 07899f25): a VGA full
 * screen passes Input Status 1 to the adapter with the other VGA ports, as
 * Windows 98 gives a full-screen VM the display. An adapter whose VR bit
 * does not follow its scanout cannot time a guest's retrace loop: QEMU's
 * std VGA by default inverts VR and DE on every read (hw/display/vga.c
 * vga_dumb_retrace, "just toggle to fool polling"). The Miles SB16.DIG
 * that Warcraft II installs again after its first mode 13h waits at most
 * 35 vertical retraces for its one-frame DMA interrupt; on that adapter
 * the wait ended after about 70 reads, AIL_install_DIG_INI failed and the
 * game stopped in text mode with "Error resetting digital sound.". Such an
 * adapter keeps 3BAh/3DAh trapped (dosvm_fullscreen_switch) and their VR
 * and DE bits come from the VM's retrace clock (dosvm_vga_status), as in
 * the window; every other port and the aperture stay the guest's. A real
 * VR pulse lasts two scan lines (64 us at 31.5 kHz) and a frame 14-17 ms,
 * so back-to-back reads see at most one edge; one inversion per read is
 * not a scanout. docs/validation/fx-war2ret.md. */
#define FS_STATUS_READS 16u
static bool fullscreen_status_virtual;
static unsigned status_toggles(const struct vga_hardware_bus *b)
{
    uint16_t port=b->in(b->arg,0x3CC)&1 ? 0x3DA : 0x3BA;
    uint8_t last=b->in(b->arg,port)&8;
    unsigned toggles=0;
    for (unsigned i=1;i<FS_STATUS_READS;i++) {
        uint8_t now=b->in(b->arg,port)&8;
        toggles+=now!=last; last=now;
    }
    return toggles;
}
/* A trapped status read of the owner VM: dosvm_fullscreen_port has read
 * the adapter (resetting its attribute flip-flop, keeping its other bits);
 * VR (bit 3) and DE (bit 0) follow the VM's retrace clock instead. */
void dosvm_fullscreen_status(struct dosvm *v, uint16_t port, unsigned width, uint32_t *value)
{
    uint32_t flags=irq_save();
    if (!fullscreen_status_virtual || !dosvm_fullscreen_vga_lease(v)) { irq_restore(flags); return; }
    for (unsigned i=0;i<width;i++) {
        unsigned p=(unsigned)port+i;
        if (p!=0x3BA && p!=0x3DA) continue;
        if (p!=(inb(0x3CC)&1 ? 0x3DAu : 0x3BAu)) continue; /* the other address decodes nothing */
        uint32_t bits=dosvm_vga_status(v,g_ticks)&9u;
        *value=(*value&~(9u<<(8*i)))|(bits<<(8*i));
    }
    irq_restore(flags);
}
static struct vga_sentry sentry;
static struct dosvm_key sentry_pending;
static uint64_t sentry_next;
/* SoundSentry also reads status/AC; restore from the trapped owner's
 * shadow, since generic hardware cannot reveal the old flip-flop phase. */
static void sentry_cursor(void)
{
    /* A direct owner's flip-flop is not shadowed: vga_sentry_begin/restore
     * read it from the adapter themselves (vga_attr_address). */
    if (!fullscreen_owner || fullscreen_linear || fullscreen_direct) return;
    const cvga_state *g=&fullscreen_owner->vga;
    uint16_t status=g->misc&1 ? 0x3DA : 0x3BA;
    hardware.in(hardware.arg,status); hardware.out(hardware.arg,0x3C0,g->attr_index);
    if (!g->attr_data_phase) hardware.in(hardware.arg,status);
}
/* Audio worker only posts identity; display worker alone accesses registers. */
void dosvm_sound_played(struct dosvm_key key)
{
    uint32_t irq=irq_save();
    struct dosvm *v=dosvm_lookup(key);
    if (v && v->owner_pid) {
        bool full=fullscreen_owner==v && v->fullscreen;
        if (audio_sound_played) audio_sound_played(v->owner_pid,0,CIUKI_SOUND_DOS,
            full ? CIUKI_SOUND_FULLSCREEN : 0);
        if (full && g_ticks>=sentry_next && audio_sentry_effect && audio_sentry_effect()) {
            sentry_pending=key; sentry_next=g_ticks+500;
        }
    }
    irq_restore(irq);
}
static void sentry_clear(void)
{
    uint32_t irq=irq_save();
    bool attr=sentry.effect==2;
    vga_sentry_restore(&sentry,&hardware);
    if (attr) sentry_cursor();
    sentry_pending=(struct dosvm_key){0};
    irq_restore(irq);
}
static void sentry_poll(struct dosvm *v)
{
    uint32_t irq=irq_save();
    unsigned effect=audio_sentry_effect ? audio_sentry_effect() : 0;
    bool attr=sentry.effect==2;
    if (sentry.effect && (g_ticks>=sentry.until || !effect)) vga_sentry_restore(&sentry,&hardware);
    if (sentry_pending.id==v->info.key.id && sentry_pending.generation==v->info.key.generation) {
        struct cvga_geometry g;
        bool graphics=v->vbe_mode || (cvga_get_geometry(&v->vga,&g) && !g.text);
        vga_sentry_begin(&sentry,&hardware,effect,graphics,g_ticks);
        sentry_pending=(struct dosvm_key){0};
    }
    if (attr || sentry.effect==2) sentry_cursor();
    irq_restore(irq);
}
int dosvm_fullscreen_port(uint16_t port, unsigned width, bool write, uint32_t *value)
{
    /* An indexed OUTW is one guest instruction. A display return must not
     * split its index/data bytes; the bounded access is at most four bytes. */
    uint32_t flags=irq_save();
    struct dosvm *v=fullscreen_owner;
    uint32_t result=0;
    for (unsigned i=0;i<width;i++) {
        unsigned p=(unsigned)port+i; uint8_t byte=0xFF;
        if (v && ciuki_vga_port(p) && fs_access()) {
            cvga_state *g=&v->vga;
            /* A direct owner may have written Miscellaneous Output itself:
             * the adapter's copy decides which status address decodes. */
            uint8_t misc=fullscreen_direct ? hardware.in(hardware.arg,0x3CC) : g->misc;
            bool inactive=((p==0x3B4 || p==0x3B5 || p==0x3BA) && (misc&1)) ||
                ((p==0x3D4 || p==0x3D5 || p==0x3DA) && !(misc&1));
            if (inactive) { result|=0xFFu<<(8*i); continue; }
            /* fx-t30-dosvga (review 1): between a hotkey or a return request
             * and the worker's capture the direct owner runs trapped for up
             * to FS_PARK_MS, and its shadow (indexes, attribute flip-flop,
             * DAC cursor) was not maintained while it ran direct. A port
             * the direct profile grants goes straight to the adapter, byte
             * for byte, in the owner's order; the CRTC pair, 3C3h and the
             * undecoded addresses keep the shadow path below; a status
             * read's VR/DE bits are still replaced by dosvm_fullscreen_status
             * when the adapter's are not a scanout. */
            static const struct arch_vga_grant direct_grant={.owner=true,.direct=true};
            if (fullscreen_direct && !arch_vga_port_denied(p,&direct_grant)) {
                if (write) hardware.out(hardware.arg,(uint16_t)p,(uint8_t)(*value>>(8*i)));
                else byte=hardware.in(hardware.arg,(uint16_t)p);
                result|=(uint32_t)byte<<(8*i);
                continue;
            }
            uint8_t *index=p==0x3C4 ? &g->seq_index : p==0x3CE ? &g->gc_index :
                (p==0x3B4 || p==0x3D4) ? &g->crtc_index : 0;
            /* Keep the full index: masking an S3 extension into a standard
             * index would let its following data write alter the wrong VGA
             * register. No extension/unlock or accelerator cycle is passed.
             * fx-claude-dosperf: the sequencer/GC data ports are the
             * owner's own while this shadow index is standard
             * (arch/vga_io.h); a trapped data cycle here (an OUTW/OUTD, the
             * bounded decoders, an extension index) keeps the same rule. */
            bool standard=index ? true : p==0x3C5 ? g->seq_index<ARCH_VGA_SEQ_STANDARD :
                p==0x3CF ? g->gc_index<ARCH_VGA_GC_STANDARD : (p==0x3B5 || p==0x3D5) ? g->crtc_index<25 :
                p==0x3C0 ? (g->attr_index&31)<21 :
                (p==0x3C1 && (g->attr_index&31)<21) || p==0x3C2 || p==0x3C3 || (p>=0x3C6 && p<=0x3C9) ||
                p==0x3CA || p==0x3CC || p==0x3BA || p==0x3DA;
            if (write) {
                byte=(uint8_t)(*value>>(8*i));
                if (index) {
                    *index=byte;
                    standard=byte<(p==0x3C4 ? ARCH_VGA_SEQ_STANDARD : p==0x3CE ? ARCH_VGA_GC_STANDARD : 25u);
                    /* The data port's permission follows the new index at
                     * once: the owner's cycle runs on its own task/TSS. */
                    if ((p==0x3C4 || p==0x3CE) && v->task==g_current) dosvm_fullscreen_switch(g_current);
                } else if (p==0x3C0) {
                    bool data=g->attr_data_phase;
                    standard=(data ? g->attr_index&31 : byte&31)<21;
                    /* An ignored extension must not desynchronize the next
                     * standard transaction's hardware flip-flop. */
                    if (standard) {
                        hardware.in(hardware.arg,g->misc&1 ? 0x3DA : 0x3BA);
                        if (data) hardware.out(hardware.arg,0x3C0,g->attr_index);
                    }
                    vga_written_port(&v->video_written,g,(uint16_t)p,byte); /* fx-egavideo round 2 */
                    cvga_write_port(g,(uint16_t)p,byte);
                } else {
                    vga_written_port(&v->video_written,g,(uint16_t)p,byte);
                    cvga_write_port(g,(uint16_t)p,byte);
                }
                if (standard) hardware.out(hardware.arg,(uint16_t)p,byte);
            } else {
                /* Hardware status retains the qualified retrace behavior;
                 * its read also resets the explicitly shadowed AC phase.
                 * DAC reads use the shadow's lossless component cursor. */
                if (standard) byte=hardware.in(hardware.arg,(uint16_t)p);
                uint8_t modeled=cvga_read_port(g,(uint16_t)p,byte);
                if (p==0x3C0 || (p>=0x3C6 && p<=0x3C9) || index) byte=modeled;
            }
        }
        result|=(uint32_t)byte<<(8*i);
    }
    if (!write) *value=result;
    irq_restore(flags);
    return 0;
}
/* Granted aperture PTEs of the owner: their D bits join fullscreen_dirty;
 * clear=true also clears them (the caller's CR3 is the VM's, or the VM's
 * next CR3 load flushes its TLB). */
static uint32_t collect_dirty(struct dosvm *v, bool clear)
{
    if (fullscreen_owner!=v || !v->fullscreen || fullscreen_linear || !v->as.pd_phys) return fullscreen_dirty;
    uint32_t *pd=P2V(v->as.pd_phys);
    if (!(pd[0]&PTE_P)) return fullscreen_dirty;
    volatile uint32_t *pt=P2V(pd[0]&~0xFFFu);
    for (unsigned i=0;i<32;i++) if (pt[0xA0+i]&0x40u) {
        fullscreen_dirty|=1u<<i;
        if (clear) { pt[0xA0+i]&=~0x40u; if (read_cr3()==v->as.pd_phys) invlpg(0xA0000+i*PAGE_SIZE); }
    }
    return fullscreen_dirty;
}
/* Guest page g holds plane offsets (g*4096)&FFFFh for the A0000h maps and
 * ((g-8)*4096)&FFFFh for the B8000h map (GC06 may change while the guest
 * owns the ports); chain-4 and odd/even keep the offset's page.
 * fx-egavideo: only B8000h-BFFFFh (g >= 24) is decoded by two maps (the
 * 128 KiB map at offset g*4096, the B8000h map at (g-24)*4096); A0000h-
 * AFFFFh (the A0000h maps) and B0000h-B7FFFh (the 128 KiB and B0000h maps)
 * both give page g & 15 (IBM VGA Technical Reference 2-86, GR06 bits 2-3).
 * The former alias for every page doubled each capture of a mode 0Dh page. */
static uint16_t dirty_planes(uint32_t pages)
{
    uint16_t planes=0;
    for (unsigned g=0;g<32;g++) if (pages&(1u<<g)) {
        planes|=(uint16_t)(1u<<(g&15));
        if (g>=24) planes|=(uint16_t)(1u<<((g+8)&15));
    }
    return planes;
}
/* fx-egavideo (owner report 2026-11-29, Duke Nukem 1/2 in full-screen mode
 * 0Dh: boot 90 `vector=10 ax=1000 calls=53 vector_us=381422`, 3-7 ms per
 * call). INT 10h services the synthetic BIOS runs without reading or
 * writing video memory: cursor shape, position and read (AH=01h-03h),
 * light pen (04h), page select (05h: CRTC 0Ch/0Dh, the BIOS data area),
 * CGA palette (0Bh), mode read (0Fh), palette registers and DAC (10h),
 * alternate select (12h) and display combination (1Ah); virtual_vga_bios.c
 * cvbios_int10. Their transfer reads the adapter's registers only: no
 * plane page, no latch-loading read, so the guest's latches stay in the
 * adapter and a page flip (Duke Nukem II's SetDisplayPage every frame,
 * Cosmore SelectActivePage) or a palette register no longer reads back
 * every page the guest drew. The pages it wrote stay recorded until a
 * service that needs the planes, or the return, reads them. */
static bool service_memory_free(uint16_t ax)
{
    switch (ax>>8) {
    case 0x01: case 0x02: case 0x03: case 0x04: case 0x05: case 0x0B: case 0x0F:
    case 0x10: case 0x12: case 0x1A: return true;
    default: return false;
    }
}
/* fx-egablank (Cosmo, mode 0Dh, Beta image f3fbac42): each guest INT 10h
 * in full screen (a page flip AH=05h, a palette register AX=1000h) reloaded
 * every register and all 256 KiB of planes with the screen off and the
 * Palette Address Source clear, a display QEMU does not show (hw/display/
 * vga.c vga_update_display: ar_index bit 5 clear is GMODE_BLANK); see
 * docs/validation/fx-egablank.md. transfer_regs: the adapter's registers
 * when the transfer began; transfer_damage: the model's presenter damage
 * until then, kept apart so that v->vga.dirty holds the service's own
 * stores. The internal palette reads back only with the display disabled,
 * so only the services that return it (AX=1007h, 1009h) read it; for the
 * others its sixteen registers hold PALETTE_UNKNOWN (no 6-bit value) in
 * the model and in transfer_regs while the service runs. A store, even of
 * the value the register had, then differs and is written; the rest keep
 * transfer_palette (the model's) and the adapter keeps what the guest
 * loaded itself. */
#define PALETTE_UNKNOWN 0xFFu
static struct vga_hardware_regs transfer_regs;
static uint8_t transfer_damage[4][CVGA_DIRTY_BYTES];
static uint8_t transfer_palette[16];
static struct dosvm *transfer_model;
static bool transfer_memory; /* fx-egavideo: the transfer read the dirty pages */
static void transfer_restore(struct dosvm *v)
{
    if (transfer_model!=v) return;
    for (unsigned p=0;p<4;p++) for (unsigned i=0;i<CVGA_DIRTY_BYTES;i++) v->vga.dirty[p][i]|=transfer_damage[p][i];
    for (unsigned i=0;i<16;i++) if (v->vga.attr[i]==PALETTE_UNKNOWN) v->vga.attr[i]=transfer_palette[i];
    transfer_model=0;
}
void dosvm_fullscreen_model_begin(struct dosvm *v)
{
    if (!v->fullscreen) return;
    sentry_clear();
    transfer_restore(v); /* a begin without its end (a VBE mode change) */
    transfer_vm=v;
    /* fx-22: the adapter differs from the model only where the guest wrote. */
    uint32_t flags=irq_save(); uint32_t pages=collect_dirty(v,false); irq_restore(flags);
    bool palette=v->fullscreen_transfer_ax==0x1007 || v->fullscreen_transfer_ax==0x1009;
    /* fx-t30-dosvga: a direct owner's registers, indexes, flip-flop and DAC
     * cursor are the adapter's, not the shadow's: read them back. The 256
     * DAC entries (768 reads) only for the services that return them or
     * derive from them (AX=1015h read register, 1017h read block, 101Bh
     * sum to gray scale); a setting service writes only what it changed
     * (vga_hardware_update compares with the model it started from), so a
     * model DAC the guest bypassed costs nothing there (review 3). */
    bool dac=v->fullscreen_transfer_ax==0x1015 || v->fullscreen_transfer_ax==0x1017 || v->fullscreen_transfer_ax==0x101B;
    transfer_memory=!service_memory_free(v->fullscreen_transfer_ax);
    if (!transfer_memory) vga_hardware_capture_registers(&v->vga,&hardware,palette,!fullscreen_direct,dac);
    else if (fullscreen_direct) (void)vga_hardware_capture_owner(&v->vga,&hardware,dirty_planes(pages),palette,dac);
    else (void)vga_hardware_capture_shadow(&v->vga,&hardware,dirty_planes(pages),0,0,palette);
    /* fx-egavideo: a DAC store (AX=1010h one entry BX, 1012h CX entries
     * from BX) compares with the entries it replaces. A direct owner loads
     * the DAC through its own ports (arch/vga_io.h), so the model's copy
     * may lag: an entry set back to the model's stale value was skipped
     * and the adapter kept the guest's (a palette restored by the BIOS
     * after the guest's own fade). Those entries are read back first. */
    if (fullscreen_direct && !dac && (v->fullscreen_transfer_ax==0x1010 || v->fullscreen_transfer_ax==0x1012)) {
        unsigned first=v->fullscreen_transfer_bx, count=v->fullscreen_transfer_ax==0x1010 ? 1u : v->fullscreen_transfer_cx;
        if (v->fullscreen_transfer_ax==0x1010) first&=255u;
        vga_hardware_read_dac(&v->vga,&hardware,first,count);
    }
    for (unsigned i=0;i<16;i++) {
        transfer_palette[i]=v->vga.attr[i];
        if (!palette) v->vga.attr[i]=PALETTE_UNKNOWN;
    }
    vga_hardware_regs_save(&transfer_regs,&v->vga);
    memcpy(transfer_damage,v->vga.dirty,sizeof(transfer_damage));
    memset(v->vga.dirty,0,sizeof(v->vga.dirty)); transfer_model=v;
    v->fullscreen_model=true;
}
void dosvm_fullscreen_model_end(struct dosvm *v)
{
    if (!v->fullscreen) { transfer_restore(v); if (transfer_vm==v) transfer_vm=0; return; }
    /* fx-egablank: what the service changed, as a VGA BIOS writes it; a
     * clock change that needs a synchronous reset loads everything. */
    bool updated=transfer_model==v && vga_hardware_update(&transfer_regs,&v->vga,v->vga.dirty,&hardware);
    if (!updated && transfer_model==v) {
        /* The full load writes the internal palette too: what the guest
         * loaded itself, where the service stored nothing. */
        uint16_t unknown=0;
        for (unsigned i=0;i<16;i++) if (v->vga.attr[i]==PALETTE_UNKNOWN) unknown|=(uint16_t)(1u<<i);
        if (unknown) vga_hardware_read_palette(&v->vga,&transfer_regs,unknown,&hardware);
        /* fx-egavideo: and the planes a registers-only transfer left on
         * the adapter alone, before the load rewrites every page. */
        if (!transfer_memory) {
            uint32_t flags=irq_save(); uint32_t pages=collect_dirty(v,false); irq_restore(flags);
            vga_hardware_read_pages(&v->vga,&hardware,dirty_planes(pages));
        }
    }
    transfer_restore(v);
    if (!updated) vga_hardware_load(&v->vga,&hardware);
    /* Model and adapter agree again: restart the dirty record. fx-egavideo:
     * not after a registers-only transfer whose update wrote no plane: the
     * model still lacks what the guest drew since the last read. */
    if (!fullscreen_revoked && (transfer_memory || !updated)) {
        uint32_t flags=irq_save(); (void)collect_dirty(v,true); fullscreen_dirty=0; irq_restore(flags);
    }
    v->fullscreen_model=false;
    if (transfer_vm==v) transfer_vm=0;
}
bool dosvm_fullscreen_aperture(struct dosvm *v, uint32_t linear, unsigned bytes, bool write)
{
    if (fullscreen_owner!=v || !v->fullscreen || v->vbe_mode || v->fullscreen_model || !fs_access()) return false;
    if (write && bytes && linear>=0xA0000 && linear<0xC0000) {
        uint32_t first=(linear-0xA0000)>>12, last=(linear+bytes-1-0xA0000)>>12;
        for (uint32_t g=first;g<=last && g<32;g++) fullscreen_dirty|=1u<<g;
    }
    return true;
}
bool dosvm_fullscreen_pinned(const struct dosvm *v)
{
    return v->fullscreen_hold || fullscreen_mode_vm==v || v->vbe_direct.copying ||
        (fullscreen_busy && (fullscreen_owner==v || transfer_vm==v));
}
bool dosvm_fullscreen_service(void) { return fullscreen_busy && fullscreen_service_task==g_current; }
static bool same_key(struct dosvm_key a, struct dosvm_key b)
{ return a.id==b.id && a.generation==b.generation; }
static void entry_error(struct dosvm_key key,int error)
{
    uint32_t flags=irq_save();
    struct dosvm *v=dosvm_lookup(key);
    if (v) { v->fullscreen_error=error; dosvm_present_notify(v); }
    irq_restore(flags);
}
static int entry_windowed(struct dosvm_key key,int reason)
{
    klog("[dosvm] fullscreen_refused vm=%u generation=%u error=%d continuation=windowed",
        key.id,key.generation,reason);
    uint32_t flags=irq_save();
    struct dosvm *v=dosvm_lookup(key);
    if (v) { v->fullscreen_refusals++; v->fullscreen_refusal=reason; }
    irq_restore(flags);
    entry_error(key,0);
    return DISPLAY_FULLSCREEN_WINDOWED;
}
bool dosvm_fullscreen_active(struct dosvm_key key)
{ return fullscreen_owner && same_key(key,fullscreen_owner->info.key); }
bool dosvm_fullscreen_vga_lease(const struct dosvm *v)
{
    /* Identity stays owned until capture/restore completes. Return requests
     * precede the hold, and power/revocation may inhibit it independently. */
    return v && fullscreen_owner==v && v->fullscreen && !fullscreen_linear &&
        !fullscreen_return && !fullscreen_revoked && !fullscreen_power && !fullscreen_busy &&
        !v->fullscreen_hold && !v->fullscreen_parked && !v->fullscreen_suspended &&
        !v->fullscreen_model && v->info.state<DOSVM_STOPPING;
}
void dosvm_fullscreen_switch(const struct task *t)
{
    bool owner=fullscreen_owner && fullscreen_owner->fullscreen &&
        !fullscreen_linear && !fullscreen_revoked && !fullscreen_return && !fullscreen_power &&
        !fullscreen_owner->fullscreen_hold && fullscreen_owner->info.state<DOSVM_STOPPING &&
        fullscreen_owner->task==t;
    /* fx-t30-dosvga: the owner's profile (arch/vga_io.h); fx-war2ret keeps
     * 3BAh/3DAh trapped on an adapter without a scanout retrace bit;
     * fx-claude-dosperf's filtered data ports follow the shadow index. */
    struct arch_vga_grant g={.owner=owner,.direct=fullscreen_direct,.status_virtual=fullscreen_status_virtual,
        .seq_extension=owner && fullscreen_owner->vga.seq_index>=ARCH_VGA_SEQ_STANDARD,
        .gc_extension=owner && fullscreen_owner->vga.gc_index>=ARCH_VGA_GC_STANDARD};
    /* fx-dosvesa: the VBE owner's linear profile, only while it runs on its
     * own task and no firmware call or display transaction pins it. */
    if (!owner && linear_ports && fullscreen_owner && fullscreen_owner->fullscreen && fullscreen_linear &&
        !fullscreen_revoked && !fullscreen_return && !fullscreen_power && !fullscreen_busy && !fullscreen_mode_vm &&
        !fullscreen_owner->fullscreen_hold && fullscreen_owner->info.state<DOSVM_STOPPING &&
        fullscreen_owner->task==t)
        g=(struct arch_vga_grant){.owner=true,.linear=true,.linear_dac=linear_dac};
    arch_vga_grant(&g);
}
static void unhold(struct dosvm *v)
{
    dosvm_client_priority(v);
    if (v->task) task_input_withdraw(v->task);
    v->fullscreen_hold=false;
    dosvm_present_notify(v);
    dosvm_idle_wake(v);
}
static bool park_released(void *arg)
{
    const struct dosvm *v=arg;
    return (!v->fullscreen_hold && !v->fullscreen_suspended && !v->window_marking && !v->clipboard_mark) || v->info.state>=DOSVM_STOPPING;
}
void dosvm_fullscreen_checkpoint(struct dosvm *v)
{
    if (!v->fullscreen_hold && !v->fullscreen_suspended && !v->window_marking && !v->clipboard_mark) return;
    uint32_t flags=irq_save();
    dosvm_pit_sync(v);
    dosvm_opl_sync(v);
    v->fullscreen_park_tick=g_ticks;
    uint64_t cycles=dosvm_perf_clock();
    v->fullscreen_parked=true;
    dosvm_audio_suspend(v,true);
    irq_restore(flags);
    /* fx-22: a suspended VM is not scheduled (VMM Suspend_VM; VPICD
     * simulates no interrupt into it). The former 1 ms sleep loop kept the
     * focused VM runnable, with its pending virtual IRQ urgent, every tick:
     * each wake preempted the switch transaction at its next safe point
     * (e831e685: a 226 ms capture took 2230 ms). Unhold, stop and resume
     * wake this queue; the bound covers a resume path without a wake. */
    while (!park_released(v))
        (void)kwait_wait_until(&v->wake,park_released,v,deadline_after_ms(FS_PARK_RECHECK_MS));
    flags=irq_save();
    uint64_t paused=g_ticks-v->fullscreen_park_tick;
    cycles=dosvm_perf_clock()-cycles;
    /* fx-biosvm2: sleeping in a display transaction is not guest ISR
     * execution. Preserve the remaining 50 ms completion guard and its
     * exact IRET/trampoline records, including a refused mode switch. */
    for (unsigned irq=0;irq<16;irq++)
        if (v->irq.rm[irq].active) v->irq.rm[irq].tick+=paused;
    for (unsigned i=0;i<v->dpmi.depth;i++) {
        struct dpmi_record *r=&v->dpmi.rec[i];
        if ((r->flags&DPMI_RF_HWINT) && r->isr_measured) {
            r->isr_tick+=paused;
            r->isr_tsc+=cycles;
        }
    }
    dosvm_pit_sync(v); /* discard the park, including an unserviced HLT */
    dosvm_opl_sync(v);
    /* fx-duke3daudio: the vm-clock worker need not have run during BIOS
     * calls. Retire only its still-unserviced parked interval before
     * clearing parked; otherwise its next turn advances DMA by that gap.
     * Keep pre-park elapsed time and BIOS wall time, without double-counting
     * intervals the worker already retired in dosvm_clock_turn. */
    uint64_t unserviced=g_ticks-v->ticks;
    if (unserviced>paused) unserviced=paused;
    v->ticks+=unserviced;
    v->clock_ms+=unserviced;
    v->parked_ms+=unserviced;
    v->fullscreen_parked=false;
    dosvm_audio_suspend(v,false);
    irq_restore(flags);
}
static int park(struct dosvm *v,unsigned timeout)
{
    v->fullscreen_hold=true;
    dosvm_idle_wake(v);
    uint32_t flags=irq_save(); dosvm_fullscreen_switch(g_current); irq_restore(flags);
    uint64_t began=g_ticks;
    int e=0;
    while (v->started && v->task && task_alive(v->task) &&
           !v->fullscreen_parked) {
        /* fx-22: never tear the VM's own synthetic VGA BIOS transfer (a mode
         * set when Quake quits): it keeps the adapter until it ends, bounded. */
        unsigned limit=transfer_vm==v && timeout<FS_PARK_TRANSFER_MS ? FS_PARK_TRANSFER_MS : timeout;
        if (g_ticks-began>=limit) { e=-EBUSY; break; }
        task_sleep_ms(1);
    }
    if (fullscreen_owner==v) fullscreen_revoked=true;
    return e;
}
static int map_aperture(struct dosvm *v, bool grant)
{
    if (fullscreen_linear) return 0; /* VBE revocation owns its separate PTE set */
    uint32_t *pd=P2V(v->as.pd_phys);
    if (!(pd[0]&PTE_P)) return -EFAULT;
    uint32_t *pt=P2V(pd[0]&~0xFFFu);
    for (unsigned i=0;i<32;i++) {
        uint32_t a=0xA0000+i*PAGE_SIZE;
        /* All 32 PTEs already exist. as_map intentionally accepts RAM flags
         * only; physical VGA must retain UC cache attributes and ownership
         * of these borrowed frames must never reach as_destroy. */
        pt[a>>12]=grant ? a|PTE_P|PTE_U|PTE_W|PTE_PCD|PTE_PWT : fullscreen_ptes[i];
        if (read_cr3()==v->as.pd_phys) invlpg(a);
    }
    return 0;
}
#define FS_MODE_RETRY_MS DOSVM_VBE_MODE_RETRY_MS
static const struct task *fullscreen_mode_service;
static uint64_t fullscreen_mode_tick,fullscreen_mode_cycles;
static void mode_clock_resume(struct dosvm *v)
{
    /* Same fx-biosvm2 guard policy as fullscreen_checkpoint: firmware and
     * display waits are not execution inside a guest IRQ handler. */
    uint32_t flags=irq_save();
    uint64_t paused=g_ticks-fullscreen_mode_tick;
    uint64_t cycles=dosvm_perf_clock()-fullscreen_mode_cycles;
    for (unsigned irq=0;irq<16;irq++)
        if (v->irq.rm[irq].active) v->irq.rm[irq].tick+=paused;
    for (unsigned i=0;i<v->dpmi.depth;i++) {
        struct dpmi_record *r=&v->dpmi.rec[i];
        if ((r->flags&DPMI_RF_HWINT) && r->isr_measured) {
            r->isr_tick+=paused; r->isr_tsc+=cycles;
        }
    }
    irq_restore(flags);
}
/* The guest's BIOS continuation owns this pin, separately from a sleeping
 * display worker. It closes old direct mappings before any buffer clear or
 * geometry change, and never releases the provider's desktop snapshot. */
int dosvm_fullscreen_mode_begin(struct dosvm *v)
{
    if (fullscreen_owner==v) linear_close(v); /* fx-dosvesa: the guest's DAC before the mode set */
    uint32_t flags=irq_save();
    if (fullscreen_owner!=v || !v->fullscreen) { irq_restore(flags); return 0; }
    fullscreen_mode_vm=v;
    v->fullscreen_hold=true;
    fullscreen_mode_tick=g_ticks; fullscreen_mode_cycles=dosvm_perf_clock();
    irq_restore(flags);
    uint64_t until=deadline_after_ms(FS_MODE_RETRY_MS);
    while (!dosvm_vbe_direct_revoke(v) || fullscreen_busy) {
        if (deadline_passed(until)) {
            v->fullscreen_error=-ETIMEDOUT;
            fullscreen_return=true; return_cause(DOSVM_FS_PRESENT_ERROR);
            v->fullscreen_hold=true; arch_vga_io(false);
            mode_clock_resume(v);
            fullscreen_mode_vm=0;
            display_fullscreen_return_request();
            return -ETIMEDOUT;
        }
        task_sleep_ms(1);
    }
    fullscreen_busy=true;
    fullscreen_mode_service=fullscreen_service_task;
    fullscreen_service_task=g_current;
    sentry_clear();
    dosvm_vga_sync(v,true); /* close a bank window using the old geometry */
    if (!fullscreen_linear) {
        v->fullscreen_transfer_ax=0;
        dosvm_fullscreen_model_begin(v);
        transfer_restore(v);
        sr_guard_restore(v->info.key);
    }
    arch_vga_io(false);
    int e=map_aperture(v,false); /* uses the OLD transport kind */
    fullscreen_model_changed=true; fullscreen_revoked=true;
    v->fullscreen_model=true; /* BIOS memory cycles address the shadow */
    if (transfer_vm==v) transfer_vm=0;
    return e;
}
/* Register-only VBE services can sleep inside a BIOS retrace wait. Pin the
 * owner so the display worker and Alt+Enter cannot restore its adapter while
 * that firmware continuation runs. Mode transactions already own this pin. */
static bool fullscreen_dac_cursor;
int dosvm_fullscreen_vbe_begin(struct dosvm *v)
{
    uint64_t until=deadline_after_ms(FS_MODE_RETRY_MS);
    for (;;) {
        uint32_t flags=irq_save();
        /* Firmware owns its DAC cursors, including on a failed call. */
        fullscreen_dac_cursor=false;
        if (fullscreen_busy && fullscreen_service_task==g_current) { irq_restore(flags);return 0; }
        if (fullscreen_owner!=v || !v->fullscreen) { irq_restore(flags);return 0; }
        if (!fullscreen_busy && !fullscreen_mode_vm) {
            fullscreen_busy=true;fullscreen_service_task=g_current;v->fullscreen_hold=true;
            /* fx-dosvesa: firmware never runs on the owner's linear grant. */
            if (v->task==g_current) dosvm_fullscreen_switch(g_current);
            /* S3 RE046-B section 3; X.Org SavageSave/SavageWriteMode:
             * save SR08, unlock with 06h, restore the saved lock last.
             * The pin excludes the guest and the worker across sleeping
             * firmware. Nested begin/end calls share this outer handoff.
             * See docs/validation/fx-cxrevsr08.md. */
            fs_sr_firmware=fs_sr_armed;
            if (fs_sr_firmware) {
                fs_sr_guest_index=hardware.in(hardware.arg,0x3C4);
                fs_sr_guest_lock=sr_read(0x08);
                sr_write(0x08,0x06);
                hardware.out(hardware.arg,0x3C4,fs_sr_guest_index);
            }
            irq_restore(flags);return 1;
        }
        irq_restore(flags);
        if (deadline_passed(until)) return -EAGAIN;
        task_sleep_ms(1);
    }
}
void dosvm_fullscreen_vbe_end(struct dosvm *v,int acquired)
{
    uint32_t flags=irq_save();
    fullscreen_dac_cursor=false;
    if (acquired!=1) { irq_restore(flags);return; }
    if (fs_sr_firmware) {
        sr_write(0x08,fs_sr_guest_lock);
        hardware.out(hardware.arg,0x3C4,fs_sr_guest_index);
        fs_sr_firmware=false;
    }
    bool failed=fullscreen_owner==v && v->fullscreen_error;
    if (failed) {
        fullscreen_return=true; return_cause(DOSVM_FS_PRESENT_ERROR);
        arch_vga_io(false);
    }
    fullscreen_busy=false;fullscreen_service_task=0;
    irq_restore(flags);
    if (!failed) unhold(v);
    flags=irq_save();
    if (!failed && v->task==g_current) dosvm_fullscreen_switch(g_current); /* fx-dosvesa: reopen */
    irq_restore(flags);
    /* A failed pitch rollback must not resume a guest against an unknown
     * scanout. The worker revokes aliases and restores the desktop in order. */
    if (failed) { display_fullscreen_return_request();dosvm_present_notify(v); }
}
bool dosvm_fullscreen_vbe_status(struct dosvm *v,uint8_t *status)
{
    if (!v->vbe_hardware || !v->fullscreen || fullscreen_owner!=v || fullscreen_busy ||
        fullscreen_revoked || fullscreen_return || v->fullscreen_hold || (vm_u16(v->vbe_hw_info)&0x20)) return false;
    *status=inb(0x3DA);return true;
}
/* The DAC and mask last loaded into the adapter by the VBE transport. */
static uint8_t fullscreen_dac[256][3],fullscreen_mask;
static unsigned fullscreen_dac_bits,fullscreen_guest_dac_bits;
static uint8_t fullscreen_dac_index,fullscreen_dac_component;
static uint8_t dac_native(const struct dosvm *v,uint8_t c)
{
    if (v->vga.dac_bits==8) return fullscreen_dac_bits==8 ? c : c>>2;
    return fullscreen_dac_bits==8 ? (uint8_t)((c<<2)|(c>>4)) : c;
}
/* One short atomic transaction couples guest shadow, native-width output
 * and transport cache. The display worker may have disturbed the hardware
 * cursor since the last guest component; replay only that entry's prefix. */
bool dosvm_fullscreen_dac_write(struct dosvm *v, uint16_t port, uint8_t byte)
{
    if (v->vbe_hardware && (vm_u16(v->vbe_hw_info)&0x20)) return false;
    if (!v->fullscreen || !v->vbe_mode) return false;
    uint32_t flags=irq_save();
    if (fullscreen_owner!=v || !v->fullscreen || !fullscreen_linear || fullscreen_revoked ||
        fullscreen_return || !fs_access() || (fullscreen_dac_bits!=6 && fullscreen_dac_bits!=8)) {
        irq_restore(flags); return false;
    }
    if (v->vbe_hardware) fullscreen_dac_bits=display_fullscreen_dac_bits();
    cvga_state *g=&v->vga;
    uint32_t before=g->display_changes;
    if (port==0x3C6) { outb(port,byte); fullscreen_mask=byte; }
    else if (port==0x3C8) {
        outb(port,byte); fullscreen_dac_index=byte; fullscreen_dac_component=0; fullscreen_dac_cursor=true;
    } else if (port==0x3C9) {
        if (!fullscreen_dac_cursor || fullscreen_dac_index!=g->dac_index || fullscreen_dac_component!=g->dac_component) {
            outb(0x3C8,g->dac_index);
            for (unsigned k=0;k<g->dac_component;k++) outb(0x3C9,dac_native(v,g->dac_pending[k]));
        }
        byte&=g->dac_bits==8 ? 255 : 63;
        outb(port,dac_native(v,byte));
        fullscreen_dac_index=g->dac_index; fullscreen_dac_component=g->dac_component;
        if (++fullscreen_dac_component==3) { fullscreen_dac_component=0; fullscreen_dac_index++; }
        fullscreen_dac_cursor=true;
    } else { irq_restore(flags); return false; }
    uint8_t index=g->dac_index,component=g->dac_component;
    vga_written_port(&v->video_written,g,port,byte); /* fx-egavideo round 2 */
    cvga_write_port(g,port,byte);
    if (port==0x3C9 && component==2) memcpy(fullscreen_dac[index],g->dac[index],3);
    if (before!=g->display_changes) fullscreen_palette_frame=true;
    /* Do not consume display_changes here: another model/BIOS palette
     * change can still be awaiting the worker. Its cache comparison is cheap. */
    irq_restore(flags);
    return true;
}
/* True when an effective palette change (DAC entries or DAC mask differing
 * from the adapter's) was loaded. vga.display_changes also counts CRTC,
 * sequencer and graphics register writes, which this transport does not
 * scan out: they load nothing and are no frame evidence (Codex review of
 * 1bb063bd0, P2: a CRTC cursor-register loop held the first-frame credit). */
/* fx-e500dos: this entry's firmware refused VBE Function 09h; a
 * VGA-compatible mode's palette goes through the DAC ports instead. */
static bool linear_palette_ports;
/* fx-e500dos round 2 (review F4): the 3C8h/3C9h fallback also needs a
 * VGA-compatible controller, VbeInfoBlock Capabilities D1 clear (VBE 3.0
 * p. 26), as biosvm.c biosvm_video_text requires; the mode itself is
 * VGA compatible when ModeAttributes D5 is clear (VBE 3.0 p. 30). */
static bool linear_vga_mode(const struct dosvm *v)
{
    return v->vbe_hardware && !(vm_u16(v->vbe_hw_info)&0x20);
}
static bool linear_vga_ports(const struct dosvm *v)
{
    return linear_vga_mode(v) && (g_boot.flags&CBI_F_VBE_CTRL_VALID) && !(g_boot.vbe_ctrl[10]&2);
}
/* fx-e500dos round 3 (review 2 N1): whether the worker loads this full
 * screen's palette through 3C8h/3C9h. The VBE 2.0 protected-mode palette
 * entry (Function 0Ah, dosvm_vga_vbe.c dosvm_vbe_pm_palette) then skips the
 * refusing firmware and only updates the guest's model, which
 * linear_palette loads at the adapter's width. refused: the firmware has
 * just refused 4F09h for this call; the next linear_palette asks again
 * and takes the ports if it is refused there too. */
bool dosvm_fullscreen_palette_ports(const struct dosvm *v,bool refused)
{
    if (!v->fullscreen || !v->vbe_hardware || !linear_vga_ports(v)) return false;
    const struct dos_video_mode *m=dos_video_mode(v->vbe_mode);
    return m && m->bpp==8 && (refused || linear_palette_ports);
}
static bool linear_palette(struct dosvm *v,bool force)
{
    const struct dos_video_mode *m=dos_video_mode(v->vbe_mode);
    if (!m || m->bpp!=8) return false;
    /* fx-e500dos round 2 (review F1): the firmware holds the DAC width; a
     * guest's own 4F08h changes it (display.c records the answer), so read
     * it here as dosvm_fullscreen_dac_write does. A cached 6 after the
     * guest selected 8 bits reloaded every palette change at a quarter of
     * its intensity (c>>2) on every firmware-video machine. */
    unsigned bits=v->vbe_hardware ? display_fullscreen_dac_bits() : fullscreen_dac_bits;
    if (bits!=6 && bits!=8) return false;
    if (!force && fullscreen_palette==v->vga.display_changes) return false;
    bool width=bits==fullscreen_dac_bits;
    fullscreen_dac_bits=bits;
    uint32_t changes=v->vga.display_changes;
    if (!force && width && fullscreen_guest_dac_bits==v->vga.dac_bits && fullscreen_mask==v->vga.dac_mask &&
        !memcmp(fullscreen_dac,v->vga.dac,sizeof(fullscreen_dac))) { fullscreen_palette=changes; return false; }
    bool vga=linear_vga_mode(v), vga_ports=linear_vga_ports(v);
    if (v->vbe_hardware && !(vga && linear_palette_ports)) {
        uint8_t palette[1024];
        /* fx-e500dos: entries at the adapter's width (dac_native), which
         * can stay narrower than the guest's (dosvm_vga_vbe.c vbe_restore_dac). */
        for (unsigned i=0;i<256;i++) {
            unsigned index=vga ? i : i&v->vga.dac_mask;
            for (unsigned k=0;k<3;k++) palette[4*i+k]=dac_native(v,v->vga.dac[index][2-k]);
            palette[4*i+3]=0;
        }
        struct biosvm_regs r={.eax=0x4F09,.ecx=256};
        int e=display_fullscreen_vbe(&r,palette,sizeof(palette));
        fullscreen_dac_cursor=false;
        /* fx-e500dos: a VGA-compatible mode (ModeAttributes D5 clear, VBE
         * 3.0 p. 30) keeps its DAC at 3C8h/3C9h, where the guest's own port
         * writes already go (dosvm_fullscreen_dac_write). A firmware without
         * Function 09h (VBE 2.0+) is loaded there, once decided per entry. */
        if (!e && (uint16_t)r.eax!=0x004F && vga_ports) {
            linear_palette_ports=true;
            klog("[dosvm] fullscreen_palette vm=%u generation=%u fn=4f09 ax=%04x decision=dac-ports",
                v->info.key.id,v->info.key.generation,(unsigned)(uint16_t)r.eax);
        } else if (e || (uint16_t)r.eax!=0x004F) { v->fullscreen_error=e ? e : -EOPNOTSUPP;return false; }
    }
    if (v->vbe_hardware && !(vga && linear_palette_ports)) {
        if (vga) {
            uint32_t flags=irq_save();
            outb(0x3C6,v->vga.dac_mask);
            irq_restore(flags);
        }
        memcpy(fullscreen_dac,v->vga.dac,sizeof(fullscreen_dac));
        fullscreen_mask=v->vga.dac_mask;fullscreen_guest_dac_bits=v->vga.dac_bits;
        fullscreen_palette=changes;return true;
    }
    uint32_t flags=irq_save();
    outb(0x3C6,v->vga.dac_mask); fullscreen_mask=v->vga.dac_mask;
    irq_restore(flags);
    /* Convert the guest's selected precision to the provider's verified CLUT. */
    for (unsigned i=0;i<256;i++) {
        flags=irq_save();
        outb(0x3C8,(uint8_t)i);
        for (unsigned k=0;k<3;k++) {
            uint8_t c=v->vga.dac[i][k];outb(0x3C9,dac_native(v,c)); fullscreen_dac[i][k]=c;
        }
        fullscreen_dac_cursor=false;
        irq_restore(flags);
    }
    fullscreen_palette=changes; fullscreen_guest_dac_bits=v->vga.dac_bits;
    return true;
}
/* fx-gamesquit round 3 (lead decision 3): what a full-screen DOS session's
 * scanout shows, for the SSH screen read-back (display_present.c
 * display_capture_system): its packed VBE mode, which the linear transport
 * keeps in the display's framebuffer, and in an 8-bit mode the colour of
 * every index as the DAC shows it. The table is the copy of what the last
 * loads put on the DAC (fullscreen_dac at the guest's precision then,
 * fullscreen_mask), converted as each load converted it (4F09h and the
 * port path both through dac_native, fx-e500dos) and expanded from a
 * six-bit DAC by bit replication, as the window presenter expands the same
 * guest DAC (vga_presenter.c pack, dosvm_vga.c rgb). 0, or:
 * -EOPNOTSUPP: no linear full screen (a VGA mode's pixels are the adapter's
 *   planes, held by the owner; nothing was loaded yet);
 * -EBUSY: a transition is in flight, or the owner holds the DAC ports
 *   (linear_stale: the adapter may hold colours this copy never saw; reading
 *   them back disturbs a triplet the guest is writing, which only the
 *   reclaim at a stopped guest does, linear_dac_capture). */
int dosvm_fullscreen_capture_info(uint16_t *mode, uint32_t lut[256])
{
    uint32_t flags=irq_save();
    struct dosvm *v=fullscreen_owner;
    const struct dos_video_mode *m=v && v->fullscreen && fullscreen_linear ? dos_video_mode(v->vbe_mode) : 0;
    int e=0;
    if (!m) e=-EOPNOTSUPP;
    else if (fullscreen_return || fullscreen_revoked || fullscreen_power || fullscreen_busy || v->fullscreen_hold ||
             v->fullscreen_suspended) e=-EBUSY;
    else if (m->bpp==8 && ((fullscreen_dac_bits!=6 && fullscreen_dac_bits!=8) ||
             (fullscreen_guest_dac_bits!=6 && fullscreen_guest_dac_bits!=8))) e=-EOPNOTSUPP;
    if (!e) {
        *mode=v->vbe_mode;
        /* fx-gamesquit round 4: the owner holds the DAC ports, so only the
         * adapter knows its colours: 1 asks for dosvm_fullscreen_dac_snapshot. */
        if (m->bpp==8 && lut && linear_stale) e=1;
        else if (m->bpp==8 && lut) {
            unsigned hw=fullscreen_dac_bits, guest=fullscreen_guest_dac_bits;
            for (unsigned i=0;i<256;i++) {
                const uint8_t *c=fullscreen_dac[i&fullscreen_mask];
                uint32_t colour=0;
                for (unsigned k=0;k<3;k++) {
                    unsigned loaded;
                    if (guest==8) loaded=hw==8 ? c[k] : c[k]>>2;
                    else loaded=hw==8 ? (unsigned)((c[k]<<2)|(c[k]>>4)) : c[k]&63u;
                    unsigned shown=hw==8 ? loaded : (loaded<<2)|(loaded>>4);
                    colour=colour<<8|shown;
                }
                lut[i]=colour;
            }
        }
    }
    irq_restore(flags);
    return e;
}
/* fx-gamesquit round 4 (lead decision 2): screen snapshots of full screens
 * whose picture only the adapter holds: VGA modes (13h, Mode X and the
 * other planar layouts, the direct and the filtered profile) and packed
 * VBE modes whose owner holds the DAC ports (linear_stale). The owner is
 * parked for the snapshot as a VGA state save parks it (Windows 98's VDD
 * reads the state back while the VM is not running, Microsoft Q75008),
 * without revoking anything: it resumes on the same adapter, ports and
 * aperture. Only what the picture needs is read while it waits: the
 * registers, the DAC, and the plane bytes scanout reads in pages the guest
 * wrote since the model last matched the adapter (fullscreen_dirty, as the
 * return's capture); the other bytes come from the model. The hold is
 * bounded: FS_SNAPSHOT_PARK_MS for the park (a guest that does not reach a
 * checkpoint keeps running and the shot is refused with -EBUSY), then the
 * reads. Known limits, shared with the return's capture and Windows 98: a
 * DAC triplet half written at the park restarts at its index, and the VGA
 * latches afterwards hold the last byte read (no latch readback exists). */
#define FS_SNAPSHOT_PARK_MS 100u
#define FS_SNAPSHOT_MAX_WIDTH 2048u
struct dosvm_vga_snapshot {
    cvga_state vga;
    uint8_t used[4][CVGA_PLANE_SIZE/8];
    uint32_t lut[256];
    uint8_t line[FS_SNAPSHOT_MAX_WIDTH];
    unsigned width, height;
};
size_t dosvm_vga_snapshot_bytes(void) { return sizeof(struct dosvm_vga_snapshot); }
static uint64_t snapshot_park_ms, snapshot_hold_ms;
static uint32_t snapshot_read_bytes;
/* Hold and wait for the owner's checkpoint; the caller holds fullscreen_busy
 * as fullscreen_service_task. */
static int snapshot_park(struct dosvm *v)
{
    v->fullscreen_hold=true;
    dosvm_idle_wake(v);
    uint64_t began=g_ticks;
    int e=0;
    /* Already parked (a snapshot just released it and it has not run yet):
     * it stays stopped under the new hold. */
    while (!v->fullscreen_parked) {
        if (!v->started || !v->task || !task_alive(v->task) || v->info.state>=DOSVM_STOPPING ||
            fullscreen_return || fullscreen_revoked || fullscreen_power || g_ticks-began>=FS_SNAPSHOT_PARK_MS) {
            e=-EBUSY; break;
        }
        task_sleep_ms(1);
    }
    snapshot_park_ms=g_ticks-began;
    return e;
}
static int snapshot_begin(struct dosvm **owner, bool vga)
{
    uint32_t flags=irq_save();
    struct dosvm *v=fullscreen_owner;
    int e=0;
    if (!v || !v->fullscreen || fullscreen_linear==vga) e=-EOPNOTSUPP;
    else if (fullscreen_busy || fullscreen_return || fullscreen_revoked || fullscreen_power || fullscreen_mode_vm ||
             transfer_vm || v->fullscreen_hold || v->fullscreen_suspended ||
             v->fullscreen_model || fullscreen_model_changed || v->vbe_direct.copying ||
             v->info.state>=DOSVM_STOPPING || (vga && !fullscreen_mapping)) e=-EBUSY;
    else { fullscreen_busy=true; fullscreen_service_task=g_current; *owner=v; }
    irq_restore(flags);
    snapshot_park_ms=snapshot_hold_ms=0; snapshot_read_bytes=0;
    return e;
}
static void snapshot_end(struct dosvm *v, uint64_t held_since)
{
    snapshot_hold_ms=g_ticks-held_since;
    uint32_t flags=irq_save();
    v->fullscreen_hold=false;
    fullscreen_busy=false; fullscreen_service_task=0;
    irq_restore(flags);
    dosvm_idle_wake(v); /* dosvm_fullscreen_checkpoint resumes the guest */
}
static uint32_t snapshot_colour(unsigned c, unsigned bits)
{
    return bits==8 ? (c&255u) : (((c&63u)<<2)|((c&63u)>>4));
}
/* A VGA-mode full screen: s receives the adapter's picture (width, height:
 * the geometry's rows, repeated scanlines removed). 0, -EOPNOTSUPP (no VGA
 * full screen, or a text mode: their cells need the odd/even layout the
 * full transfers handle, fx-fstext), -EBUSY (a transition, or the owner did
 * not park in time). */
int dosvm_fullscreen_vga_snapshot(struct dosvm_vga_snapshot *s, unsigned *width, unsigned *height)
{
    struct dosvm *v=0;
    int e=snapshot_begin(&v,true);
    if (e) return e;
    struct fs_boost boost=boost_begin();
    e=snapshot_park(v);
    uint64_t held=g_ticks;
    cvga_geometry g={0};
    if (!e && (fullscreen_return || fullscreen_revoked || fullscreen_power)) e=-EBUSY;
    if (!e) {
        /* The model: the filtered owner's exact registers and cursors, and
         * the planes as of the last full synchronisation. */
        memcpy(&s->vga,&v->vga,sizeof(s->vga));
        bool shadow=!fullscreen_direct;
        vga_hardware_snapshot_registers(&s->vga,&hardware,shadow,v->vga.dac_bits==8,false);
        if (!cvga_get_geometry(&s->vga,&g) || g.text || !g.width || !g.height ||
            g.width>FS_SNAPSHOT_MAX_WIDTH || g.height>2048u) e=-EOPNOTSUPP;
        /* 16-colour layouts look their pixels up in the internal palette,
         * which the direct owner writes itself (3C0h is its own): it reads
         * back only with the display disabled, for the 16 reads. */
        else if (!shadow && ((s->vga.gc[5]>>5)&3)<2)
            vga_hardware_snapshot_registers(&s->vga,&hardware,false,v->vga.dac_bits==8,true);
    }
    if (!e) {
        memset(s->used,0,sizeof(s->used));
        if (!cvga_scanout_bytes(&s->vga,s->used)) e=-EOPNOTSUPP;
    }
    if (!e) {
        uint16_t stale=dirty_planes(collect_dirty(v,false));
        for (unsigned p=0;p<4;p++)
            for (unsigned page=0;page<CVGA_PLANE_SIZE/4096u;page++)
                if (!(stale&(1u<<page))) memset(&s->used[p][page*512u],0,512u);
        snapshot_read_bytes=vga_hardware_snapshot_bytes(&s->vga,&hardware,s->used);
    }
    struct dosvm_key key=v->info.key;
    snapshot_end(v,held);
    boost_end(&boost);
    if (!e) {
        unsigned bits=s->vga.dac_bits==8 ? 8 : 6;
        for (unsigned i=0;i<256;i++)
            s->lut[i]=snapshot_colour(s->vga.dac[i][0],bits)<<16|snapshot_colour(s->vga.dac[i][1],bits)<<8|
                      snapshot_colour(s->vga.dac[i][2],bits);
        if (g.blank) for (unsigned i=0;i<256;i++) s->lut[i]=0; /* black, not DAC[0] (cvga_geometry) */
        s->width=g.width; s->height=g.height; *width=g.width; *height=g.height;
    }
    klog("[dosvm] fullscreen_snapshot vm=%u generation=%u kind=vga width=%u height=%u park_ms=%llu hold_ms=%llu bytes=%u profile=%s result=%d",
        key.id,key.generation,g.width,g.height,snapshot_park_ms,snapshot_hold_ms,snapshot_read_bytes,
        fullscreen_direct ? "hardware" : "shadow",e);
    return e;
}
/* Row y of a snapshot as XRGB8888 (s->width pixels). */
int dosvm_vga_snapshot_row(struct dosvm_vga_snapshot *s, unsigned y, uint32_t *xrgb)
{
    if (y>=s->height || cvga_render_row8(&s->vga,y,s->line,sizeof(s->line),0)!=s->width) return -EIO;
    for (unsigned x=0;x<s->width;x++) xrgb[x]=s->lut[s->line[x]];
    return 0;
}
/* A packed 8-bit VBE full screen whose owner holds the DAC ports: the
 * colour of every index as the adapter's DAC shows it, read with the owner
 * parked, the ports left granted. The read is linear_dac_capture's
 * (16-entry slices re-selecting the read address; the write index restored)
 * into this table only: the model and fullscreen_dac stay as they were, so
 * nothing is reclaimed. 0, -EOPNOTSUPP (no such full screen), -EBUSY. */
int dosvm_fullscreen_dac_snapshot(uint32_t lut[256])
{
    struct dosvm *v=0;
    int e=snapshot_begin(&v,false);
    if (e) return e;
    const struct dos_video_mode *m=dos_video_mode(v->vbe_mode);
    struct fs_boost boost=boost_begin();
    if (!m || m->bpp!=8 || (fullscreen_dac_bits!=6 && fullscreen_dac_bits!=8)) e=-EOPNOTSUPP;
    else e=snapshot_park(v);
    uint64_t held=g_ticks;
    if (!e && (fullscreen_return || fullscreen_revoked || fullscreen_power)) e=-EBUSY;
    uint8_t dac[256][3], mask=0xFF;
    bool stale=false;
    if (!e) {
        uint32_t flags=irq_save();
        uint8_t index=0;
        stale=linear_stale;
        if (stale) { index=inb(0x3C8); mask=inb(0x3C6); }
        irq_restore(flags);
        if (stale) {
            for (unsigned i=0;i<256;i+=16) {
                flags=irq_save();
                outb(0x3C7,(uint8_t)i);
                for (unsigned j=i;j<i+16;j++) for (unsigned k=0;k<3;k++) dac[j][k]=inb(0x3C9);
                irq_restore(flags);
            }
            flags=irq_save(); outb(0x3C8,index); irq_restore(flags);
        }
    }
    struct dosvm_key key=v->info.key;
    snapshot_end(v,held);
    boost_end(&boost);
    if (!e && !stale) e=-EAGAIN; /* reclaimed meanwhile: capture_info has the table again */
    if (!e)
        for (unsigned i=0;i<256;i++) {
            const uint8_t *c=dac[i&mask];
            lut[i]=snapshot_colour(c[0],fullscreen_dac_bits)<<16|snapshot_colour(c[1],fullscreen_dac_bits)<<8|
                   snapshot_colour(c[2],fullscreen_dac_bits);
        }
    klog("[dosvm] fullscreen_snapshot vm=%u generation=%u kind=dac mode=%03x park_ms=%llu hold_ms=%llu result=%d",
        key.id,key.generation,(unsigned)v->vbe_mode,snapshot_park_ms,snapshot_hold_ms,e);
    return e;
}
/* fx-dosvesa: the model's DAC cursor onto the adapter before the owner takes
 * the DAC ports (vga_hardware.c indexes() order: the write index under a
 * read cursor, the cursor, then the components already transferred). */
static void linear_dac_cursor(const cvga_state *g)
{
    if (g->dac_read_mode) outb(0x3C8,g->dac_write_index);
    outb(g->dac_read_mode ? 0x3C7 : 0x3C8,g->dac_index);
    for (unsigned k=0;k<g->dac_component && k<3;k++) {
        if (g->dac_read_mode) (void)inb(0x3C9);
        else outb(0x3C9,g->dac_pending[k]);
    }
}
/* The adapter's DAC, mask and write index into the model. The guest is
 * stopped at an instruction boundary (a service call, a trapped access) or
 * parked. A triplet half written at that moment cannot be read back and
 * restarts at its index, as the direct VGA profile's capture and Windows 98
 * (vga_hardware.c read_registers). Each 16-entry slice re-selects its read
 * address, so an interrupt between slices cannot shift the readback. */
static void linear_dac_capture(struct dosvm *v)
{
    cvga_state *g=&v->vga;
    uint8_t mask=g->dac_bits==8 ? 255 : 63;
    uint32_t flags=irq_save();
    uint8_t index=inb(0x3C8);
    g->dac_mask=inb(0x3C6);
    irq_restore(flags);
    for (unsigned i=0;i<256;i+=16) {
        flags=irq_save();
        outb(0x3C7,(uint8_t)i);
        for (unsigned j=i;j<i+16;j++) for (unsigned k=0;k<3;k++) g->dac[j][k]=inb(0x3C9)&mask;
        irq_restore(flags);
    }
    flags=irq_save();
    outb(0x3C8,index);
    g->dac_index=g->dac_write_index=index; g->dac_component=0; g->dac_read_mode=0;
    /* Status reads went to the adapter: its AC flip-flop was reset by the
     * guest's last one, as every AC access sequence begins (IBM VGA). */
    g->attr_data_phase=0;
    memcpy(fullscreen_dac,g->dac,sizeof(fullscreen_dac));
    fullscreen_mask=g->dac_mask; fullscreen_guest_dac_bits=g->dac_bits;
    fullscreen_dac_index=index; fullscreen_dac_component=0; fullscreen_dac_cursor=true;
    g->display_changes++; fullscreen_palette=g->display_changes;
    irq_restore(flags);
}
/* Close the linear profile; read the DAC back when the owner held it. The
 * caller's context excludes the owner's execution (its own trap or service
 * call, or a park). */
static void linear_close(struct dosvm *v)
{
    if (!linear_ports && !linear_stale) return;
    uint32_t flags=irq_save();
    bool stale=linear_stale;
    linear_ports=false; /* the next switch (or the one below) denies the ports */
    if (v && v->task==g_current) dosvm_fullscreen_switch(g_current);
    irq_restore(flags);
    if (stale && v) { linear_dac_capture(v); linear_reclaims++; }
    linear_stale=false; linear_dac=false;
}
/* A guest service that reads or writes the model's DAC (INT 10h other than
 * the 4F07h display start, the PM palette entry) first takes it back. */
void dosvm_fullscreen_linear_reclaim(struct dosvm *v)
{
    if (fullscreen_owner!=v || (!linear_ports && !linear_stale)) return;
    linear_close(v);
}
/* A trapped or monitor-retired access to a port the linear profile grants
 * (a burst after another exit, the window between a return request and the
 * park) goes straight to the adapter, byte for byte, as the direct VGA
 * profile does in dosvm_fullscreen_port. */
bool dosvm_fullscreen_linear_port(struct dosvm *v, unsigned port, bool write, uint8_t *byte)
{
    if (!linear_ports || fullscreen_owner!=v) return false;
    bool status=port==0x3BA || port==0x3DA;
    if (!status && !(linear_dac && port>=0x3C6 && port<=0x3C9)) return false;
    uint32_t flags=irq_save();
    bool access=fs_access();
    if (access) { if (write) outb((uint16_t)port,*byte); else *byte=inb((uint16_t)port); }
    irq_restore(flags);
    return access;
}
/* The display worker opens the profile once the owner's first frame is out
 * and the adapter's DAC equals the model's (linear_palette just ran). */
static void linear_grant(struct dosvm *v)
{
    const struct dos_video_mode *m=dos_video_mode(v->vbe_mode);
    /* linear_stale without linear_ports: a read-back is still running in the
     * owner's preempted service call; the next poll retries. */
    if (linear_ports || linear_stale || !m || !v->vbe_hardware || display_fullscreen_native() ||
        (vm_u16(v->vbe_hw_info)&0x20) || !fullscreen_frame_seen || fullscreen_return ||
        fullscreen_revoked || fullscreen_power || fullscreen_mode_vm || v->fullscreen_hold ||
        v->fullscreen_suspended || v->fullscreen_model || v->fullscreen_error ||
        v->vbe_direct.revoking || v->vbe_direct.copying || v->info.state>=DOSVM_STOPPING) return;
    bool dac=m->bpp==8 && linear_reclaims<FS_LINEAR_DAC_RECLAIMS;
    /* The guest writes the adapter's width itself: only when both agree
     * (dac_native would otherwise convert every component). */
    if (dac && display_fullscreen_dac_bits()!=fullscreen_dac_bits) return;
    if (dac && ((fullscreen_dac_bits!=6 && fullscreen_dac_bits!=8) || fullscreen_dac_bits!=v->vga.dac_bits ||
        fullscreen_guest_dac_bits!=v->vga.dac_bits || fullscreen_palette!=v->vga.display_changes ||
        fullscreen_mask!=v->vga.dac_mask || memcmp(fullscreen_dac,v->vga.dac,sizeof(fullscreen_dac)))) return;
    uint32_t flags=irq_save();
    if (dac) { linear_dac_cursor(&v->vga); fullscreen_dac_cursor=false; }
    linear_dac=dac; linear_stale=dac; linear_ports=true; linear_grants++;
    irq_restore(flags);
    if (!linear_logged) {
        linear_logged=true;
        klog("[dosvm] fullscreen_ports vm=%u generation=%u policy=linear status=hardware dac=%s",
            v->info.key.id,v->info.key.generation,dac ? "hardware" : "shadow");
    }
}
/* Complete a BIOS mode set in the same full-screen session. A real error
 * queues the normal contained return; transient EBUSY never becomes a
 * windowed continuation and cannot spin indefinitely. */
static void fullscreen_changed(struct dosvm *v,bool set_mode)
{
    if (fullscreen_mode_vm!=v) return;
    uint8_t bios_mode=0;
    int e=dosvm_read(v,0x449,&bios_mode,1);
    uint16_t mode=v->vbe_mode ? v->vbe_mode : bios_mode;
    uint64_t until=deadline_after_ms(FS_MODE_RETRY_MS);
    struct fs_boost boost=boost_begin();
    if (!e && set_mode) do {
        if (fullscreen_return || fullscreen_power || !dosvm_valid(v->info.key) ||
            !same_key(v->info.key,dosvm_focused_key())) { e=-EINTR; break; }
        e=display_fullscreen_set_mode(mode);
        if (e!=-EBUSY || deadline_passed(until)) break;
        task_sleep_ms(1);
    } while (true);
    if (!e && (fullscreen_return || fullscreen_power || !dosvm_valid(v->info.key))) e=-EINTR;
    if (!v->vbe_mode) v->vbe_hardware=false;
    fullscreen_linear=v->vbe_mode!=0;
    fullscreen_direct=!fullscreen_linear && !display_fullscreen_native();
    fullscreen_status_virtual=false;
    fullscreen_dac_cursor=false;
    if (!e && fullscreen_linear) {
        const struct dos_video_mode *m=dos_video_mode(mode);
        unsigned bits=display_fullscreen_dac_bits();
        fullscreen_dac_bits=m && m->bpp==8 ? bits : 0;
        if (!m || (m->bpp==8 && bits!=6 && bits!=8)) e=-EOPNOTSUPP;
        if (!e) e=dosvm_vbe_fullscreen_restore(v,set_mode);
        /* Restore may switch the physical DAC back to the guest's retained
         * 6/8-bit width. Sample after it, before any palette conversion. */
        if (!e) fullscreen_dac_bits=display_fullscreen_dac_bits();
        if (!e) { (void)linear_palette(v,true); e=v->fullscreen_error ? v->fullscreen_error : dosvm_vbe_flush(v,true); if (e>0) e=0; }
        if (!e) (void)dosvm_vbe_direct_enter(v);
    } else if (!e) {
        if (!fullscreen_mapping) {
            fullscreen_mapping=vmm_map_mmio(0xA0000,0x20000,true);
            hardware=(struct vga_hardware_bus){fullscreen_mapping,fs_in,fs_out,fs_read,fs_write,false};
        }
        if (!fullscreen_mapping) e=-ENOMEM;
        else {
            fullscreen_status_virtual=status_toggles(&hardware)==FS_STATUS_READS-1;
            if (set_mode) firmware_mode_adopt(v,mode); /* fx-egavideo: record, adopt the firmware's */
            vga_hardware_load(&v->vga,&hardware);
            unsigned bad=vga_hardware_verify(&v->vga,&hardware);
            if (vga_hardware_verify_decide(bad,&v->vga,&hardware)) e=-EIO;
        }
    }
    if (!e && (fullscreen_return || fullscreen_power || !dosvm_valid(v->info.key) ||
               !same_key(v->info.key,dosvm_focused_key()))) e=-EINTR;
    if (!e) {
        sr_guard_save(v->info.key,"mode");
        if (!fullscreen_linear) scanout_record(v,"mode","loaded");
        e=map_aperture(v,true);
    }
    if (!e) {
        fullscreen_dirty=0; fullscreen_revoked=false; fullscreen_model_changed=false;
        v->video_presented=false; v->video_lut_valid=false; v->window_video_key=0;
        v->fullscreen_progress=g_ticks; v->fullscreen_ip=UINT32_MAX;
        fullscreen_guest_cycles=dosvm_guest_clock(v);
        fullscreen_frame_seen=mode<=3; fullscreen_palette_frame=false;
        fullscreen_sample_tick=g_ticks; fullscreen_sample_frame=false;
        dosvm_cad_frame_reset(v);
        fullscreen_frame_deadline=deadline_after_ms(FS_FIRST_FRAME_MAX_MS);
        if (set_mode) klog("[dosvm] fullscreen_mode vm=%u generation=%u mode=%u result=0",
            v->info.key.id,v->info.key.generation,mode);
    } else {
        if (e!=-EINTR) v->fullscreen_error=e;
        fullscreen_return=true; return_cause(DOSVM_FS_PRESENT_ERROR);
        v->fullscreen_hold=true; fullscreen_revoked=true; arch_vga_io(false);
        display_fullscreen_return_request();
    }
    v->fullscreen_model=false;
    mode_clock_resume(v);
    fullscreen_service_task=fullscreen_mode_service;
    fullscreen_busy=false; fullscreen_mode_vm=0;
    boost_end(&boost);
    if (!e) unhold(v);
    else dosvm_present_notify(v);
}
void dosvm_fullscreen_mode_changed(struct dosvm *v) { fullscreen_changed(v,true); }
/* Same owner pin and PTE revocation, without another firmware mode set. */
void dosvm_fullscreen_view_changed(struct dosvm *v) { fullscreen_changed(v,false); }
/* fx-accfail: the admission half of dosvm_fullscreen_enter below, without
 * its transaction. Windows 98 runs a program full screen when it uses a
 * graphics mode (Resource Kit ch. 25, "Running Games"), not when it asks the
 * VESA BIOS what the adapter offers: a VBE information call (4F00h/4F01h)
 * from a window is answered with the inventory this entry would give and the
 * display changes only at the mode set (dosvm_vga_vbe.c).
 * fx-vbefull: these are exactly the refusals dosvm_fullscreen_enter makes
 * before its transaction; the count of earlier refusals is not one of them
 * (the entry never consulted it). A refused BIOS-mode entry (the standard
 * VGA readback on QEMU, f3-29) does not withdraw the VESA inventory; a
 * refused VESA mode set does, for the program that issued it
 * (struct dosvm vbe_set_refused). */
bool dosvm_fullscreen_admissible(struct dosvm_key key)
{
    struct dosvm *v=dosvm_lookup(key);
    if (!v || !dosvm_valid(key) || fullscreen_power) return false;
    if (dosvm_fullscreen_active(key)) return true;
    if (fullscreen_busy || fullscreen_owner) return false;
    if (!v->owner_pid || !v->window_input || !same_key(key,dosvm_focused_key())) return false;
    return dos_identity_live(&v->identity);
}
int dosvm_fullscreen_enter(struct dosvm_key key)
{
    struct dosvm *v=dosvm_lookup(key);
    if (!v || !dosvm_valid(key)) return -ESRCH;
    if (fullscreen_power) return -EBUSY;
    if (dosvm_fullscreen_active(key)) return 0;
    if (fullscreen_busy || fullscreen_owner) return -EBUSY;
    if (!v->owner_pid || !v->window_input || !same_key(key,dosvm_focused_key())) return -EACCES;
    /* fx-sessionr3: the VM's session must still be live (a VM of an ended
     * session never takes the screen of the next one). */
    if (!dos_identity_live(&v->identity)) return -EACCES;
    struct fs_boost boost={0};
    uint8_t bios_mode=0;
    if (dosvm_read(v,0x449,&bios_mode,1)) return entry_windowed(key,-EOPNOTSUPP);
    uint16_t mode=v->vbe_mode ? v->vbe_mode : bios_mode;
    if (v->vbe_mode ? !display_fullscreen_supported(mode) : !cvga_find_mode(mode))
        return entry_windowed(key,-EOPNOTSUPP);
    /* The mode read above may yield. Serialize admission with power's
     * inhibition before publishing an in-flight transaction. */
    uint32_t flags=irq_save();
    if (fullscreen_power || fullscreen_busy || fullscreen_owner) { irq_restore(flags); return -EBUSY; }
    fullscreen_busy=true;
    irq_restore(flags);
    fullscreen_service_task=g_current;
    boost=boost_begin();
    fullscreen_linear=v->vbe_mode!=0; fullscreen_model_changed=false; fullscreen_status_virtual=false;
    fullscreen_direct=false; /* decided once the provider is known, before any grant */
    linear_ports=linear_dac=linear_stale=linear_logged=false; linear_grants=linear_reclaims=0;
    linear_palette_ports=false;
    fullscreen_park_timeout=false;
    v->fullscreen_error=0; v->fullscreen_retry=false;
    v->fullscreen_cause=DOSVM_FS_NONE; fullscreen_cause_next=0;
    /* Persistence sleeps: pin the VM before the first record can yield. */
    v->fullscreen_hold=true;
    klog("[dosvm] fullscreen_request vm=%u generation=%u mode=%u",key.id,key.generation,mode);
    /* T23 c42f556e: vm-park step_ms measured the idle time since the
     * previous transaction's last step (4391 ms), not the park. */
    display_fullscreen_entry_request();
    int e=display_fullscreen_checkpoint("vm-park",0);
    bool recovery_failed=false;
    if (e) goto resume;
    e=park(v,2000);
    if (e) goto resume;
    if (!dosvm_valid(key)) { e=-ESRCH; goto resume; }
    if ((e=display_fullscreen_checkpoint("vga-save",0))) goto resume;
    dosvm_vga_sync(v,true);
    for (unsigned i=0;i<32;i++) as_lookup(&v->as,0xA0000+i*PAGE_SIZE,&fullscreen_ptes[i]);
    if (!fullscreen_linear && !fullscreen_mapping) fullscreen_mapping=vmm_map_mmio(0xA0000,0x20000,true);
    if (!fullscreen_linear && !fullscreen_mapping) { e=-ENOMEM; goto resume; }
    hardware=(struct vga_hardware_bus){fullscreen_mapping,fs_in,fs_out,fs_read,fs_write,false};
    uint64_t until=deadline_after_ms(FS_MODE_RETRY_MS);
    do {
        if (fullscreen_power || !dosvm_valid(key) || !same_key(key,dosvm_focused_key())) { e=-EINTR; break; }
        e=display_fullscreen_begin(mode);
        if (e!=-EBUSY || deadline_passed(until)) break;
        task_sleep_ms(1);
    } while (true);
    if (e) {
        recovery_failed=e<0 && e!=-EBUSY && e!=-EINTR;
        if (recovery_failed) fullscreen_restore_error=e;
        goto resume;
    }
    if ((e=display_fullscreen_checkpoint("vga-load",0))) goto rollback;
    /* fx-t30-dosvga: behind the firmware provider the VGA owner gets the hot
     * ports (arch/vga_io.h direct profile); the return is the provider's
     * VBE 4F04h state restore and 4F02h mode set, with the CRTC pair kept
     * trapped and the S3 sequencer extensions guarded below. A native
     * provider's restore list keeps the filter. */
    fullscreen_direct=!fullscreen_linear && !display_fullscreen_native();
    unsigned bad=0;
    if (fullscreen_linear) {
        const struct dos_video_mode *m=dos_video_mode(mode);
        unsigned bits=display_fullscreen_dac_bits();
        fullscreen_dac_bits=m->bpp==8 ? bits : 0; fullscreen_dac_cursor=false;
        if (m->bpp==8 && bits!=6 && bits!=8) { e=-EOPNOTSUPP; goto rollback; }
        e=dosvm_vbe_fullscreen_restore(v,true);
        if (e) goto rollback;
        fullscreen_dac_bits=display_fullscreen_dac_bits();
        (void)linear_palette(v,true);
        e=v->fullscreen_error ? v->fullscreen_error : dosvm_vbe_flush(v,true);
        if (e<0) goto rollback;
        (void)dosvm_vbe_direct_enter(v); /* any refusal retains the copy path */
        e=0;
    } else {
        /* fx-war2ret: before the load, whose last step restores the
         * guest's attribute flip-flop that these reads reset. */
        unsigned toggles=status_toggles(&hardware);
        fullscreen_status_virtual=toggles==FS_STATUS_READS-1;
        firmware_mode_adopt(v,mode); /* fx-egavideo: record, adopt the firmware's, then load */
        vga_hardware_load(&v->vga,&hardware);
        bad=vga_hardware_verify(&v->vga,&hardware);
        /* fx-trust-hw: a readback difference is diagnostics; a floating
         * bus or a display kept off still refuses (vga_hardware_verify_decide). */
        unsigned seen=bad;
        bad=vga_hardware_verify_decide(bad,&v->vga,&hardware);
        if (seen && !bad) klog("[dosvm] fullscreen_readback vm=%u registers=%x decided=0",key.id,seen);
    }
    if (bad) {
        klog("[dosvm] fullscreen_transport_fault vm=%u registers=%x",key.id,bad);
        display_fullscreen_checkpoint("vga-readback",-EIO);
        e=-EIO; goto rollback;
    }
    if (!dosvm_valid(key) || !same_key(key,dosvm_focused_key())) { e=-EINTR; goto rollback; }
    sr_guard_save(key,"grant"); /* the adapter's S3 sequencer extensions, after the guest's mode load */
    if (!fullscreen_linear) scanout_record(v,"grant","loaded");
    if ((e=display_fullscreen_checkpoint("guest-grant",0))) goto rollback;
    if (fullscreen_power) { e=-EBUSY; goto rollback; }
    if ((e=map_aperture(v,true))) { map_aperture(v,false); goto rollback; }
    fullscreen_dirty=0; fullscreen_revoked=false; /* the load above is a full synchronisation */
    /* fx-stuckfire r2: the window's keys and buttons end and the hook's
     * input begins in one IRQ-exclusive step, with the physical shift state
     * (a Shift, Ctrl or Alt still held: VKD, dosvm_input_shift_sync). */
    uint32_t input_flags=irq_save();
    dosvm_input_release(v,DOSVM_RELEASE_FULLSCREEN);
    fullscreen_owner=v; v->fullscreen=true;
    __atomic_store_n(&fullscreen_italian,v->country==39,__ATOMIC_RELEASE);   /* fx-chromerec Part 10 */
    dosvm_input_shift_sync(v);
    irq_restore(input_flags);
    v->vbe_set_refused=false; /* fx-vbefull: the adapter takes this VM again */
    v->fullscreen_hotkey=false; /* fx-dosfull: the hotkey path marks its own entry */
    fullscreen_background=false;
    uint32_t progress_flags=irq_save();
    v->fullscreen_progress=g_ticks; v->fullscreen_ip=UINT32_MAX;
    fullscreen_guest_cycles=dosvm_guest_clock(v);
    irq_restore(progress_flags);
    v->fullscreen_seconds=v->fullscreen_frame_seconds=0;
    fullscreen_sample_tick=g_ticks; fullscreen_sample_frame=false;
    fullscreen_frame_seen=mode<=3; /* a static text prompt need not store again */
    fullscreen_palette_frame=false;
    dosvm_cad_frame_reset(v);
    /* Arm before resuming: the native worker observes hardware PTE D bits,
     * independent of guest instruction progress and idle hints. */
    e=display_fullscreen_checkpoint("watchdog-armed",0);
    if (!e && fullscreen_power) e=-EBUSY;
    if (e) {
        /* fx-stuckfire: what the hook applied since the owner was set is
         * released with it (dosvm_fullscreen_leave). */
        uint32_t owner_flags=irq_save();
        dosvm_input_release(v,DOSVM_RELEASE_FULLSCREEN);
        fullscreen_owner=0; v->fullscreen=false;
        if (same_key(key,dosvm_focused_key())) dosvm_input_shift_sync(v);   /* fx-stuckfire r2 */
        irq_restore(owner_flags);
        map_aperture(v,false);
        goto rollback;
    }
    fullscreen_frame_deadline=deadline_after_ms(FS_FIRST_FRAME_MAX_MS);
    /* The entry record keeps its published form (acceptance waits end at
     * mode=); fx-fsframe's watchdog figures follow in their own record. */
    klog("[dosvm] fullscreen=1 vm=%u generation=%u mode=%u",key.id,key.generation,mode);
    klog("[dosvm] fullscreen_watch vm=%u generation=%u tick=%llu first_frame_limit_ms=%u progress_ms=%u",
        key.id,key.generation,g_ticks,FS_FIRST_FRAME_MAX_MS,FS_PROGRESS_MS);
    if (fullscreen_status_virtual)
        klog("[dosvm] fullscreen_status vm=%u generation=%u adapter=toggling reads=%u source=vm-clock",
            key.id,key.generation,FS_STATUS_READS);
    /* fx-t30-dosvga: the port profile of this lease (arch/vga_io.h). */
    if (!fullscreen_linear)
        klog("[dosvm] fullscreen_ports vm=%u generation=%u policy=%s provider=%s status=%s capture=%s crtc=shadow sr_guard=%s",
            key.id,key.generation,fullscreen_direct ? "direct" : "filtered",
            display_fullscreen_native() ? "native-driver" : "firmware-video",
            fullscreen_status_virtual ? "vm-clock" : "adapter",fullscreen_direct ? "hardware" : "shadow",
            fs_sr_armed ? "s3" : "none");
    goto resume;
rollback:
    {
        dosvm_vbe_direct_revoke(v);
        sr_guard_restore(key); /* the armed S3 state precedes firmware, as on normal leave */
        bool panel=panel_applies();
        int restored=display_fullscreen_end();
        if (panel) {
            struct ciuki_panel_power power;
            (void)panel_enable(&power);
            panel_record(key,"return",&power);
        }
        fullscreen_restore_error=restored;
        recovery_failed=restored!=0;
        if (restored) e=restored;
    }
resume:
    unhold(v);
    fullscreen_busy=false;
    boost_end(&boost);
    if (e==-EBUSY || e==-EINTR) { entry_error(key,0); return e; }
    if (e && !recovery_failed) return entry_windowed(key,e);
    entry_error(key,e);
    return e;
}
static bool capture_expired(void *arg) { return deadline_passed(*(const uint64_t *)arg); }
static unsigned page_count(uint16_t pages) { unsigned n=0; for (;pages;pages&=(uint16_t)(pages-1)) n++; return n; }
int dosvm_fullscreen_leave(struct dosvm_key key, bool background)
{
    uint32_t flags=irq_save();
    if (!dosvm_fullscreen_active(key)) { irq_restore(flags); return 0; }
    if (fullscreen_busy || fullscreen_mode_vm==fullscreen_owner || fullscreen_owner->vbe_direct.copying) {
        irq_restore(flags); return -EBUSY;
    }
    fullscreen_busy=true;
    fullscreen_service_task=g_current;
    /* Re-trap before even a diagnostic checkpoint can yield. The return
     * flag also prevents the scheduler from reopening this owner's ports. */
    fullscreen_return=true;
    arch_vga_io(false);
    irq_restore(flags);
    struct fs_boost boost=boost_begin();
    uint64_t began=g_ticks;
    struct dosvm *v=fullscreen_owner;
    v->fullscreen_cause=fullscreen_cause_next ? fullscreen_cause_next : DOSVM_FS_REQUEST;
    v->fullscreen_hotkey=v->fullscreen_cause==DOSVM_FS_HOTKEY;
    fullscreen_cause_next=0;
    display_fullscreen_return_request();
    display_fullscreen_checkpoint("guest-revoke",0);
    /* Leave at least 1750 ms of the 2 s return budget for capture/native
     * recovery. A blocked device owner cannot be killed or forcibly unlocked.
     * Revoke its physical lease and suspend it at its next VM checkpoint. */
    bool transfer=transfer_vm==v;
    uint16_t transfer_ax=transfer ? v->fullscreen_transfer_ax : 0; /* fx-acc4: which INT 10h was in flight */
    int parked=park(v,FS_PARK_MS);
    if (parked) fullscreen_park_timeout=true;
    uint64_t park_ms=g_ticks-began;
    if (parked) klog("[dosvm] fullscreen_quiesced vm=%u generation=%u park_ms=%llu transfer=%u",
        key.id,key.generation,park_ms,(unsigned)transfer);
    bool revoked=dosvm_vbe_direct_revoke(v);
    flags=irq_save();
    if (!revoked || fullscreen_mode_vm==v) {
        /* Copy-back may have begun during guest-revoke or park. Keep the
         * VM hold and provider lease even after timeout; a later worker
         * poll retries once both continuations have released their pins. */
        fullscreen_return=true; return_cause(v->fullscreen_cause);
        fullscreen_busy=false;
        irq_restore(flags);
        boost_end(&boost);
        return -EBUSY;
    }
    arch_vga_io(false);
    sentry_clear();
    uint32_t dirty=collect_dirty(v,false);
    v->fullscreen=false;
    int e=map_aperture(v,false);
    irq_restore(flags);
    /* fx-dosvesa: the DAC the linear owner wrote, before the provider
     * restores the desktop (the VM is parked or its park timed out). */
    unsigned grants=linear_grants,reclaims=linear_reclaims;
    bool linear_held=linear_stale;
    linear_close(v);
    if (grants) klog("[dosvm] fullscreen_ports vm=%u generation=%u policy=linear grants=%u reclaims=%u dac_readback=%u",
        key.id,key.generation,grants,reclaims+linear_held,(unsigned)linear_held);
    display_fullscreen_checkpoint("vga-capture",0);
    uint64_t capture_began=g_ticks;
    uint16_t wanted=0,captured=0;
    const char *capture="skipped";
    bool captured_state=false; /* fx-dosblack: the model holds the adapter's registers */
    if (!parked && !fullscreen_linear && !fullscreen_model_changed) {
        /* fx-22: only what the guest wrote since the last full transfer,
         * page by page, within FS_CAPTURE_MS. */
        uint64_t until=deadline_after_ms(FS_CAPTURE_MS);
        wanted=dirty_planes(dirty);
        /* fx-t30-dosvga: a direct owner's registers, indexes, flip-flop,
         * DAC and mask come from the adapter (Q75008: the VDD reads the
         * state back when the owner loses control); a partial DAC triplet
         * at the switch cannot be read and starts over at its index, as on
         * Windows 98. The filtered owner keeps its exact shadow cursors. */
        /* fx-egavideo round 2: registers the direct owner programmed on
         * the adapter count as its own at the next entry. */
        vga_hardware_regs_save(&v->video_written_before,&v->vga);
        captured=fullscreen_direct ?
            vga_hardware_capture_pages(&v->vga,&hardware,wanted,capture_expired,&until) :
            vga_hardware_capture_shadow(&v->vga,&hardware,wanted,capture_expired,&until,true);
        vga_written_changes(&v->video_written,&v->video_written_before,&v->vga);
        capture=captured==wanted ? "complete" : "partial";
        captured_state=true;
    } else if (parked && fullscreen_direct && !fullscreen_linear && !fullscreen_model_changed) {
        /* Review 4: a park timeout leaves the VM suspended in its window,
         * but the ports and the aperture are revoked already, so the
         * registers and the DAC the direct owner wrote are read back
         * (not the planes: their bound is the park's). */
        vga_hardware_regs_save(&v->video_written_before,&v->vga);
        vga_hardware_read_registers(&v->vga,&hardware,false);
        vga_written_changes(&v->video_written,&v->video_written_before,&v->vga);
        v->vga.changes++; v->vga.display_changes++;
        capture="registers"; captured_state=true;
    }
    bool capture_lost=captured!=wanted;
    uint64_t capture_ms=g_ticks-capture_began;
    display_fullscreen_checkpoint("vga-captured",capture_lost ? -ETIMEDOUT : 0);
    /* fx-dosblack: what the guest left on the screen (its registers and DAC
     * as captured), beside the panel record of the revocation below. */
    if (captured_state) scanout_record(v,"revoke",fullscreen_direct ? "adapter" : "shadow");
    sr_guard_restore(key); /* before the provider's 4F04h/4F02h restore */
    if (transfer_vm==v) transfer_vm=0;
    fullscreen_dirty=0;
    v->fullscreen_model=false; transfer_restore(v);
    v->video_presented=false; v->video_lut_valid=false; v->video_read_window=false;
    v->video_latch_us=0; /* fx-egavideo: the window starts from the live scanout */
    /* fx-acc4 (acc-dos-games war2, e66ad0a4): the window states its layout
     * again after every return, as after a mode change, even when it equals
     * the record before the switch: the full screen may have changed it (the
     * guest's own mode sets ran on the adapter), and the record is the
     * evidence of what the window shows (dosvm_vga.c window_video_record). */
    v->window_video_key=0;
    v->pointer_known=false; v->mouse_captured=false;
    uint64_t restore_began=g_ticks;
    bool panel=panel_applies(); /* the provider kind ends with the lease */
    int restored=display_fullscreen_end();
    fullscreen_restore_error=restored;
    uint64_t restore_ms=g_ticks-restore_began;
    /* fx-dosblack: the return relights the panel as the upstream
     * drivers do after a mode set (Linux savagefb_resume: set_par, then
     * savagefb_blank(FB_BLANK_UNBLANK)); upd12p boot 66 returned to mode
     * 280 with the panel still dark. The service still holds the adapter. */
    if (panel) {
        struct ciuki_panel_power power;
        (void)panel_enable(&power);
        panel_record(key,"return",&power);
    }
    int revoke_result=e;
    if (!e) e=restored;
    /* A guest state that could not be saved within its bound leaves the VM
     * suspended in its window (f1-80 park policy): the desktop returns. */
    if (e || fullscreen_park_timeout || capture_lost) v->fullscreen_error=e ? e : -ETIMEDOUT;
    /* fx-stuckfire: the hook feeds this VM until the owner is cleared,
     * through the whole adapter restore above (firmware mode sets of
     * hundreds of ms). A press that arrived there was the VM's while its
     * release, after the clear, went to the desktop, which never saw the
     * press and does not route its release: the button or key stayed down
     * until the desktop's RESYNC. Release and clear in one IRQ-exclusive
     * step, so every later edge has one path (the window's). */
    uint32_t owner_flags=irq_save();
    dosvm_input_release(v,DOSVM_RELEASE_FULLSCREEN);
    fullscreen_owner=0; fullscreen_return=false;
    /* fx-stuckfire r2: a VM whose window keeps the input gets the physical
     * shift state (VKD); keys and buttons are not pressed again. */
    if (same_key(key,dosvm_focused_key())) dosvm_input_shift_sync(v);
    irq_restore(owner_flags);
    dosvm_input_audit_checkpoint(v,DOSVM_RELEASE_FULLSCREEN);   /* the record up to this return */
    desktop_next=0; desktop_pending=background && fullscreen_background ? 5 : 1;
    v->fullscreen_suspended=(fullscreen_park_timeout || capture_lost || (background && v->fullscreen_pause)) && dosvm_valid(key);
    /* Only a safely restored watchdog return is recoverable automatically.
     * Discard restoration's VBE dirty credit before observing new stores. */
    if (!e && !v->fullscreen_suspended &&
        (v->fullscreen_cause==DOSVM_FS_FIRST_FRAME_TIMEOUT || v->fullscreen_cause==DOSVM_FS_PROGRESS_TIMEOUT)) {
        if (v->vbe_mode) (void)dosvm_vbe_dirty(v,true);
        v->fullscreen_retry=true;
    }
    fullscreen_park_timeout=false;
    unhold(v);
    klog("[dosvm] fullscreen_return vm=%u generation=%u park_ms=%llu park=%s transfer=%u transfer_ax=%04x capture=%s capture_pages=%u/%u capture_ms=%llu restore_ms=%llu total_ms=%llu result=%d registers=%s",
        key.id,key.generation,park_ms,parked ? "timeout" : "parked",(unsigned)transfer,(unsigned)transfer_ax,capture,
        page_count(captured),page_count(wanted),capture_ms,restore_ms,
        g_ticks-began,e,fullscreen_linear ? "linear" : fullscreen_direct ? "hardware" : "shadow");
    klog("[dosvm] fullscreen=0 vm=%u generation=%u result=%d suspended=%u revoke_result=%d restore_result=%d cause=%s",
        key.id,key.generation,e,v->fullscreen_suspended,revoke_result,restored,
        fullscreen_causes[v->fullscreen_cause<DOSVM_FS_CAUSES ? v->fullscreen_cause : 0]);
    fullscreen_busy=false;
    boost_end(&boost);
    return e;
}
void dosvm_fullscreen_stopping(struct dosvm *v)
{
    if (fullscreen_owner==v) {
        display_fullscreen_return_request();
        uint32_t flags=irq_save();
        linear_ports=false; /* fx-dosvesa: a stopping VM's DAC is not read back */
        linear_stale=linear_dac=false;
        arch_vga_io(false);
        /* Fault/stop can run with IF clear. Withdraw immediately, then the
         * display worker copies back before restoring the provider. */
        dosvm_vbe_direct_withdraw(v);
        (void)collect_dirty(v,false); /* the PTEs below no longer show guest writes */
        map_aperture(v,false);
        fullscreen_revoked=true;
        fullscreen_return=true; return_cause(DOSVM_FS_STOPPING);
        irq_restore(flags);
    }
    v->fullscreen_suspended=false;
}
/* Power thread context, before any provider/firmware state transition.
 * Establish inhibition even without an owner, and before a return can yield.
 * A refused reversible request must finish_power as part of its rollback. */
int dosvm_fullscreen_prepare_power(void)
{
    uint32_t flags=irq_save();
    fullscreen_power=true;
    fullscreen_request=(struct dosvm_key){0};
    arch_vga_io(false);
    struct dosvm *v=fullscreen_owner;
    if (!v) {
        bool busy=fullscreen_busy || fullscreen_mode_vm;
        int e=fullscreen_restore_error;
        irq_restore(flags); return busy ? -EBUSY : e;
    }
    struct dosvm_key key=dosvm_key(v);
    fullscreen_return=true; arch_vga_io(false); return_cause(DOSVM_FS_REQUEST);
    display_fullscreen_return_request();
    bool busy=fullscreen_busy || fullscreen_mode_vm;
    irq_restore(flags);
    return busy ? -EBUSY : dosvm_fullscreen_leave(key,false);
}
void dosvm_fullscreen_finish_power(void)
{
    uint32_t flags=irq_save();
    fullscreen_request=(struct dosvm_key){0};
    fullscreen_power=false;
    irq_restore(flags);
}
extern void hangdiag_note_dos(void) __attribute__((weak)); /* fx-hangdiag phase stamp */
void dosvm_fullscreen_progress(struct dosvm *v, uint32_t cs, uint32_t ip)
{
    if (fullscreen_owner!=v) return;
    if (hangdiag_note_dos) hangdiag_note_dos();
    if (v->fullscreen_ip!=ip || v->fullscreen_cs!=cs) {
        v->fullscreen_ip=ip; v->fullscreen_cs=cs; v->fullscreen_progress=g_ticks;
    }
}
/* Completed guest service counts even when every call traps at the same IP.
 * A request merely queued or waiting in the host earns no progress. */
void dosvm_fullscreen_io_progress(struct dosvm *v)
{
    uint32_t flags=irq_save();
    if (v->fullscreen) v->fullscreen_progress=g_ticks;
    irq_restore(flags);
}
/* Called at the existing mode/store launch-video evidence sites. A new
 * frame only clears a watchdog error, never a display/park/capture fault.
 * The DOS Box still owns Usage, focus, backoff and its automatic entry cap. */
void dosvm_fullscreen_video(struct dosvm *v)
{
    if (!v->fullscreen_retry || v->fullscreen || v->fullscreen_hold || v->fullscreen_error!=-ETIMEDOUT) return;
    v->fullscreen_retry=false; v->fullscreen_error=0;
    dosvm_present_notify(v);
}
void dosvm_fullscreen_poll(void)
{
    uint32_t flags=irq_save();
    if (fullscreen_busy || fullscreen_mode_vm || (fullscreen_owner && fullscreen_owner->vbe_direct.copying)) {
        irq_restore(flags); return;
    }
    struct dosvm *v=fullscreen_owner;
    if (v) { fullscreen_busy=true; fullscreen_service_task=g_current; } /* pin the owner */
    irq_restore(flags);
    if (v) {
        sentry_poll(v);
        if (fullscreen_linear && !fullscreen_return) {
            /* The entry loaded the palette and the whole buffer; an
             * effective guest palette change since then is a visible guest
             * store to the display too (T23 c42f556e: Warcraft II's 101h
             * screen reloaded its palette every retrace while its first
             * pixel store came 4120 ms into the 5 s first-frame watchdog). */
            const struct dos_video_mode *m=dos_video_mode(v->vbe_mode);
            /* fx-dosvesa: while the owner holds the DAC the model lags it;
             * loading the model would undo the guest's own palette. */
            bool palette=!linear_stale && linear_palette(v,false) && m && m->bpp==8; /* direct colour ignores the DAC */
            flags=irq_save(); palette|=fullscreen_palette_frame; fullscreen_palette_frame=false; irq_restore(flags);
            int frame=v->fullscreen_error ? v->fullscreen_error : dosvm_vbe_flush(v,false);
            fullscreen_scanout_tick=g_ticks; /* fx-war2cur: the next copy is due FS_SCANOUT_MS later */
            if (frame<0) { v->fullscreen_error=frame; fullscreen_return=true; return_cause(DOSVM_FS_PRESENT_ERROR); }
            if (frame>0) fullscreen_sample_frame=true;
            /* fx-dosvideo r2 (vm_perf_frames): this flush is the LFB sample. */
            if (frame>=0 && fullscreen_frame_seen) dosvm_cad_frame_sample(v,frame>0);
            if (frame>=0) linear_grant(v);
            if ((frame>0 || (frame==0 && palette)) && !fullscreen_frame_seen) {
                fullscreen_frame_seen=true;
                klog("[dosvm] fullscreen_first_frame vm=%u generation=%u tick=%llu source=%s",
                    v->info.key.id,v->info.key.generation,g_ticks,frame>0 ? "linear-write" : "palette-write");
                /* This worker is the scanout transport of a VBE full screen:
                 * the record never waits for the BOOT.LOG commit (T23
                 * c42f556e: a 2000 ms -EAGAIN wait froze buffer and palette). */
                display_fullscreen_record("first-guest-frame",0);
                if (fullscreen_mode_vm==v || v->vbe_direct.copying) goto release;
            }
        }
        if (!fullscreen_linear && !fullscreen_frame_seen && v->as.pd_phys) {
            uint32_t *pd=P2V(v->as.pd_phys);
            if (pd[0]&PTE_P) {
                volatile uint32_t *pt=P2V(pd[0]&~0xFFFu);
                for (unsigned i=0xA0;i<0xC0;i++)
                    if (pt[i]&0x40u) fullscreen_frame_seen=true;
            }
            if (fullscreen_frame_seen) {
                klog("[dosvm] fullscreen_first_frame vm=%u generation=%u tick=%llu source=aperture-write",
                    v->info.key.id,v->info.key.generation,g_ticks);
                display_fullscreen_record("first-guest-frame",0);
                if (fullscreen_mode_vm==v || v->vbe_direct.copying) goto release;
            }
        }
        /* fx-dosvideo r2 (vm_perf_frames): the planar/chain-4 aperture is
         * sampled at the watchdog's own cadence (10 ms in full screen), the
         * D bits moving into fullscreen_dirty exactly as the f3-61 sample
         * below moves them, so every model synchronisation still sees them. */
        if (!fullscreen_linear && fullscreen_frame_seen && !fullscreen_return && v->as.pd_phys) {
            bool dirty=false;
            uint32_t flags=irq_save();
            uint32_t *pd=P2V(v->as.pd_phys);
            if (fullscreen_owner==v && v->fullscreen && (pd[0]&PTE_P)) {
                volatile uint32_t *pt=P2V(pd[0]&~0xFFFu);
                for (unsigned i=0xA0;i<0xC0;i++) if (pt[i]&0x40u) {
                    dirty=true; fullscreen_dirty|=1u<<(i-0xA0); pt[i]&=~0x40u;
                    if (read_cr3()==v->as.pd_phys) invlpg(i<<12);
                }
            }
            irq_restore(flags);
            if (dirty) fullscreen_sample_frame=true;
            dosvm_cad_frame_sample(v,dirty);
        }
        /* f3-61: once a first frame was seen, one sample per second of the
         * aperture dirty bits (cleared here; the VM's CR3 reload flushes its
         * TLB). Frame evidence for probes, never a watchdog input. */
        if (fullscreen_frame_seen && !fullscreen_return && g_ticks-fullscreen_sample_tick>=1000) {
            fullscreen_sample_tick=g_ticks;
            if (!fullscreen_linear && v->as.pd_phys) {
                uint32_t flags=irq_save();
                uint32_t *pd=P2V(v->as.pd_phys);
                if (fullscreen_owner==v && v->fullscreen && (pd[0]&PTE_P)) {
                    volatile uint32_t *pt=P2V(pd[0]&~0xFFFu);
                    for (unsigned i=0xA0;i<0xC0;i++) if (pt[i]&0x40u) {
                        fullscreen_sample_frame=true; fullscreen_dirty|=1u<<(i-0xA0); pt[i]&=~0x40u;
                        if (read_cr3()==v->as.pd_phys) invlpg(i<<12);
                    }
                }
                irq_restore(flags);
            }
            v->fullscreen_seconds++;
            if (fullscreen_sample_frame) v->fullscreen_frame_seconds++;
            fullscreen_sample_frame=false;
        }
        bool idle=v->fullscreen_suspended || v->idle.sleeping || v->clipboard.pending ||
            (v->idle.seen && g_ticks-v->idle.last_tick<1000) ||
            (v->monitor.state==V86_HALTED && v86_vif(&v->monitor));
        /* Accounted guest execution includes same-IP CPU loops and guest
         * timer/IRQ work, but excludes descheduled time and host I/O waits.
         * Serialize the 64-bit clock/progress pair on this i686 UP kernel. */
        flags=irq_save();
        uint64_t guest=dosvm_guest_clock(v);
        if (guest!=fullscreen_guest_cycles) {
            fullscreen_guest_cycles=guest; v->fullscreen_progress=g_ticks;
        }
        bool stalled=g_ticks-v->fullscreen_progress>=FS_PROGRESS_MS;
        irq_restore(flags);
        bool frame_timeout=!fullscreen_frame_seen && (stalled || deadline_passed(fullscreen_frame_deadline));
        bool progress_timeout=fullscreen_frame_seen && !idle && stalled;
        struct process *p=proc_find(v->owner_pid);
        struct process *desktop=proc_find(grants_display_pid());
        if (fullscreen_return || !dosvm_valid(v->info.key) || !dos_identity_live(&v->identity) ||
            !p || p->state>=PROC_STOPPING ||
            !desktop || desktop->state>=PROC_STOPPING || !same_key(v->info.key,dosvm_focused_key()) ||
            !v->task || !task_alive(v->task) || frame_timeout || progress_timeout) {
            const char *reason=fullscreen_return ? "return-or-fault" : frame_timeout ? "first-frame-timeout" :
                progress_timeout ? "guest-progress-timeout" : "owner-lost";
            if (!fullscreen_return)
                return_cause(frame_timeout ? DOSVM_FS_FIRST_FRAME_TIMEOUT : progress_timeout ? DOSVM_FS_PROGRESS_TIMEOUT : DOSVM_FS_OWNER_LOST);
            uint8_t cause=fullscreen_cause_next<DOSVM_FS_CAUSES ? fullscreen_cause_next : DOSVM_FS_NONE;
            display_fullscreen_return_request();
            /* f3-61: the VM keeps running in its window; only cause=stopping
             * is a VM that stopped by itself (vector!=0: a guest fault). */
            klog("[dosvm] fullscreen_watchdog vm=%u generation=%u reason=%s cause=%s stop_reason=%u vector=%u",
                 v->info.key.id,v->info.key.generation,reason,fullscreen_causes[cause],
                 cause==DOSVM_FS_STOPPING ? v->info.reason : 0,cause==DOSVM_FS_STOPPING ? v->info.fault_vector : 0);
            display_fullscreen_checkpoint("watchdog-return",0);
            if (fullscreen_mode_vm==v || v->vbe_direct.copying) goto release;
            if (frame_timeout || progress_timeout) v->fullscreen_error=-ETIMEDOUT;
            struct dosvm_key key=v->info.key;
            fullscreen_busy=false;
            dosvm_fullscreen_leave(key,fullscreen_background);
            return;
        }
release:
        fullscreen_busy=false;
    } else if (fullscreen_request.id) {
        struct dosvm_key key=fullscreen_request;
        fullscreen_request=(struct dosvm_key){0};
        struct dosvm *v=dosvm_lookup(key);
        if (v && same_key(key,dosvm_focused_key())) v->fullscreen_suspended=false;
        int e=dosvm_fullscreen_enter(key);
        if (e==DISPLAY_FULLSCREEN_WINDOWED) e=0;
        /* fx-dosfull: an entry through Alt+Enter is the user's choice (STATUS
         * CIUKI_DOSVM_FULLSCREEN_HOTKEY); a refusal changes nothing. */
        if (!e && dosvm_fullscreen_active(key) && (v=dosvm_lookup(key))) v->fullscreen_hotkey=true;
        entry_error(key,e);
        if (e) klog("[dosvm] fullscreen_refused vm=%u generation=%u error=%d",key.id,key.generation,e);
    }
}
/* Merged PS/2/USB/firmware events, before the desktop queue. This code only
 * changes bounded VM device state and queues requests; never switches modes. */
bool dosvm_fullscreen_input(uint16_t type, uint16_t code, int32_t value)
{
    static bool left_alt,right_alt,left_ctrl,right_ctrl;
    static uint16_t swallowed;
    if (type==INPUT_RESYNC) {
        left_alt=right_alt=left_ctrl=right_ctrl=false; swallowed=0;
        if (fullscreen_owner) {
            dosvm_input_release(fullscreen_owner,DOSVM_RELEASE_RESYNC);
            dosvm_input_shift_sync(fullscreen_owner);   /* fx-stuckfire r2: it keeps the input */
        }
        return false;
    }
    if (type==INPUT_KEY) {
        if (code==0x38) left_alt=value!=0;
        if (code==0x138) right_alt=value!=0;
        if (code==0x1D) left_ctrl=value!=0;
        if (code==0x11D) right_ctrl=value!=0;
        if (swallowed==code) { if (!value) swallowed=0; return true; }
        bool alt=left_alt||right_alt, ctrl=left_ctrl||right_ctrl;
        /* fx-pif: a Windows shortcut key the program's PIF Misc page gives to
         * the program (POLICY guest_keys) reaches the guest instead. PrtSc
         * alone copies the screen, Alt+PrtSc the window (Windows 98). */
        struct dosvm *focus_vm=fullscreen_owner;
        if (!focus_vm && (code==0x1C || code==0x11C)) focus_vm=dosvm_lookup(dosvm_focused_key());
        unsigned guest=focus_vm ? focus_vm->guest_keys : 0;
        bool print=code==0x137 || code==0x54;
        bool to_guest=(print && (guest&(alt ? CIUKI_DOSVM_KEY_ALT_PRTSC : CIUKI_DOSVM_KEY_PRTSC))) ||
            (alt && !ctrl && (code==0x1C || code==0x11C) && (guest&CIUKI_DOSVM_KEY_ALT_ENTER)) ||
            (alt && !ctrl && code==0x0F && (guest&CIUKI_DOSVM_KEY_ALT_TAB));
        if (fullscreen_owner && print && !to_guest) {
            if (value==1) { fullscreen_owner->clipboard_screen=true; dosvm_idle_wake(fullscreen_owner); }
            return true;
        }
        if (ctrl && alt && (code==0x153 || code==0x53)) {
            if (fullscreen_owner && value==1) {
                fullscreen_return=true; arch_vga_io(false);
                display_fullscreen_return_request();
                return_cause(DOSVM_FS_BACKGROUND);
            }
            return false; /* system path; capture remains the display worker's */
        }
        if (to_guest && !fullscreen_owner) return false;   /* a window: on to the DOS Box */
        if (!to_guest && value==1 && alt && !ctrl && (code==0x1C || code==0x11C || (code==0x0F && fullscreen_owner))) {
            struct dosvm_key key=dosvm_focused_key();
            if (fullscreen_owner) {
                /* A mode change owns the busy pin until its continuation
                 * finishes. Remember the return now; the worker polls it
                 * after that pin is released, without tearing the transfer. */
                display_fullscreen_return_request();
                fullscreen_return=true; fullscreen_background=code==0x0F;
                arch_vga_io(false);
                return_cause(code==0x0F ? DOSVM_FS_BACKGROUND : DOSVM_FS_HOTKEY);
            }
            else {
                if (fullscreen_busy || fullscreen_power) { swallowed=code; return true; }
                struct dosvm *v=dosvm_lookup(key);
                /* fx-sessionr3: Alt+Enter only for a running VM of a live
                 * session; otherwise the keys stay with the desktop. */
                if (!v || !v->owner_pid || !v->window_input || !dosvm_valid(key) ||
                    !dos_identity_live(&v->identity)) return false;
                fullscreen_request=key;
            }
            swallowed=code; return true;
        }
    }
    struct dosvm *v=fullscreen_owner;
    if (!v) return false;
    /* fx-sessionr3: no key reaches a VM whose session ended. */
    if (!dosvm_valid(v->info.key) || !dos_identity_live(&v->identity)) return true;
    /* fx-dosvm-beta1: a display transaction (mode set, park, return to the
     * window) is not a keyboard reset. Keys typed meanwhile wait in the
     * VM's 8042 for the guest, as Windows 98's VKD buffers them for a VM
     * it is switching.
     * fx-stuckfire: the pointer is not dropped either. The hold is also
     * the pin of every firmware VBE call in a hardware full screen
     * (dosvm_fullscreen_vbe_begin), including the 4F07h display start the
     * VBE 2.0 protected-mode interface runs once per frame and that may
     * wait for the retrace (Duke Nukem 3D at 800x600: flips=229 per 5 s,
     * trial boot 96): a button release that arrived inside one was
     * dropped and the INT 33h status kept the button down until the next
     * click, so the game kept firing. Button edges are device state and
     * motion/wheel accumulate in the INT 33h counters until the guest reads
     * them (Microsoft Mouse Programmer's Reference: 03h, 05h/06h, 0Bh);
     * nothing here touches the display, and a callback only runs when the
     * guest does (dosvm_mouse_dispatch). */
    if (type==INPUT_KEY) dosvm_kbd_event(v,code,value);
    else if (type==INPUT_REL && code==INPUT_WHEEL)
        dosvm_mouse_wheel(v,value<-32767 ? 32767 : value>32767 ? -32767 : -value);
    else if (type==INPUT_REL && code<=INPUT_Y)   /* fx-usbhid: HWHEEL has no DOS mouse form */
        dosvm_mouse_event(v,code==INPUT_X ? value : 0,code==INPUT_Y ? value : 0,v->mouse.buttons);
    else if (type==INPUT_BTN && code<=INPUT_MIDDLE)
        dosvm_mouse_event(v,0,0,value ? v->mouse.buttons|(1u<<code) : v->mouse.buttons&~(1u<<code));
    dosvm_idle_wake(v);
    /* Modifier edges also balance the desktop's shortcut state. Their
     * typematic bytes already reached the VM above: forwarding a repeat
     * through the focused DOS Box would make it a second guest make. */
    return !(type==INPUT_KEY && value!=2 && (code==0x38 || code==0x138 || code==0x1D || code==0x11D));
}
/* fx-war2cur: the scanout worker when the full-screen owner's frame copy is
 * due: a linear (VBE) full screen in its steady state whose frame is not a
 * direct LFB lease (or is copied as a scanout view), FS_SCANOUT_MS after
 * the last flush. A worker holding the poll's pin (preempted inside its
 * flush) keeps the turn until the flush ends; an entry, return or mode
 * change in progress (hold, return, mode continuation) never gets it. The
 * caller (dosvm_task_present) adds the guest-handler guards; the scheduler
 * bounds the turn (task.c PRESENT_SLICE) and grants it only ahead of the
 * focused VM's preference, never ahead of device work or a virtual IRQ. */
const struct task *dosvm_fullscreen_presenter(const struct dosvm *v)
{
    const struct task *worker=display_worker_task ? display_worker_task() : 0;
    if (!worker || v!=fullscreen_owner || !v->fullscreen || v->fullscreen_hold || v->fullscreen_suspended ||
        fullscreen_return || fullscreen_mode_vm || !fullscreen_linear || !fullscreen_frame_seen ||
        (fullscreen_busy && fullscreen_service_task!=worker) || v->vbe_direct.copying ||
        (v->vbe_direct.pages && !v->vbe_copy_scanout) || g_ticks-fullscreen_scanout_tick<FS_SCANOUT_MS)
        return 0;
    return worker;
}
bool dosvm_fullscreen_desktop_event(struct ciuki_input_event *out)
{
    if (desktop_next>=desktop_pending) return false;
    unsigned n=desktop_next++;
    *out=(struct ciuki_input_event){.source=INPUT_NATIVE,.monotonic_ns=g_ticks*1000000};
    if (!n) out->type=CIUKI_INPUT_RESYNC;
    else {
        out->type=CIUKI_INPUT_KEY;
        out->code=(n==1 || n==4) ? 0x38 : 0x0F;
        out->value=n<=2;
    }
    return true;
}
