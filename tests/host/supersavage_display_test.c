/* Display-provider ownership lifecycle, with the production register model.
 * SPDX-License-Identifier: GPL-2.0-only */
#define main register_model_main
#include "supersavage_mode_test.c"
#undef main
#include <ciuki/cpu.h>
#include <ciuki/registry.h>
#include "../../src/kernel/drivers/video/s3savage/supersavage_display.h"
#include <ciuki/fbdev.h>
#include <stdlib.h>
#include <stdarg.h>
static struct pci_func gpu={.vendor=0x5333,.device=0x8C2E,.class_code=3,.command=3,.bar={0xF0000000,0xE0000000}};
struct ciuki_boot_info g_boot;
volatile uint64_t g_ticks;
bool g_cpu_tsc;
uint64_t g_tsc_per_ms;
static struct resource leases[32];
static bool offered[32];
static unsigned nleases,claims_attempted,mapped,revoked;
static unsigned fail_claim,fail_map,fail_activate;
static bool extra_gpu;
static const char *runtime_fail_step;
static void *windows[3];
static struct resource framebuffer;
static unsigned nwindows;
unsigned pci_count(void) { return extra_gpu ? 2 : 1; }
const struct pci_func *pci_get(unsigned i) { return i<pci_count() ? &gpu : 0; }
int registry_claim(enum res_type t,uint32_t start,uint32_t end,const char *owner,bool share)
{
    assert(!share && (!strcmp(owner,"supersavage-mode") || !strcmp(owner,"firmware-test")));
    if (++claims_attempted==fail_claim) return -EBUSY;
    unsigned h=nleases;
    for (unsigned i=0;i<nleases;i++) {
        if (leases[i].state==RS_RELEASED || leases[i].end<=start || leases[i].start>=end || leases[i].type!=t) continue;
        if (offered[i] && leases[i].state==RS_QUARANTINED && start==leases[i].start && end==leases[i].end &&
            !strcmp(owner,"supersavage-mode")) h=i;
        else return -EINVAL; /* registry.c answers an overlap with -EINVAL */
    }
    assert(h<ARRAY_SIZE(leases));if (h==nleases) nleases++;
    gen_t next=leases[h].generation+1;
    leases[h]=(struct resource){t,start,end,owner,next,RS_CLAIMED,false};offered[h]=false;return (int)h;
}
const struct resource *registry_get(unsigned h) { if (h==99) return &framebuffer;assert(h<nleases);return &leases[h]; }
int registry_activate(int h,gen_t g)
{ assert(leases[h].generation==g && leases[h].state==RS_CLAIMED);if ((unsigned)h+1==fail_activate) return -EIO;leases[h].state=RS_ACTIVE;return 0; }
int registry_quiesce(int h,gen_t g,registry_idle_proof_fn proof)
{ assert(leases[h].generation==g && leases[h].state==RS_ACTIVE);leases[h].state=RS_QUIESCING;assert(proof(h,g));return 0; }
int registry_release(int h,uint32_t g)
{ assert(leases[h].generation==g && leases[h].state==RS_QUIESCING);leases[h].state=RS_RELEASED;return 0; }
int registry_quarantine(int h,gen_t g)
{ assert(leases[h].generation==g);leases[h].state=RS_QUARANTINED;return 0; }
void *vmm_reserve_mmio(uint32_t bytes)
{ assert(nwindows<3);windows[nwindows]=calloc(1,bytes);assert(windows[nwindows]);return windows[nwindows++]; }
void *vmm_replace_mmio(void *window,uint32_t cap,uint32_t phys,uint32_t bytes)
{ (void)phys;assert(window && cap==bytes);return ++mapped==fail_map ? 0 : window; }
void *vmm_replace_framebuffer(void *window,uint32_t cap,uint32_t phys,uint32_t bytes)
{ return vmm_replace_mmio(window,cap,phys,bytes); }
static uint32_t export_cache;
bool vmm_cache_alias_ok(uint32_t phys,uint32_t bytes,uint32_t flags)
{ assert(phys==gpu.bar[1] && bytes==DOS_VBE_LEGACY_BYTES);return flags==export_cache; }
void vmm_revoke_mmio(void *window,uint32_t bytes) { assert(window && bytes);revoked++; }
int udelay(uint32_t us) { card.us+=us;return 0; }
uint64_t ktime_cycles(void) { return card.us; }
int display_fullscreen_checkpoint(const char *step,int error)
{ (void)error;return runtime_fail_step && !strcmp(runtime_fail_step,step) ? -EIO : 0; }
static char strike_records[3][256];
static unsigned strike_count;
static char state_record[768],enter_record[512];
void klog(const char *fmt,...)
{
    char *record;
    size_t bytes;
    if (strstr(fmt,"strike=")) {
        assert(strike_count<ARRAY_SIZE(strike_records));
        record=strike_records[strike_count++];bytes=sizeof(strike_records[0]);
    } else if (strstr(fmt,"state result=")) {
        record=state_record;bytes=sizeof(state_record);
    } else if (strstr(fmt,"phase=")) {
        /* Entry is asserted before end emits its separate restore record. */
        record=enter_record;bytes=sizeof(enter_record);
    } else return;
    va_list ap;va_start(ap,fmt);
    int n=vsnprintf(record,bytes,fmt,ap);
    va_end(ap);
    assert(n>=0 && (size_t)n<bytes);
}
static uint8_t port_in(uint16_t p) { return input(&card,p); }
static void port_out(uint16_t p,uint8_t v) { output(&card,p,v); }
static int mode_save(struct supersavage_mode *s,const struct supersavage_mode_io *real)
{
    assert(real && mapped>=2 && nleases>=4);
    for (unsigned i=nleases-4;i<nleases;i++) assert(leases[i].state==RS_ACTIVE);
    return supersavage_mode_save(s,&bus);
}
static int mode_enter(struct supersavage_mode *s,const struct supersavage_mode_io *real,uint16_t mode)
{ (void)real;return supersavage_mode_enter(s,&bus,mode); }
static int mode_restore(struct supersavage_mode *s,const struct supersavage_mode_io *real)
{ (void)real;return supersavage_mode_restore(s,&bus); }
#define inb port_in
#define outb port_out
#define supersavage_mode_save mode_save
#define supersavage_mode_enter mode_enter
#define supersavage_mode_restore mode_restore
#include "../../src/kernel/drivers/video/s3savage/supersavage_display.c"
#undef supersavage_mode_save
#undef supersavage_mode_enter
#undef supersavage_mode_restore
#undef inb
#undef outb
static struct fb_device desktop;
static void runtime_fixture(void)
{
    for (unsigned i=0;i<nwindows;i++) free(windows[i]);nwindows=0;
    published=false;
    register_window=aperture_window=linear_window=0;register_mapping=aperture_mapping=linear_mapping=0;
    memset(&saved_mode,0,sizeof(saved_mode));native_strikes=0;session_struck=restore_failed=recovery_confirmed=false;strike_count=0;adapter=0;
    for (unsigned i=0;i<NCLAIMS;i++) claims[i]=-1;
    memset(leases,0,sizeof(leases));memset(offered,0,sizeof(offered));nleases=claims_attempted=mapped=revoked=0;
    fail_claim=fail_map=fail_activate=0;extra_gpu=false;runtime_fail_step=0;
    fixture();gpu.command=3;gpu.bar[0]=0xF0000000;gpu.bar[1]=0xE0000000;
    state_record[0]=enter_record[0]=0;
    g_boot=(struct ciuki_boot_info){.kernel_start=0x100000,.kernel_end=0x500000,.e820_count=1};
    g_boot.e820[0]=(struct ciuki_e820){0x100000,0x7F00000,CBI_E820_RAM,1};
    desktop=(struct fb_device){.present=true,.phys=0xE0000000,.size=1024*768*4,.handle=99,.generation=1};
    framebuffer=(struct resource){RES_MMIO,desktop.phys,desktop.phys+desktop.size,"fbdev",1,RS_QUIESCING,false};
}
static void ownership(void)
{
    runtime_fixture();gpu.command=2;
    assert(supersavage_display_prepare(&desktop,0x13)==-EOPNOTSUPP && !claims_attempted && !card.reads && !nwindows);
    gpu.command=3;extra_gpu=true;assert(supersavage_display_prepare(&desktop,0x13)==-EOPNOTSUPP);
    extra_gpu=false;gpu.bar[0]=0x100000;assert(supersavage_display_prepare(&desktop,0x13)==-EOPNOTSUPP);
    gpu.bar[0]=0xF0000000;
    assert(!supersavage_display_prepare(&desktop,0x13) && !claims_attempted && !card.reads);
    assert(!supersavage_display_begin(0x13));
    assert(leases[0].start==0x3C0 && leases[0].end==0x3E0 && leases[1].start==0xF0000000 &&
           leases[1].end==0xF0080000 && leases[2].start==0xA0000 && leases[2].end==0xC0000 &&
           leases[3].type==RES_PORT && leases[3].start==0x3B0 && leases[3].end==0x3BC); /* never 3BC-3BF */
    /* Exercise the real halfword MMIO transport on the reserved window. */
    native_write32(NULL,0x81C8,0x12345678);assert(native_read32(NULL,0x81C8)==0x12345678);
    assert(!supersavage_display_end() && revoked==2 && !native_strikes);
    for (unsigned i=0;i<4;i++) assert(leases[i].state==RS_RELEASED);
    assert(!memcmp(card.vga.plane,original.vga.plane,sizeof(card.vga.plane)));
    puts("PASS SuperSavage provider ownership: side-effect-free PCI/BAR/decode preflight, exclusive VGA/MMIO/A000 leases, halfword stream readback, revoked aliases before release");
}
static void accelerator_quarantine(void)
{
    for (unsigned offer=0;offer<2;offer++) {
        runtime_fixture();
        leases[0]=(struct resource){RES_PORT,0x3C0,0x3E0,"savage-vga",71,RS_QUARANTINED,false};
        leases[1]=(struct resource){RES_MMIO,0xF0000000,0xF0080000,"savage2d",72,RS_QUARANTINED,false};
        nleases=2;offered[0]=offered[1]=offer;
        assert(!supersavage_display_prepare(&desktop,0x13));
        int e=supersavage_display_begin(0x13);
        if (!offer) {
            /* The VGA ports conflict first: the firmware needs them too. */
            assert(e==-EINVAL && !card.reads && leases[0].generation==71 && leases[1].generation==72);
        } else {
            assert(!e && leases[0].state==RS_ACTIVE && leases[1].state==RS_ACTIVE);
            assert(leases[0].generation!=71 && leases[1].generation!=72);
        }
        assert(!supersavage_display_end());
    }
    puts("PASS f3-43 SuperSavage: accelerator quarantine with proven access handoff enters native mode; unoffered quarantine refuses without VGA access");
}
/* fx-t29, img29 hardware log de346273 (lines 459-462, 680-698 and every
 * later request): the 3D lockup quarantined the 2D engine, its stop was
 * abandoned (continuation=abandon) and its register BAR lease stayed
 * quarantined without a takeover offer (no idle proof). Every DOS full
 * screen then logged "native_supersavage phase=claim result=-22
 * stage=claims ... refusal=none" and stayed windowed. The provider must hand
 * the request to the video BIOS (the path img25/img26 used on this panel and
 * img29 itself used for the 112h/118h modes after the lockup) without any
 * register access, and must never touch the accelerator's lease. */
static void img29_quarantined_accelerator(void)
{
    const unsigned modes[]={0x13,0x13,0x13,0x101,0x111};
    runtime_fixture();
    leases[0]=(struct resource){RES_MMIO,0xF0000000,0xF0080000,"savage2d",524,RS_QUARANTINED,false};
    nleases=1;
    for (unsigned i=0;i<ARRAY_SIZE(modes);i++) {
        unsigned before=nleases;
        assert(!supersavage_display_prepare(&desktop,modes[i]));
        int e=supersavage_display_begin(modes[i]);
        assert(e==-EOPNOTSUPP && !card.reads && !card.memcycles && !saved_mode.saved && !saved_mode.touched);
        assert(strstr(enter_record,"phase=claim result=-95 stage=claims") &&
               strstr(enter_record,"refusal=accelerator-lease"));
        assert(!register_mapping && !aperture_mapping && !linear_mapping && !claims_retained());
        assert(leases[0].state==RS_QUARANTINED && leases[0].generation==524 &&
               !strcmp(leases[0].owner,"savage2d")); /* never released or reused */
        for (unsigned j=1;j<nleases;j++) assert(leases[j].state==RS_RELEASED);
        assert(nleases<=before+1); /* the colour VGA claim only, released */
        /* display.c's -EOPNOTSUPP route: end, complete, firmware video. */
        assert(!supersavage_display_end());
        supersavage_display_complete(true);
        assert(!native_strikes && !strike_count && !published);
    }
    /* A conflict on a range the video BIOS needs is not a firmware choice. */
    runtime_fixture();
    leases[0]=(struct resource){RES_PORT,0x3C0,0x3E0,"savage-vga",71,RS_QUARANTINED,false};
    nleases=1;
    assert(!supersavage_display_prepare(&desktop,0x13));
    assert(supersavage_display_begin(0x13)==-EINVAL && !card.reads);
    assert(strstr(enter_record,"phase=claim result=-22 stage=claims") && strstr(enter_record,"refusal=none"));
    assert(!supersavage_display_end() && leases[0].state==RS_QUARANTINED && leases[0].generation==71);
    /* A transient claim failure stays a refusal too (retry, no fallback). */
    runtime_fixture();fail_claim=2;
    assert(!supersavage_display_prepare(&desktop,0x13) && supersavage_display_begin(0x13)==-EBUSY);
    assert(!supersavage_display_end());
    puts("PASS fx-t29 img29 replay: quarantined accelerator register lease selects the video BIOS (claim result=-95 refusal=accelerator-lease, no register access, accelerator lease untouched, no strike); VGA port conflict and transient claim failure still refuse");
}
static void packed_ownership(void)
{
    const unsigned modes[]={0x101,0x103,0x111,0x114};
    for (unsigned i=0;i<ARRAY_SIZE(modes);i++) {
        runtime_fixture();assert(supersavage_display_supported(&desktop,modes[i]) && !nwindows && !card.reads);
        assert(!supersavage_display_prepare(&desktop,modes[i]));
        assert(!supersavage_display_begin(modes[i]) && linear_mapping && mapped==3);
        struct display_lfb exported;
        for (unsigned cache=0;cache<2;cache++) {
            export_cache=cache ? PTE_PCD|PTE_PWT : 0;
            assert(!supersavage_display_lfb(&exported));
            const struct dos_video_mode *m=dos_video_mode(modes[i]);
            assert(exported.physical==desktop.phys && exported.mapped==linear_mapping &&
                exported.bytes==DOS_VBE_LEGACY_BYTES && exported.pitch==m->pitch && exported.width==m->width &&
                exported.height==m->height && exported.bpp==m->bpp && exported.cache_flags==export_cache);
        }
        export_cache=0;
        uint8_t bytes[]={1,2,3,4};
        assert(!supersavage_display_write(DOS_VBE_LEGACY_BYTES-4,bytes,4));
        assert(!memcmp((void *)(linear_mapping+DOS_VBE_LEGACY_BYTES-4),bytes,4));
        assert(supersavage_display_write(DOS_VBE_LEGACY_BYTES-3,bytes,4)==-EIO);
        assert(!supersavage_display_end() && !linear_mapping && revoked==3);
        assert(supersavage_display_lfb(&exported)==-EOPNOTSUPP);
        assert(supersavage_display_write(0,bytes,4)==-EIO);
        restored();
    }
    runtime_fixture();assert(!supersavage_display_supported(&desktop,0x110));
    assert(!supersavage_display_prepare(&desktop,0x111));framebuffer.state=RS_ACTIVE;
    assert(supersavage_display_begin(0x111)==-EIO && !card.reads && !linear_mapping);
    runtime_fixture();assert(!supersavage_display_prepare(&desktop,0x114));fail_map=3;
    assert(supersavage_display_begin(0x114)==-ENOMEM && !card.reads && !linear_mapping);
    runtime_fixture();desktop.size=640*480*2;
    assert(!supersavage_display_supported(&desktop,0x101));
    assert(!supersavage_display_prepare(&desktop,0x13) && !supersavage_display_begin(0x13));
    assert(!supersavage_display_supported(&desktop,0x101));
    assert(!supersavage_display_end());
    puts("PASS f3-37 provider: four packed modes, bounded BAR1 writes, quiesced framebuffer generation required, alias revoked before restore, mapping failure rollback");
}
static void refusal_and_recovery(void)
{
    for (unsigned i=1;i<=3;i++) {
        runtime_fixture();assert(!supersavage_display_prepare(&desktop,0x13));fail_claim=i;
        assert(supersavage_display_begin(0x13)==-EBUSY && !card.reads);
        assert(!supersavage_display_end());
        for (unsigned j=0;j<nleases;j++) assert(leases[j].state==RS_RELEASED);
        fail_claim=0;
        assert(!native_strikes && !supersavage_display_prepare(&desktop,0x13) && !supersavage_display_begin(0x13));
        assert(!supersavage_display_end());supersavage_display_complete(true);
    }
    for (unsigned i=1;i<=2;i++) {
        runtime_fixture();assert(!supersavage_display_prepare(&desktop,0x13));fail_map=i;
        assert(supersavage_display_begin(0x13)==-ENOMEM && !card.reads);
        assert(!supersavage_display_end());
    }
    runtime_fixture();assert(!supersavage_display_prepare(&desktop,0x13));fail_activate=2;
    assert(supersavage_display_begin(0x13)==-EIO && !native_strikes && leases[1].state==RS_QUARANTINED && !card.reads);
    assert(supersavage_display_prepare(&desktop,0x13)==-EBUSY);
    supersavage_display_complete(true); /* cannot reset a quarantined lease */
    assert(supersavage_display_prepare(&desktop,0x13)==-EBUSY && leases[1].state==RS_QUARANTINED);
    /* Observe a released/reused handle without touching its new owner. */
    leases[1].generation++;leases[1].state=RS_ACTIVE;
    assert(!supersavage_display_prepare(&desktop,0x13) && !native_strikes);
    assert(leases[1].state==RS_ACTIVE);
    runtime_fixture();assert(!supersavage_display_prepare(&desktop,0x13));card.cr[0x6B]=0x82;
    assert(supersavage_display_begin(0x13)==-EOPNOTSUPP && !card.memcycles);
    assert(!supersavage_display_end() && !native_strikes);
    supersavage_display_complete(true);
    puts("PASS f3-39 resources: transient claim/map refusal costs no strike, activation quarantine persists until ownership released/replaced; no foreign generation mutated");
    runtime_fixture();card.sr[0x58]=0;
    assert(!supersavage_display_prepare(&desktop,0x13) && !supersavage_display_begin(0x13));
    card.sr[0x58]=8;
    assert(!supersavage_display_end() && !native_strikes && !saved_mode.saved && revoked==2);
    for (unsigned i=0;i<4;i++) assert(leases[i].state==RS_RELEASED);
    puts("PASS f3-36 provider retained SR58 bit 3: successful restore and complete lease return");
}
static void strikes_and_retry(void)
{
    runtime_fixture();
    for (unsigned n=0;n<4;n++) {
        assert(!supersavage_display_prepare(&desktop,0x13) && !supersavage_display_begin(0x13));
        card.sr[0x12]^=1;card.drop_sr=0x12;
        assert(supersavage_display_end()==-EIO && saved_mode.saved);
        card=original;
        supersavage_display_complete(true);
        assert(!native_strikes && !strike_count && !saved_mode.saved);
        assert(supersavage_display_supported(&desktop,0x13));
    }
    runtime_fixture();
    for (unsigned n=1;n<=3;n++) {
        assert(supersavage_display_supported(&desktop,0x13));
        assert(!supersavage_display_prepare(&desktop,0x13) && !supersavage_display_begin(0x13));
        card.sr[0x12]^=1;card.drop_sr=0x12;
        assert(supersavage_display_end()==-EIO && saved_mode.saved && !register_mapping && !aperture_mapping);
        for (unsigned i=0;i<nleases;i++) assert(leases[i].state==RS_RELEASED);
        assert(native_strikes==n-1 && supersavage_display_prepare(&desktop,0x13)==-EBUSY);
        unsigned reads=card.reads;
        assert(!supersavage_display_end() && card.reads==reads); /* revoked aliases */
        supersavage_display_complete(false);
        supersavage_display_complete(false); /* failed fallback is idempotent */
        assert(native_strikes==n && saved_mode.saved);
        card=original; /* mediated firmware recovery, independently verified by display tests */
        supersavage_display_complete(true);
        supersavage_display_complete(true); /* idempotent */
        assert(native_strikes==n && strike_count==n && !saved_mode.saved);
        char label[32];snprintf(label,sizeof(label),"strike=%u stage=",n);
        assert(strstr(strike_records[n-1],label) && strstr(strike_records[n-1],"native-restore-panel-clock") &&
               strstr(strike_records[n-1],"reg=112 expected=") && strstr(strike_records[n-1]," actual="));
    }
    unsigned attempted=claims_attempted,reads=card.reads;
    assert(!supersavage_display_supported(&desktop,0x13));
    assert(supersavage_display_prepare(&desktop,0x13)==-EOPNOTSUPP &&
           supersavage_display_begin(0x13)==-EOPNOTSUPP);
    assert(attempted==claims_attempted && reads==card.reads && strike_count==3);
    runtime_fixture();
    for (unsigned n=1;n<=3;n++) {
        assert(!supersavage_display_prepare(&desktop,0x13));
        card.drop_cr=0x67;card.drop_once=true;
        assert(supersavage_display_begin(0x13)==-EIO && native_strikes==n && strike_count==n);
        assert(strstr(strike_records[n-1],"stage=native-streams-off reg=67"));
        /* Both entry and restore fail: one strike for the whole session. */
        card.sr[0x12]^=1;card.drop_sr=0x12;
        assert(supersavage_display_end()==-EIO);
        card=original;supersavage_display_complete(true);
        assert(native_strikes==n && strike_count==n);
    }
    runtime_fixture();
    /* Success does not consume or reset the boot's existing strikes. */
    assert(!supersavage_display_prepare(&desktop,0x13));card.fail_step="native-panel-clock";
    assert(supersavage_display_begin(0x13)==-EIO);card.fail_step=0;
    assert(!supersavage_display_end());supersavage_display_complete(true);
    assert(native_strikes==1);
    card.stage_count=0;
    assert(!supersavage_display_prepare(&desktop,0x13) && !supersavage_display_begin(0x13));
    assert(!supersavage_display_end());supersavage_display_complete(true);
    assert(native_strikes==1 && strike_count==1);
    puts("PASS f0-40 strikes: four recovered restores cost zero; failed native+fallback and entry failures log 1/2/3 once per session; unrecovered snapshot retained; fourth entry at cap performs no I/O");
}
static void present_handoff(void)
{
    runtime_fixture();
    struct card before=card;
    assert(!supersavage_display_prepare(&desktop,0x111));
    assert(!supersavage_display_begin(0x111));
    struct fb_device scanout;
    assert(!supersavage_display_publish(&scanout));
    assert(scanout.phys==desktop.phys && scanout.width==640 && scanout.height==480 &&
        scanout.pitch==1280 && scanout.bpp==16 && scanout.size==614400);
    assert(!register_mapping && !aperture_mapping && !linear_mapping && saved_mode.saved && published);
    for (unsigned i=0;i<nleases;i++) assert(leases[i].state==RS_RELEASED);
    /* fbdev may replace the framebuffer generation while the saved desktop
     * is retained: end must neither borrow nor release that obsolete lease. */
    framebuffer.generation++;
    unsigned maps=mapped;
    assert(!supersavage_display_end() && mapped==maps+2);
    supersavage_display_complete(true);
    assert(!saved_mode.saved && !published);
    assert(!memcmp(card.cr,before.cr,sizeof(card.cr)) && !memcmp(card.sr,before.sr,sizeof(card.sr)));
    puts("PASS fx-biosvm native present: real packed programming/readback, publish revokes all aliases/claims, desktop snapshot restored after framebuffer generation handoff");
}
static void t23_admission_sequence(void)
{
    /* Recorded img20 sequence (modes 19, 19, 257). Count real provider
     * results, not invented post-change hardware or BIOS invocations. */
    const unsigned modes[]={0x13,0x13,0x101,0x12,0x103,0x111,0x114};
    unsigned admitted=0,refused=0;
    runtime_fixture();t23_fixture();
    for (unsigned i=0;i<ARRAY_SIZE(modes);i++) {
        unsigned cycles=card.memcycles,edges=card.pll_edges;
        assert(!supersavage_display_prepare(&desktop,modes[i]));
        int e=supersavage_display_begin(modes[i]);
        admitted+=e==0;refused+=e==-EOPNOTSUPP;
        assert(e==-EOPNOTSUPP && !saved_mode.saved && !saved_mode.touched);
        assert(strstr(state_record,"state result=-95 cr31=09 cr3a=d5 cr58=13 cr66=89 cr67=d0 cr69=00 panel=02"));
        char mode[32];snprintf(mode,sizeof(mode)," mode=%x refusal=active-lcd",modes[i]);
        assert(strstr(state_record,mode));
        assert(strstr(enter_record,"phase=enter result=-95 stage=native-save reg=6b reg_space=vga index=6b expected=00000001 actual=00000002 mask=000000a7"));
        assert(strstr(enter_record,"refusal=active-lcd"));
        assert(!supersavage_display_end() && !native_strikes && !strike_count);
        supersavage_display_complete(true);
        assert(card.memcycles==cycles && card.pll_edges==edges);
        assert(!register_mapping && !aperture_mapping && !linear_mapping);
        for (unsigned j=0;j<nleases;j++) assert(leases[j].state==RS_RELEASED);
        restored();
        if (i==2) printf("PASS img20 recorded provider sequence: entries=3 native=%u firmware-eligible-refusals=%u strikes=%u; exact scanout/locks and all claims restored\n",admitted,refused,native_strikes);
    }
    assert(!admitted && refused==ARRAY_SIZE(modes));
    puts("PASS img20 provider mode coverage: planar 12h, packed 103h/111h/114h retain exact LCD diagnosis and clean firmware handoff");
}
static void fullscreen_mode_chain(void)
{
    runtime_fixture();
    assert(!supersavage_display_prepare(&desktop,0x13) && !supersavage_display_begin(0x13));
    struct supersavage_mode snapshot=saved_mode;
    const uint16_t modes[]={0x101,0x13,0x101,0x13};
    for (unsigned i=0;i<ARRAY_SIZE(modes);i++) {
        assert(!supersavage_display_set_mode(modes[i]));
        assert(saved_mode.saved && register_mapping && aperture_mapping);
        assert(!memcmp(saved_mode.cr,snapshot.cr,sizeof(snapshot.cr)));
        assert(!memcmp(saved_mode.sr,snapshot.sr,sizeof(snapshot.sr)));
        assert(!memcmp(&saved_mode.vga,&snapshot.vga,sizeof(snapshot.vga)));
        assert(linear_mode==(dos_video_mode(modes[i]) ? modes[i] : 0));
    }
    assert(!supersavage_display_end()); supersavage_display_complete(true);
    assert(!register_mapping && !aperture_mapping && !linear_mapping && !native_strikes);
    puts("PASS fx-dosfsmode native: VGA/packed mode changes retain claims and original desktop register/plane snapshot; one final restore");
}
int main(void)
{
    fullscreen_mode_chain();
    t23_admission_sequence();present_handoff();ownership();accelerator_quarantine();img29_quarantined_accelerator();packed_ownership();refusal_and_recovery();strikes_and_retry();
    runtime_fixture(); card.cr[0x6B]=2;
    for (unsigned n=0;n<4;n++) {
        assert(!supersavage_display_prepare(&desktop,0x101));
        assert(supersavage_display_begin(0x101)==-EOPNOTSUPP && !card.memcycles && !card.pll_edges);
        assert(!supersavage_display_end() && !native_strikes);
        supersavage_display_complete(true);
        assert(!saved_mode.saved && !register_mapping && !aperture_mapping && !linear_mapping);
        for (unsigned i=0;i<nleases;i++) assert(leases[i].state==RS_RELEASED);
    }
    puts("PASS Review round 1 panel provider: repeated clean refusal releases every mapping/claim, no native strikes or programmed pixels/clocks");
    for (unsigned i=0;i<nwindows;i++) free(windows[i]);
    puts("SuperSavage display provider host tests: PASS");return 0;
}
