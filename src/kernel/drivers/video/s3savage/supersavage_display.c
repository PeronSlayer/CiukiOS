/* Exclusive native scanout provider for 5333:8c2e. Port/MMIO ownership spans
 * guest execution. The display service owns mediated recovery after release.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/abi.h>
#include <ciuki/cpu.h>
#include <ciuki/display.h>
#include <ciuki/display_driver.h>
#include <ciuki/registry.h>
#include <ciuki/vga_ports.h>
#include <ciuki/timing.h>
#include "supersavage_display.h"
#include "supersavage_mode.h"
#include <ciuki/dos_video_modes.h>
#define MODE_MMIO_BYTES 0x80000u
static struct supersavage_mode saved_mode;
static const struct pci_func *adapter;
static void *register_window,*aperture_window;
static volatile uint8_t *register_mapping,*aperture_mapping;
#define NCLAIMS 4u /* colour VGA, mode MMIO, A0000h aperture, mono VGA aliases */
static int claims[NCLAIMS]={-1,-1,-1,-1};
static gen_t generations[NCLAIMS];
#define NATIVE_STRIKE_LIMIT 3u
static unsigned native_strikes;
static bool session_struck, restore_failed, recovery_confirmed;
static void *linear_window;
static volatile uint8_t *linear_mapping;
static uint32_t linear_phys,linear_bytes,framebuffer_bytes;
static uint16_t linear_mode;
static bool published;
static int framebuffer_handle;
static gen_t framebuffer_generation;
static uint8_t native_in(void *arg,uint16_t port) { (void)arg; return inb(port); }
static void native_out(void *arg,uint16_t port,uint8_t v) { (void)arg; outb(port,v); }
static uint8_t native_read(void *arg,unsigned at) { (void)arg; return aperture_mapping[at]; }
static void native_write(void *arg,unsigned at,uint8_t v) { (void)arg; aperture_mapping[at]=v; }
static uint32_t native_read32(void *arg,unsigned at)
{
    (void)arg;
    /* Packed register readback requires low/high halfword bus cycles. */
    uint32_t lo=*(volatile uint16_t *)(register_mapping+at);
    return lo|(uint32_t)*(volatile uint16_t *)(register_mapping+at+2)<<16;
}
static void native_write32(void *arg,unsigned at,uint32_t v)
{ (void)arg; *(volatile uint32_t *)(register_mapping+at)=v; }
static int native_delay(void *arg,unsigned us) { (void)arg; return udelay(us); }
static uint64_t native_now(void *arg)
{
    (void)arg;
    if (!g_cpu_tsc || !g_tsc_per_ms) return g_ticks*1000;
    uint64_t cycles=ktime_cycles();
    return cycles/g_tsc_per_ms*1000+cycles%g_tsc_per_ms*1000/g_tsc_per_ms;
}
static int native_checkpoint(void *arg,const char *step,int result)
{ (void)arg; return display_fullscreen_checkpoint(step,result); }
static const struct supersavage_mode_io io={
    {0,native_in,native_out,native_read,native_write,true},
    native_read32,native_write32,native_delay,native_now,native_checkpoint
};
static bool extent(uint32_t start,uint32_t bytes)
{
    uint64_t end=(uint64_t)start+bytes;
    if (start<0x100000 || end>UINT32_MAX || (start<g_boot.kernel_end && end>g_boot.kernel_start)) return false;
    for (unsigned i=0;i<g_boot.e820_count;i++) {
        const struct ciuki_e820 *m=&g_boot.e820[i];
        if (m->type==CBI_E820_RAM && start<m->base+m->length && m->base<end) return false;
    }
    return true;
}
static bool claims_retained(void)
{
    bool retained=false;
    for (unsigned i=0;i<NCLAIMS;i++) if (claims[i]>=0) {
        const struct resource *r=registry_get(claims[i]);
        /* Released handles may already belong to a new registry generation.
         * Never release or quarantine that new owner's lease. */
        if (r && (r->generation!=generations[i] || r->state==RS_RELEASED)) claims[i]=-1;
        else retained=true;
    }
    if (!retained && recovery_confirmed)
        saved_mode.saved=saved_mode.touched=saved_mode.planes_saved=false;
    return retained;
}
bool supersavage_display_supported(const struct fb_device *f,uint16_t mode)
{
    if (native_strikes>=NATIVE_STRIKE_LIMIT || !supersavage_mode_supported(mode)) return false;
    if (register_mapping && aperture_mapping)
        return !dos_video_mode(mode) || framebuffer_bytes>=DOS_VBE_LEGACY_BYTES;
    if (claims_retained() || saved_mode.saved) return false;
    const struct pci_func *candidate=0;
    unsigned displays=0;
    for (unsigned i=0;i<pci_count();i++) {
        const struct pci_func *p=pci_get(i);
        if (p && p->class_code==3) { displays++; candidate=p; }
    }
    const struct dos_video_mode *packed=dos_video_mode(mode);
    return displays==1 && candidate && candidate->vendor==0x5333 && candidate->device==0x8C2E &&
        f && f->present && (candidate->command&3)==3 &&
        !(candidate->bar[0]&7) && !(candidate->bar[1]&7) &&
        extent(candidate->bar[0]&~15u,MODE_MMIO_BYTES) &&
        !((candidate->bar[0]&~15u)&(MODE_MMIO_BYTES-1)) &&
        (candidate->bar[1]&~15u)==f->phys && extent(f->phys,f->size) &&
        (!packed || f->size>=DOS_VBE_LEGACY_BYTES) &&
        !((uint64_t)(candidate->bar[0]&~15u)<(uint64_t)f->phys+f->size &&
          f->phys<(uint64_t)(candidate->bar[0]&~15u)+MODE_MMIO_BYTES);
}
int supersavage_display_prepare(const struct fb_device *f,uint16_t mode)
{
    if (native_strikes>=NATIVE_STRIKE_LIMIT) return -EOPNOTSUPP;
    if (claims_retained() || saved_mode.saved) return -EBUSY;
    if (!supersavage_display_supported(f,mode)) return -EOPNOTSUPP;
    for (unsigned i=0;i<pci_count();i++) {
        const struct pci_func *p=pci_get(i);
        if (p && p->class_code==3) adapter=p;
    }
    linear_phys=f->phys; framebuffer_bytes=f->size;
    framebuffer_handle=f->handle; framebuffer_generation=f->generation;
    linear_bytes=dos_video_mode(mode) ? DOS_VBE_LEGACY_BYTES : 0;
    if (!register_window) register_window=vmm_reserve_mmio(MODE_MMIO_BYTES);
    if (!aperture_window) aperture_window=vmm_reserve_mmio(0x20000);
    if (linear_bytes && !linear_window) linear_window=vmm_reserve_mmio(DOS_VBE_LEGACY_BYTES);
    return register_window && aperture_window && (!linear_bytes || linear_window) ? 0 : -ENOMEM;
}
static bool native_idle(int h,gen_t generation)
{
    (void)h; (void)generation;
    /* A retained RAM snapshot is not a hardware writer. Programming is
     * synchronous CPU I/O only: no DMA, IRQ, worker or callback to drain. */
    return !register_mapping && !aperture_mapping && !linear_mapping;
}
static int release_claims(void)
{
    if (register_mapping) vmm_revoke_mmio((void *)register_mapping,MODE_MMIO_BYTES);
    if (aperture_mapping) vmm_revoke_mmio((void *)aperture_mapping,0x20000);
    if (linear_mapping) vmm_revoke_mmio((void *)linear_mapping,DOS_VBE_LEGACY_BYTES);
    register_mapping=aperture_mapping=0;
    linear_mapping=0;
    int e=0;
    for (unsigned i=0;i<NCLAIMS;i++) if (claims[i]>=0) {
        const struct resource *rsc=registry_get(claims[i]);
        if (rsc && (rsc->generation!=generations[i] || rsc->state==RS_RELEASED)) {
            claims[i]=-1; continue;
        }
        if (!rsc || rsc->state!=RS_ACTIVE) {
            registry_quarantine(claims[i],generations[i]); e=-EIO; continue;
        }
        int r=registry_quiesce(claims[i],generations[i],native_idle);
        if (!r) r=registry_release(claims[i],generations[i]);
        if (r) { registry_quarantine(claims[i],generations[i]); e=-EIO; }
        else claims[i]=-1;
    }
    return e;
}
static void strike(void)
{
    if (session_struck || native_strikes>=NATIVE_STRIKE_LIMIT) return;
    session_struck=true;
    const char *stage=saved_mode.bad_stage ? saved_mode.bad_stage : saved_mode.stage;
    klog("[display] native_supersavage strike=%u stage=%s reg=%x expected=%08x actual=%08x",
        ++native_strikes,stage ? stage : "entry",saved_mode.bad_reg,saved_mode.expected,saved_mode.actual);
}
static void outcome(const char *phase,int e)
{
    const char *stage=saved_mode.bad_stage ? saved_mode.bad_stage : saved_mode.stage;
    unsigned reg=saved_mode.bad_reg;
    klog("[display] native_supersavage phase=%s result=%d stage=%s reg=%x reg_space=%s index=%x expected=%08x actual=%08x mask=%08x restore_us=%llu restore_budget_us=200000 refusal=%s",
        phase,e,stage ? stage : "claims",reg,
        reg>=0x8180 ? "mmio" : reg>=0x100 && reg<0x200 ? "sr" : "vga",
        reg>=0x100 && reg<0x200 ? reg-0x100 : reg,
        saved_mode.expected,saved_mode.actual,saved_mode.mask,saved_mode.restore_us,
        saved_mode.refusal ? saved_mode.refusal : "none");
}
/* fx-t29 (img29 de346273): the claim that conflicted, or NCLAIMS. */
#define CLAIM_REGISTERS 1u /* the mode MMIO window inside the register BAR */
static unsigned conflict_claim=NCLAIMS;
static int claim_registers(void)
{
    int e;
    conflict_claim=NCLAIMS;
    /* VGA I/O as two ranges (Windows assignment): 3BCh-3BFh is a parallel port.
     * The mode code reaches the monochrome CRTC aliases when MISC bit 0 is 0. */
    const enum res_type types[]={RES_PORT,RES_MMIO,RES_MMIO,RES_PORT};
    const uint32_t starts[]={CIUKI_VGA_COLOR_FIRST,adapter->bar[0]&~15u,0xA0000,CIUKI_VGA_MONO_FIRST};
    const uint32_t lengths[]={CIUKI_VGA_COLOR_END-CIUKI_VGA_COLOR_FIRST,MODE_MMIO_BYTES,0x20000,
        CIUKI_VGA_MONO_END-CIUKI_VGA_MONO_FIRST};
    for (unsigned i=0;i<NCLAIMS;i++) {
        /* The registry can consume an exact-range offer from a stopped
         * accelerator. Unoffered/unsafe quarantines still conflict. */
        claims[i]=registry_claim(types[i],starts[i],starts[i]+lengths[i],"supersavage-mode",false);
        /* The registry answers an overlap with -EINVAL (the ranges are
         * validated by supported()); -EBUSY/-ENOMEM stay transient. */
        if (claims[i]<0) { e=claims[i]; claims[i]=-1; if (e==-EINVAL) conflict_claim=i; goto failed; }
        generations[i]=registry_get(claims[i])->generation;
        if ((e=registry_activate(claims[i],generations[i]))) goto failed;
    }
    register_mapping=vmm_replace_mmio(register_window,MODE_MMIO_BYTES,starts[1],MODE_MMIO_BYTES);
    aperture_mapping=vmm_replace_mmio(aperture_window,0x20000,0xA0000,0x20000);
    if (!register_mapping || !aperture_mapping) { e=-ENOMEM; goto failed; }
    return 0;
failed:
    {
        int released=release_claims();
        return released ? released : e;
    }
}
int supersavage_display_begin(uint16_t mode)
{
    linear_mode=0;
    published=false;
    if (native_strikes>=NATIVE_STRIKE_LIMIT) return -EOPNOTSUPP;
    if (!adapter || !register_window || !aperture_window || claims_retained() || saved_mode.saved) return -EBUSY;
    session_struck=restore_failed=recovery_confirmed=false;
    /* Nothing is saved (checked above): the claim record must not repeat an
     * earlier session's stage, register or refusal. */
    saved_mode.stage=saved_mode.bad_stage=saved_mode.refusal=0;
    saved_mode.bad_reg=saved_mode.expected=saved_mode.actual=saved_mode.mask=0;
    saved_mode.restore_us=0;
    int e=display_fullscreen_checkpoint("native-claim",0);
    if (e) return e;
    e=claim_registers();
    if (e) goto failed;
    if (linear_bytes) {
        /* fbdev_change_begin has stopped acceleration, revoked desktop
         * aliases and proved this lease idle. Borrow it only for this
         * synchronous transaction; there is no competing registry owner. */
        const struct resource *fb=registry_get(framebuffer_handle);
        if (!fb || fb->generation!=framebuffer_generation || fb->state!=RS_QUIESCING ||
            fb->type!=RES_MMIO || fb->start!=linear_phys || fb->end-linear_phys<linear_bytes) {
            e=-EIO; goto failed;
        }
        linear_mapping=vmm_replace_framebuffer(linear_window,DOS_VBE_LEGACY_BYTES,linear_phys,DOS_VBE_LEGACY_BYTES);
        if (!linear_mapping) { e=-ENOMEM; goto failed; }
    }
    e=supersavage_mode_save(&saved_mode,&io);
    klog("[display] native_supersavage state result=%d cr31=%02x cr3a=%02x cr58=%02x cr66=%02x cr67=%02x cr69=%02x panel=%02x sr12=%02x sr13=%02x sr29=%02x sr15=%02x sr1b=%02x sr54=%02x sr56=%02x sr59=%02x sr5b=%02x mode=%x refusal=%s",
        e,saved_mode.cr[0x31],saved_mode.cr[0x3A],saved_mode.cr[0x58],saved_mode.cr[0x66],
        saved_mode.cr[0x67],saved_mode.cr[0x69],saved_mode.cr[0x6B],saved_mode.sr[0x12],
        saved_mode.sr[0x13],saved_mode.sr[0x29],saved_mode.sr[0x15],saved_mode.sr[0x1B],
        saved_mode.sr[0x54],saved_mode.sr[0x56],saved_mode.sr[0x59],saved_mode.sr[0x5B],
        mode,saved_mode.refusal ? saved_mode.refusal : "none");
    if (!e) e=supersavage_mode_enter(&saved_mode,&io,mode);
    if (!e && dos_video_mode(mode)) linear_mode=mode;
    outcome("enter",e);
    /* A head refusal before any scanout mutation is ordinary firmware
     * selection, not evidence of unsafe native hardware. */
    if (e && (e!=-EOPNOTSUPP || saved_mode.saved || saved_mode.touched)) strike();
    /* display_fullscreen_end owns rollback, including a partial save. */
    return e;
failed:
    /* fx-t29 (img29 de346273, every DOS full screen after the 3D lockup):
     * a failed accelerator whose stop was abandoned keeps its register BAR
     * lease quarantined (no takeover offer without an idle proof). The
     * native path cannot program the CRTC beside it, but the video BIOS
     * never claims that BAR: like Windows 98 falling back to the standard
     * VGA/VESA path, select the firmware before any register access instead
     * of refusing the mode change. A conflict on the VGA ports or the A000h
     * aperture names an owner the firmware path needs too: still refused. */
    if (e==-EINVAL && conflict_claim==CLAIM_REGISTERS) {
        e=-EOPNOTSUPP; saved_mode.refusal="accelerator-lease";
    }
    outcome("claim",e);
    int released=release_claims();
    return released ? released : e;
}
int supersavage_display_set_mode(uint16_t mode)
{
    if (!saved_mode.saved || !register_mapping || !aperture_mapping || published) return -EIO;
    if (!supersavage_mode_supported(mode)) return -EOPNOTSUPP;
    const struct dos_video_mode *m=dos_video_mode(mode);
    if (m && framebuffer_bytes<DOS_VBE_LEGACY_BYTES) return -EOPNOTSUPP;
    const struct resource *fb=registry_get(framebuffer_handle);
    if (!fb || fb->generation!=framebuffer_generation || fb->state!=RS_QUIESCING ||
        fb->type!=RES_MMIO || fb->start!=linear_phys || fb->end-linear_phys<framebuffer_bytes) return -EIO;
    if (linear_mapping) vmm_revoke_mmio((void *)linear_mapping,DOS_VBE_LEGACY_BYTES);
    linear_mapping=0; linear_mode=0;
    linear_bytes=m ? DOS_VBE_LEGACY_BYTES : 0;
    if (m) {
        if (!linear_window) linear_window=vmm_reserve_mmio(DOS_VBE_LEGACY_BYTES);
        if (!linear_window) return -ENOMEM;
        linear_mapping=vmm_replace_framebuffer(linear_window,DOS_VBE_LEGACY_BYTES,linear_phys,DOS_VBE_LEGACY_BYTES);
        if (!linear_mapping) return -ENOMEM;
    }
    /* saved_mode remains the desktop snapshot across the entire session. */
    int e=supersavage_mode_enter(&saved_mode,&io,mode);
    if (!e && m) linear_mode=mode;
    if (e) strike();
    outcome("mode",e);
    return e;
}
int supersavage_display_end(void)
{
    linear_mode=0;
    if (published && !register_mapping && !aperture_mapping) {
        if (claims_retained()) return -EIO;
        int e=claim_registers();
        if (e) return e;
    }
    /* A previous end revoked these aliases, even if proof failed. A failed
     * claim may also reach rollback without ever mapping the registers. */
    if (!register_mapping || !aperture_mapping) return release_claims();
    if (linear_mapping) vmm_revoke_mmio((void *)linear_mapping,DOS_VBE_LEGACY_BYTES);
    linear_mapping=0;
    int e=supersavage_mode_restore(&saved_mode,&io);
    outcome("restore",e);
    restore_failed=e!=0;
    /* Even failed readback must relinquish CPU access so the display service
     * can attempt a VBE mode set. Registry failures still quarantine. */
    int released=release_claims();
    return e ? e : released;
}
void supersavage_display_complete(bool recovered)
{
    /* Only the display service can prove the mediated VBE fallback and
     * framebuffer commit succeeded. Never retry a stale desktop snapshot. */
    if (restore_failed) {
        klog("[display] native_supersavage recovery=%s stage=%s",
            recovered ? "verified" : "failed",saved_mode.bad_stage ? saved_mode.bad_stage : saved_mode.stage);
        /* A recovered restore is usable. Only an unrecovered restore (or
         * the independently recorded entry failure) consumes a strike. */
        if (!recovered) strike();
    }
    if (!recovered) return;
    restore_failed=false;
    published=false;
    recovery_confirmed=true;
    (void)claims_retained();
}
int supersavage_display_write(uint32_t offset,const void *data,uint32_t bytes)
{
    if (!linear_mapping || offset>linear_bytes || bytes>linear_bytes-offset) return -EIO;
    const uint8_t *p=data;
    for (unsigned i=0;i<bytes;i++) linear_mapping[offset+i]=p[i];
    return 0;
}
int supersavage_display_lfb(struct display_lfb *out)
{
    const struct dos_video_mode *m=dos_video_mode(linear_mode);
    const struct resource *r=registry_get(framebuffer_handle);
    if (!out || !m || !linear_mapping || !r || r->generation!=framebuffer_generation ||
        r->state!=RS_QUIESCING || r->type!=RES_MMIO || r->start!=linear_phys ||
        r->end-r->start<linear_bytes || (linear_phys&(PAGE_SIZE-1))) return -EOPNOTSUPP;
    uint32_t cache=0;
    /* The provider alias is already present. Find its uniform cache policy,
     * refusing any mixed alias instead of creating a conflicting mapping. */
    if (!vmm_cache_alias_ok(linear_phys,linear_bytes,cache)) {
        cache=PTE_PCD|PTE_PWT;
        if (!vmm_cache_alias_ok(linear_phys,linear_bytes,cache)) return -EOPNOTSUPP;
    }
    *out=(struct display_lfb){.physical=linear_phys,.bytes=linear_bytes,.pitch=m->pitch,
        .width=m->width,.height=m->height,.bpp=m->bpp,.cache_flags=cache,.mapped=linear_mapping};
    return 0;
}

/* Publish packed scanout without retaining a second owner/alias of fbdev's
 * new generation. Register programming/readback is the same as the DOS path. */
int supersavage_display_publish(struct fb_device *out)
{
    const struct dos_video_mode *m=dos_video_mode(linear_mode);
    struct display_lfb lfb;
    if (!out || !m || m->bpp!=16 || supersavage_display_lfb(&lfb)) return -EOPNOTSUPP;
    *out=(struct fb_device){.phys=lfb.physical,.size=m->pitch*m->height,
        .pitch=m->pitch,.width=m->width,.height=m->height,.bpp=m->bpp,
        .red_size=5,.red_pos=11,.green_size=6,.green_pos=5,.blue_size=5,
        .mode_id=m->number};
    /* Keep published true on release failure so end can attempt recovery;
     * a retained unsafe registry claim still refuses reacquisition. */
    published=true;
    return release_claims();
}
