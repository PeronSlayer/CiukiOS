#include <ciuki/system_settings.h>
/* Read-only PCI nomination, lifecycle metadata and policy.
 * fx-kmod K1 (docs/design/kernel-modules.md KM8, KM10.6, KM10.7.1): entries of
 * the table are built in or stubs; a stub is built from the kernel's manifest
 * and nominated from declarative data alone, the module's own code runs only
 * after fbdev's marker worker began the keyed attempt and kmod_bind returned.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/display_driver.h>
#include <ciuki/kmod.h>
/* The host fixtures that link this file without the loader see no manifest:
 * every module entry point is weak, so no stub exists there. */
#pragma weak kmod_manifest
#pragma weak kmod_enter
#pragma weak kmod_leave
extern void console_splash_accel(bool,bool,const char *) __attribute__((weak));
extern const struct display_driver mach64_driver; /* declarative registration */
extern const struct display_driver rage128_driver; /* declarative registration */
extern const struct display_driver radeon2d_driver; /* declarative registration */
extern const struct display_driver sis300_driver; /* declarative registration */
extern const struct display_driver sis315_driver; /* declarative registration */
extern const struct display_driver trident_blade_driver; /* declarative registration */
extern const struct display_driver chipshiqv_driver; /* declarative registration */
extern const struct display_driver matrox_driver; /* declarative registration */
extern const struct display_driver nv2d_driver; /* declarative registration */
extern const struct display_driver riva128_driver; /* declarative registration */
extern const struct display_driver neomagic_driver; /* declarative registration */
extern const struct display_driver unichrome_driver; /* declarative registration */
extern const struct display_driver tdfx_driver; /* declarative registration */
extern const struct display_driver vmwaresvga_driver; /* declarative registration */
extern const struct display_driver s3savage_driver; /* declarative registration */
extern const struct display_driver s3trio64_driver; /* declarative registration */
extern const struct display_driver s3virge_driver; /* declarative registration */
extern const struct display_driver i740_driver; /* declarative registration */
extern const struct display_driver i810_driver; /* declarative registration */
extern const struct display_driver intel2d_gen2_driver; /* declarative registration */
extern const struct display_driver intel2d_gen3_driver; /* declarative registration */
/* Exact native matches have equal specificity; ties use PCI vendor/family order.
 * An entry is a built-in driver, or the id of a manifest provider (a stub,
 * KM8): K1 moves one family, K2 the rest. Manifest display providers that no
 * entry names are appended in manifest order. */
struct entry { const struct display_driver *builtin; const char *stub_id; };
static const struct entry entries[] = {
    {.builtin=&mach64_driver},
    {.builtin=&rage128_driver},
    {.builtin=&radeon2d_driver},
    {.stub_id="cirrus"},
    {.builtin=&trident_blade_driver},
    {.builtin=&matrox_driver},
    {.builtin=&chipshiqv_driver},
    {.builtin=&sis300_driver},
    {.builtin=&sis315_driver},
    {.builtin=&neomagic_driver},
    {.builtin=&nv2d_driver},
    {.builtin=&unichrome_driver},
    {.builtin=&tdfx_driver},
    {.builtin=&riva128_driver},
    {.builtin=&vmwaresvga_driver},
    {.builtin=&s3savage_driver},
    {.builtin=&s3trio64_driver},
    {.builtin=&s3virge_driver},
    {.builtin=&i740_driver},
    {.builtin=&i810_driver},
    {.builtin=&intel2d_gen2_driver},
    {.builtin=&intel2d_gen3_driver},
};
#define DISPLAY_STUB_MAX 24u
#define DISPLAY_STUB_MATCH_MAX 192u
#define DISPLAY_TABLE_MAX (ARRAY_SIZE(entries)+DISPLAY_STUB_MAX)
/* One stub per manifest display provider. `real` is the loaded module's
 * provider while its binding is committed (a retained slot, KM10.7.1: cleared
 * by display_driver_unbind); the table then names `real` instead of `driver`. */
struct stub {
    struct display_driver driver;
    int provider;                       /* manifest provider index */
    bool excluded;                      /* refused its load or probe this boot */
    const struct display_driver *real;
    struct display_binding_ref binding;
};
static struct stub stubs[DISPLAY_STUB_MAX];
static unsigned stub_count, table_count, stub_match_used;
static struct display_match stub_matches[DISPLAY_STUB_MATCH_MAX];
/* fx-xddxinteg round 4: the framebuffer BAR of each stub match, resolved
 * from the manifest record (its own CKM_FB_BAR, else the provider's). */
static uint8_t stub_bars[DISPLAY_STUB_MATCH_MAX];
static const struct display_driver *drivers[DISPLAY_TABLE_MAX];
static const struct kmod_manifest_header *table_for;
static bool table_built;
static struct stub *stub_of(const struct display_driver *d)
{
    for (unsigned i=0;d && i<stub_count;i++)
        if (&stubs[i].driver==d || stubs[i].real==d) return &stubs[i];
    return 0;
}
static const char *manifest_text(const char *text) { return text && *text ? text : 0; }
static bool make_stub(const struct kmod_manifest *m, unsigned pidx)
{
    if (stub_count==DISPLAY_STUB_MAX) return false;
    const struct kmod_manifest_provider *pr=&m->providers[pidx];
    unsigned first=stub_match_used;
    for (unsigned i=0;i<m->header->device_count;i++) {
        const struct kmod_manifest_device *dv=&m->devices[i];
        if (dv->provider!=pidx || dv->kind!=CKM_META_PCI) continue;
        if (stub_match_used==DISPLAY_STUB_MATCH_MAX) { stub_match_used=first; return false; }
        stub_bars[stub_match_used]=(uint8_t)(dv->framebuffer_bar ? dv->framebuffer_bar-1u : pr->framebuffer_bar);
        stub_matches[stub_match_used++]=(struct display_match){dv->vendor,dv->device,dv->class_code,dv->class_mask};
    }
    struct stub *s=&stubs[stub_count++];
    *s=(struct stub){.provider=(int)pidx};
    s->driver.id=pr->id; s->driver.name=pr->name;
    s->driver.matches=stub_matches+first; s->driver.match_count=stub_match_used-first;
    s->driver.framebuffer_bar=pr->framebuffer_bar;
    for (unsigned i=0;i<DISPLAY_ATTEMPT_FILES;i++) s->driver.attempt_files[i]=manifest_text(pr->attempt_files[i]);
    s->driver.attempt_3d_mask=pr->attempt_3d_mask;
    return true;
}
/* Builds the table from the built-in entries and the running manifest, once
 * per manifest (a host fixture may swap it). Never called with a binding
 * live: the manifest is fixed for the boot. */
static void ensure_table(void)
{
    const struct kmod_manifest *m=kmod_manifest ? kmod_manifest() : 0;
    const struct kmod_manifest_header *h=m && m->header && m->providers ? m->header : 0;
    if (table_built && h==table_for) return;
    table_built=true; table_for=h; stub_count=table_count=stub_match_used=0;
    memset(stubs,0,sizeof(stubs));
    for (unsigned i=0;i<ARRAY_SIZE(entries);i++) {
        if (entries[i].builtin) { drivers[table_count++]=entries[i].builtin; continue; }
        if (!h) continue;
        for (unsigned p=0;p<h->provider_count;p++) {
            const struct kmod_manifest_provider *pr=&m->providers[p];
            if (pr->class_id!=CKM_DISPLAY || strncmp(pr->id,entries[i].stub_id,sizeof(pr->id))) continue;
            if (make_stub(m,p)) drivers[table_count++]=&stubs[stub_count-1].driver;
            break;
        }
    }
    for (unsigned p=0;h && p<h->provider_count;p++) {
        const struct kmod_manifest_provider *pr=&m->providers[p];
        bool named=false;
        for (unsigned i=0;i<stub_count;i++) if (stubs[i].provider==(int)p) named=true;
        if (pr->class_id==CKM_DISPLAY && !named && make_stub(m,p)) drivers[table_count++]=&stubs[stub_count-1].driver;
    }
}
static const struct display_driver *bound;
static const struct pci_func *owner;
/* KM10.7 rule 1: a copy, never a pointer a module could have supplied. */
static char software_reason[32] = "pending";
static char summary_reason[32];
static void copy_text(char *out, unsigned size, const char *in)
{
    unsigned i=0;
    if (in) for (; i+1<size && in[i]; i++) out[i]=in[i];
    if (in && in[i]) out[i ? i-1 : 0]='~';   /* truncation is visible */
    out[i]=0;
}
static struct ciuki_accel_info cached_snapshot;
static void driver_text(char *out, unsigned size, const char *in)
{
    unsigned i=0;
    if (in) for (; i+1<size && in[i]; i++) out[i]=in[i];
    out[i]=0;
}
static uint64_t native_count[CIUKI_ENGINE_OPERATIONS], software_count[CIUKI_ENGINE_OPERATIONS];
static uint64_t command_native_count[14], command_software_count[14];

/* ---- sec-sysvc2: the declared attempt files are boot inputs the policy
 * seals (fs/security_policy.c boot_input): true when leaf, a name in
 * C:\SYSTEM\SETTINGS, is one of them for any registered driver ("%04x"
 * matches four hex digits; letter case ignored, as FAT does). */
static bool attempt_char(char a, char b)
{
    if (a >= 'A' && a <= 'Z') a = (char)(a + 32);
    if (b >= 'A' && b <= 'Z') b = (char)(b + 32);
    return a == b;
}
static bool attempt_match(const char *pattern, const char *leaf)
{
    while (*pattern) {
        if (!strncmp(pattern, "%04x", 4)) {
            for (unsigned i = 0; i < 4; i++, leaf++)
                if (!((*leaf >= '0' && *leaf <= '9') || (*leaf >= 'a' && *leaf <= 'f') || (*leaf >= 'A' && *leaf <= 'F'))) return false;
            pattern += 4;
            continue;
        }
        if (!*leaf || !attempt_char(*pattern, *leaf)) return false;
        pattern++; leaf++;
    }
    return !*leaf;
}
bool display_attempt_file(const char *leaf)
{
    ensure_table();   /* KM8: built-in entries and the manifest's display providers */
    for (unsigned d = 0; leaf && d < table_count; d++)
        for (unsigned i = 0; i < DISPLAY_ATTEMPT_FILES; i++) {
            const char *f = drivers[d]->attempt_files[i];
            if (f && attempt_match(f, leaf)) return true;
        }
    return false;
}
/* ---- end sec-sysvc2 ---- */
bool display_accel_disabled(const char **reason)
{
    if (system_performance && (!system_performance()->graphics || system_performance()->graphics == 3)) { if (reason) *reason = "performance_setting"; return true; }
    if (!system_admit(CIUKI_DEVICE_ACCELERATOR_ID, NULL)) { if (reason) *reason = "hardware_profile"; return true; }
    if (g_boot.flags & CBI_F_SAFE_MODE) { if (reason) *reason = "safe_mode"; return true; }
    /* G14: selective startup, Step-by-step or the ASD agent (bootstat.h
     * class 0, boot flag bit 24). */
    if (g_boot.flags & (1u << CBI_F_SKIP_SHIFT)) { if (reason) *reason = "startup_choice"; return true; }
    for (unsigned i = 0; i < sizeof(g_boot.options) && g_boot.options[i];) {
        unsigned first = i;
        while (i < sizeof(g_boot.options) && g_boot.options[i] &&
               g_boot.options[i] != ' ' && g_boot.options[i] != '\r' && g_boot.options[i] != '\n') i++;
        if (i-first == 7 && !memcmp(g_boot.options+first,"accel=0",7)) {
            if (reason) *reason = "boot_disabled";
            return true;
        }
        if (i < sizeof(g_boot.options) && g_boot.options[i]) i++;
    }
    return false;
}
static bool match_one(const struct display_match *m, const struct pci_func *p)
{ return p->vendor == m->vendor && p->device == m->device && (p->class_code & m->class_mask) == m->class_code; }
static bool match(const struct display_driver *d, const struct pci_func *p)
{
    for (unsigned i = 0; i < d->match_count; i++)
        if (match_one(&d->matches[i], p)) return true;
    return false;
}
/* The framebuffer BAR of `p` for `d`: a stub answers from the manifest (no
 * module code exists yet), a driver from its framebuffer_bar_for or its one
 * BAR. The first matching record decides, as match() does. */
static unsigned framebuffer_bar(const struct display_driver *d, const struct pci_func *p)
{
    const struct stub *s = stub_of(d);
    if (s && &s->driver == d) {
        for (unsigned i = 0; i < d->match_count; i++)
            if (match_one(&d->matches[i], p)) return stub_bars[(unsigned)(d->matches - stub_matches) + i];
        return d->framebuffer_bar;
    }
    return d->framebuffer_bar_for ? d->framebuffer_bar_for(p) : d->framebuffer_bar;
}
static bool owns(const struct display_driver *d, const struct pci_func *p, const struct fb_device *fb)
{
    unsigned bar = framebuffer_bar(d, p);
    /* Firmware-configured 32-bit memory BAR plus the validated VBE extent.
     * No destructive PCI BAR sizing, decode changes or resource claims.
     * A BAR base alone is insufficient: reject RAM aliases, overflow,
     * truncated firmware VRAM and any second display function. */
    if (!fb || !fb->present || !fb->size || !fb->pitch ||
        (p->header_type & 0x7f) || p->class_code != 3 || !(p->command & 2u) ||
        bar >= 6 || (p->bar[bar] & 7u) ||
        (p->bar[bar] & ~15u) != fb->phys || fb->phys < 0x100000 ||
        fb->size > UINT32_MAX-fb->phys || (uint64_t)fb->pitch*fb->height > fb->size ||
        !g_boot.display.vram_bytes || fb->size > g_boot.display.vram_bytes) return false;
    /* Tie the PCI BAR to the complete active framebuffer access lease,
     * not just to a caller-supplied address or an unknown-size PCI BAR. */
    if (fb->handle<0 || !registry_valid(fb->handle,fb->generation)) return false;
    const struct resource *lease=registry_get((unsigned)fb->handle);
    if (!lease || lease->type!=RES_MMIO || lease->state!=RS_ACTIVE ||
        lease->start!=fb->phys || lease->end!=fb->phys+fb->size ||
        !lease->owner || strncmp(lease->owner,"fbdev",sizeof("fbdev"))) return false;
    uint64_t end = (uint64_t)fb->phys + fb->size;
    if (fb->phys < g_boot.kernel_end && end > g_boot.kernel_start) return false;
    for (unsigned i = 0; i < g_boot.e820_count; i++) {
        const struct ciuki_e820 *e = &g_boot.e820[i];
        if (e->type == CBI_E820_RAM && fb->phys < e->base+e->length && end > e->base) return false;
    }
    return true;
}
/* KM8: the manifest's companion records of a stub's provider answer for
 * every entry that has one (before and after its load: KM9 step 15.1 proved
 * the module's own companion() agrees). */
static bool manifest_companion(int provider, const struct pci_func *master, const struct pci_func *f)
{
    const struct kmod_manifest *m=kmod_manifest ? kmod_manifest() : 0;
    if (!m || !m->header || !m->companions) return false;
    for (unsigned i=0;i<m->header->companion_count;i++) {
        const struct kmod_manifest_companion *c=&m->companions[i];
        if ((int)c->provider==provider && master->vendor==c->master_vendor && master->device==c->master_device &&
            f->vendor==c->sub_vendor && f->device==c->sub_device && f->fn>=c->fn_first && f->fn<=c->fn_last) return true;
    }
    return false;
}
/* KM10.3: module code reached from an unlocked path. A built-in driver, a
 * stub (no code) or no driver: nothing is counted. A loaded module's binding
 * must admit the entry; a stopping one refuses and the caller answers as if
 * the entry did not match. */
static bool module_enter(const struct display_driver *d, struct display_binding_ref *token)
{
    *token=(struct display_binding_ref){0,0};
    struct stub *s=stub_of(d);
    if (!s || s->real!=d) return true;
    if (!kmod_enter || !kmod_enter((struct kmod_binding){s->binding.index,s->binding.generation})) return false;
    *token=s->binding;
    return true;
}
void display_driver_leave(const struct display_binding_ref *token)
{
    if (token && token->generation && kmod_leave) kmod_leave((struct kmod_binding){token->index,token->generation});
}
/* fx-tdfxall: a display function a driver of the table declares a
 * subordinate die of function 0 of the same device (display_driver.h
 * companion) is part of that adapter, not a second display. */
static bool companion(const struct display_driver *const *table, unsigned count, const struct pci_func *f)
{
    if (!f->fn) return false;
    for (unsigned i = 0; i < pci_count(); i++) {
        const struct pci_func *master = pci_get(i);
        if (!master || master == f || master->fn || master->bus != f->bus || master->dev != f->dev ||
            master->class_code != 3) continue;
        for (unsigned n = 0; n < count; n++) {
            if (!table[n] || !match(table[n], master)) continue;
            const struct stub *s=stub_of(table[n]);
            if (s) { if (manifest_companion(s->provider,master,f)) return true; continue; }
            if (table[n]->companion && table[n]->companion(master, f)) return true;
        }
    }
    return false;
}
/* KM9 step 15.1 (the class ops' verify): the module's own companion() on
 * every display function of the device's slot against the manifest's records
 * of that provider; disagreement refuses the load (meta field=companion). */
int display_driver_verify_companion(uint32_t provider, const void *ops, const struct kmod_device *dev)
{
    const struct display_driver *real=ops;
    if (!real || !dev) return -1;
    for (unsigned i=0;i<pci_count();i++) {
        const struct pci_func *f=pci_get(i);
        if (!f || f->class_code!=3 || !f->fn || f->bus!=dev->bus || f->dev!=dev->dev) continue;
        for (unsigned k=0;k<pci_count();k++) {
            const struct pci_func *master=pci_get(k);
            if (!master || master==f || master->fn || master->bus!=f->bus || master->dev!=f->dev ||
                master->class_code!=3 || !match(real,master)) continue;
            bool mine=real->companion && real->companion(master,f);
            if (mine!=manifest_companion((int)provider,master,f)) return -1;
        }
    }
    return 0;
}
/* KM9 step 15.1, fx-xddxinteg round 4: the loaded driver's framebuffer BAR
 * for the bound function (framebuffer_bar_for, else framebuffer_bar) equals
 * the manifest record the stub owned it through, so nomination before the
 * load and selection after it read the same BAR. 0, or -1: refuse the load
 * with meta field=framebuffer_bar. */
int display_driver_verify_bar(uint32_t provider, const void *ops, const struct kmod_device *dev)
{
    const struct display_driver *real=ops;
    const struct kmod_manifest *m=kmod_manifest ? kmod_manifest() : 0;
    if (!real || !dev || !m || !m->header || provider>=m->header->provider_count) return -1;
    const struct kmod_manifest_provider *pr=&m->providers[provider];
    for (unsigned i=0;i<pci_count();i++) {
        const struct pci_func *f=pci_get(i);
        if (!f || f->bus!=dev->bus || f->dev!=dev->dev || f->fn!=dev->fn) continue;
        for (unsigned d=0;d<m->header->device_count;d++) {
            const struct kmod_manifest_device *dv=&m->devices[d];
            if (dv->provider!=provider || dv->kind!=CKM_META_PCI ||
                !match_one(&(struct display_match){dv->vendor,dv->device,dv->class_code,dv->class_mask},f)) continue;
            unsigned declared=dv->framebuffer_bar ? dv->framebuffer_bar-1u : pr->framebuffer_bar;
            unsigned actual=real->framebuffer_bar_for ? real->framebuffer_bar_for(f) : real->framebuffer_bar;
            return declared==actual ? 0 : -1;
        }
        return 0;   /* not a device of this provider's records: nothing to compare */
    }
    return 0;
}
const struct display_driver *display_driver_select(const struct fb_device *fb,
    const struct display_driver *const *table, unsigned count, const struct pci_func **found)
{
    if (found) *found = 0;
    const struct pci_func *p = 0;
    unsigned displays = 0;
    for (unsigned i = 0; i < pci_count(); i++) {
        const struct pci_func *candidate = pci_get(i);
        if (candidate && candidate->class_code == 3 && !companion(table, count, candidate)) { p = candidate; displays++; }
    }
    if (displays != 1) return 0;
    for (unsigned i = 0; i < count; i++) {
        const struct display_driver *d = table[i];
        if (!d) continue;
        const struct stub *s = stub_of(d);
        if (s && s->excluded && s->real != d) continue;
        if (!(system_admit(CIUKI_DEVICE_ACCELERATOR_ID, d->id) && system_admit(system_pci_id(p->bus, p->dev, p->fn), d->id) && match(d,p))) continue;
        struct display_binding_ref token;
        if (!module_enter(d,&token)) continue;
        bool ok = owns(d,p,fb) && (!d->probe || d->probe(p));
        display_driver_leave(&token);
        if (ok) {
            if (found) *found = p;
            return d;
        }
    }
    return 0;
}
static int mode_provider(const struct display_driver *,const struct pci_func *,const struct display_mode_provider **);
/* KM10.7 rule 3: the record cache is file scope so display_driver_unbind
 * resets it; a reload into the same retired run is never taken for the old
 * driver. */
static const char *recorded;
static const struct display_driver *recorded_engine;
static bool recorded_once;
const struct display_driver *display_driver_bind(const struct fb_device *fb)
{
    ensure_table();
    const struct display_driver *next=display_driver_select(fb, drivers, table_count, &owner);
    if (next!=bound) memset(&cached_snapshot,0,sizeof(cached_snapshot));
    bound=next;
    /* One record per change: which driver sets modes, which one draws. */
    const struct display_mode_provider *provider=0;
    /* The selection above already probed: no second probe for the record. */
    const char *modes=mode_provider(bound,owner,&provider) ? 0 : provider ? bound->id : DISPLAY_DRIVER_GENERIC_ID;
    if (!recorded_once || modes!=recorded || bound!=recorded_engine) {
        recorded=modes; recorded_engine=bound; recorded_once=true;
        klog("[display] mode_driver=%s engine_driver=%s",modes ? modes : "refused",bound ? bound->id : "swdib");
    }
    return bound;
}
const struct display_driver *display_driver_bound(void) { return bound; }
const struct pci_func *display_driver_owner(void) { return owner; }
/* The mode provider of an already selected driver and function. */
static int mode_provider(const struct display_driver *d,const struct pci_func *p,const struct display_mode_provider **out)
{
    *out=0;
    struct display_binding_ref token;
    if (d && d->modes && d->mode_adapter && module_enter(d,&token)) {
        bool ok=d->mode_adapter(p);
        display_driver_leave(&token);
        if (ok) { *out=d->modes; return 0; }
    }
    for (unsigned i=0;i<pci_count();i++) {
        const struct pci_func *candidate=pci_get(i);
        if (!candidate) continue;
        for (unsigned n=0;n<table_count;n++) {
            d=drivers[n];
            if (!d->modes || !d->mode_adapter || !match(d,candidate) || !module_enter(d,&token)) continue;
            bool ok=d->mode_adapter(candidate);
            display_driver_leave(&token);
            if (ok) return -EIO;
        }
    }
    return 0;
}
int display_driver_mode_bind(const struct fb_device *fb,const struct display_mode_provider **out)
{
    if (!out) return -EINVAL;
    const struct pci_func *p=0;
    const struct display_driver *d=display_driver_select(fb,drivers,table_count,&p);
    return mode_provider(d,p,out);
}
const struct display_mode_provider *display_driver_modes(const struct fb_device *fb)
{
    const struct display_mode_provider *p=0;
    return display_driver_mode_bind(fb,&p) ? 0 : p;
}
/* fx-vesaddx: who sets the modes of this adapter. A family driver with an
 * admitted native mode provider does; every other adapter, with a family
 * driver that only accelerates 2D or with no driver at all, is handed to the
 * generic driver: the ported X.Org VESA DDX (drivers/video/vesa/ddx.c) behind
 * the firmware-video service. Unproved native ownership stays closed. */
const char *display_driver_mode_owner(const struct fb_device *fb)
{
    const struct display_mode_provider *p=0;
    if (display_driver_mode_bind(fb,&p)) return 0;
    if (!p) return DISPLAY_DRIVER_GENERIC_ID;
    const struct display_driver *d=display_driver_select(fb,drivers,table_count,0);
    return d ? d->id : 0;
}

void display_driver_software(const char *reason)
{
    copy_text(software_reason,sizeof(software_reason),reason ? reason : "pending");
    if (reason && console_splash_accel) console_splash_accel(false,false,reason);
}
static unsigned pixel_mismatches;
void display_pixel_mismatch(void)
{ __atomic_fetch_add(&pixel_mismatches,1,__ATOMIC_RELAXED); }
void display_driver_record(void)
{
    unsigned count=__atomic_exchange_n(&pixel_mismatches,0,__ATOMIC_RELAXED);
    if (count) klog("[accel] diagnostic driver=%s reason=pixel_mismatch count=%u admission=unchanged",
        bound ? bound->id : "display",count);
    struct display_binding_ref token;
    if (bound && bound->record && display_driver_enter(&token)) { bound->record(); display_driver_leave(&token); }
}
void display_driver_desktop_presented(uint32_t generation)
{
    struct display_binding_ref token;
    if (bound && bound->desktop_presented && display_driver_enter(&token)) {
        bound->desktop_presented(generation); display_driver_leave(&token);
    }
}
void display_driver_count(unsigned operation, bool native)
{
    if (operation < CIUKI_ENGINE_OPERATIONS) (native ? native_count : software_count)[operation]++;
}
void display_driver_command_count(unsigned opcode, bool native)
{
    if (opcode>=1 && opcode<=14) (native ? command_native_count : command_software_count)[opcode-1]++;
}
void display_driver_command_counters(struct ciuki_command_info *out)
{
    memcpy(out->native,command_native_count,sizeof(command_native_count));
    memcpy(out->software,command_software_count,sizeof(command_software_count));
}
/* The summary into `reason` (a copy: the driver's own string may live in the
 * module, KM10.7 rule 1). An unlocked caller (Device Manager, the self-test)
 * enters the binding; a stopping one reads as the static software reason. */
static void summary_copy(bool *ready, bool *used, char *reason, unsigned size)
{
    const char *r=software_reason;
    *ready = *used = false;
    if (display_accel_disabled(&r)) { copy_text(reason,size,r); return; }
    r=software_reason;
    struct display_binding_ref token;
    if (bound && bound->summary) {
        if (display_driver_enter(&token)) { (void)bound->summary(ready,used,&r); copy_text(reason,size,r); display_driver_leave(&token); }
        else { *ready=false; copy_text(reason,size,"module_unloading"); }
    } else copy_text(reason,size,r);
    if (!strncmp(reason,"pending",sizeof("pending"))) copy_text(reason,size,software_reason);
    /* DM8: a retained attempt is the registry's own status. The driver never
     * started this boot, so its reason cannot override it. */
    if (!strncmp(software_reason,DISPLAY_ATTEMPT_RETAINED,sizeof(DISPLAY_ATTEMPT_RETAINED))) {
        *ready=false; copy_text(reason,size,software_reason);
    }
    /* Driver setup and diagnostic draws do not establish presenter usage. */
    *used = false;
    for (unsigned i=0;i<CIUKI_ENGINE_OPERATIONS;i++) if (native_count[i]) *used=true;
    for (unsigned i=0;i<9;i++) if (command_native_count[i]) *used=true;
}
bool display_driver_summary(bool *ready, bool *used, const char **reason)
{
    summary_copy(ready,used,summary_reason,sizeof(summary_reason));
    *reason=summary_reason;
    return true;
}
bool display_driver_refresh(void)
{
    memset(&cached_snapshot,0,sizeof(cached_snapshot));
    if (bound && bound->snapshot) bound->snapshot(&cached_snapshot);
    return cached_snapshot.quarantined!=0;
}
void display_driver_info(struct ciuki_display_engine_info *out)
{
    memset(out,0,sizeof(*out));
    bool ready, used;
    char reason_text[32];
    const char *reason=reason_text;
    summary_copy(&ready,&used,reason_text,sizeof(reason_text));
    out->version = CIUKI_DISPLAY_ENGINE_VERSION; out->size = sizeof(*out);
    out->generation=fbdev_get()->generation;
    out->capabilities=fbdev_native_capabilities();
    /* An owner without native rectangles is not ready. One whose only native
     * capability is the cursor (bit 1: a DDX owner whose device presents the
     * CPU's drawing; fx-svga decision R3-3) has finished its start:
     * "cursor_only", not "pending" (the startup test has not run). */
    if (ready && !(out->capabilities&1u)) reason=(out->capabilities&2u) ? "cursor_only" : "pending";
    ready=ready && (out->capabilities&1u);
    out->ready = ready; out->native_used = used;
    out->kind = ready ? CIUKI_ENGINE_NATIVE : fbdev_get()->present ? CIUKI_ENGINE_SOFTWARE : CIUKI_ENGINE_NONE;
    out->software_operations = CIUKI_ENGINE_SOFTWARE_OPERATIONS;
    out->cpu_ready = fbdev_cpu_ready();
    /* id and name: a stub's come from the manifest, a built-in's from its
     * table; a loaded module's are read under its binding and copied. */
    struct display_binding_ref token;
    if (bound && display_driver_enter(&token)) {
        driver_text(out->driver_id,sizeof(out->driver_id),bound->id);
        driver_text(out->display_name,sizeof(out->display_name),bound->name);
        display_driver_leave(&token);
    } else {
        driver_text(out->driver_id,sizeof(out->driver_id),"swdib");
        driver_text(out->display_name,sizeof(out->display_name),"Software renderer");
    }
    driver_text(out->reason,sizeof(out->reason),reason ? reason : "unknown");
    if (owner) { out->pci_vendor = owner->vendor; out->pci_device = owner->device; }
    out->quarantined=cached_snapshot.quarantined;
    memcpy(out->native,native_count,sizeof(native_count));
    memcpy(out->software,software_count,sizeof(software_count));
}

/* ---- fx-kmod K1: the binding of the bound module (KM10.3, KM10.6 step 9,
 * KM10.7 rule 2) ---- */
static struct stub *bound_stub(void)
{
    struct stub *s=stub_of(bound);
    return s && s->real==bound ? s : 0;
}
bool display_driver_is_stub(const struct display_driver *d)
{
    struct stub *s=stub_of(d);
    return s && &s->driver==d;
}
int display_driver_stub_provider(const struct display_driver *d)
{
    struct stub *s=stub_of(d);
    return s && &s->driver==d ? s->provider : -1;
}
int display_driver_commit(const struct display_driver *stub, const struct display_driver *real,
    struct display_binding_ref binding)
{
    struct stub *s=stub_of(stub);
    if (!s || &s->driver!=stub || !real) return -EINVAL;
    s->real=real; s->binding=binding;
    for (unsigned i=0;i<table_count;i++) if (drivers[i]==&s->driver) drivers[i]=real;
    if (bound==&s->driver) { bound=real; memset(&cached_snapshot,0,sizeof(cached_snapshot)); }
    return 0;
}
void display_driver_stub_exclude(const struct display_driver *stub)
{
    struct stub *s=stub_of(stub);
    if (s && &s->driver==stub) s->excluded=true;
}
void display_driver_exclusions_clear(void)
{
    for (unsigned i=0;i<stub_count;i++) stubs[i].excluded=false;
}
bool display_driver_binding(struct display_binding_ref *out)
{
    struct stub *s=bound_stub();
    if (!s) return false;
    if (out) *out=s->binding;
    return true;
}
bool display_driver_enter(struct display_binding_ref *token)
{
    return module_enter(bound,token);
}
void display_driver_unbind(void)
{
    for (unsigned i=0;i<stub_count;i++) {
        struct stub *s=&stubs[i];
        if (!s->real) continue;
        for (unsigned n=0;n<table_count;n++) if (drivers[n]==s->real) drivers[n]=&s->driver;
        s->real=0; s->binding=(struct display_binding_ref){0,0};
    }
    bound=0; owner=0;
    recorded=0; recorded_engine=0; recorded_once=false;
    memset(&cached_snapshot,0,sizeof(cached_snapshot));
    copy_text(software_reason,sizeof(software_reason),"module_unloaded");
}
static bool in_range(const void *p, uint32_t lo, uint32_t hi)
{
    uint32_t a=(uint32_t)(uintptr_t)p;
    return p && a>=lo && a<hi;
}
unsigned display_driver_slot_references(uint32_t lo, uint32_t hi)
{
    unsigned n=0;
    n+=in_range(bound,lo,hi);
    n+=in_range(recorded,lo,hi)+in_range(recorded_engine,lo,hi);
    for (unsigned i=0;i<table_count;i++) n+=in_range(drivers[i],lo,hi);
    for (unsigned i=0;i<stub_count;i++) n+=in_range(stubs[i].real,lo,hi);
    return n;
}
const char *display_driver_bound_id(void)
{
    static char id[16];
    struct display_binding_ref token;
    if (!bound || !display_driver_enter(&token)) return "none";
    copy_text(id,sizeof(id),bound->id);
    display_driver_leave(&token);
    return id;
}
