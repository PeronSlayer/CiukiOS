/* SPDX-License-Identifier: MIT */
#include "report.h"
#include "l10n.h"
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

const char hr_summary[] =
    N_("CPU and memory map; SMBIOS and BIOS; PCI and USB; ACPI/PnP;\n"
    "display and modes; audio, network and storage; power (AC, batteries);\n"
    "build identity;\n"
    "privacy-filtered boot log, recent disk records and pending kernel records.");
const char hr_privacy[] =
    N_("No user files, addresses, host names, serial numbers or volume labels.\n"
    "Log payloads are redacted. Review the exact text below. Only Collect logs\n"
    "sends the scrubbed ZIP, from its open window with the send box checked.");
struct text { char *p; size_t n, cap; int error; };
static void add(struct text *t, const char *fmt, ...)
{
    if (t->error) return;
    va_list ap; va_start(ap, fmt);
    int n = vsnprintf(t->p + t->n, t->cap - t->n, fmt, ap);
    va_end(ap);
    if (n < 0 || (size_t)n >= t->cap - t->n) { t->error = -ENOSPC; return; }
    t->n += (size_t)n;
}
static void value(struct text *t, const char *key, const char *s, size_t cap)
{
    char safe[256]; size_t i;
    if (cap > sizeof(safe)) cap = sizeof(safe);
    for (i = 0; i + 1 < cap && s[i]; i++) {
        unsigned c = (unsigned char)s[i]; safe[i] = c >= 32 && c < 127 ? (char)c : '?';
    }
    safe[i] = 0; add(t, "%s%s\n", key, safe[0] ? safe : _("unavailable"));
}
static void resources(struct text *t, const struct ciuki_device_resource *r, unsigned n)
{
    if (n > CIUKI_DEVICE_RESOURCES) { add(t,_("  Invalid resource count\n")); return; }
    static const char *const kind[] = {"I/O", "IRQ", "DMA", N_("memory")};
    for (unsigned i=0; i<n; i++)
        add(t,"  %s base=0x%llx end-exclusive=0x%llx flags=0x%x%s\n",
            r[i].type<4 ? _(kind[r[i].type]) : _("unknown"), (unsigned long long)r[i].start,
            (unsigned long long)r[i].end, r[i].flags,
            r[i].flags & CIUKI_RESOURCE_UNKNOWN_SIZE ? _(" (extent unknown)") : "");
}
static void binding(struct text *t,const struct ciuki_device_record *r)
{
    /* The live FAT quarantine reason can embed the triggering USER filename. */
    if (r->class_id==CIUKI_DEVICE_DISK && !strncmp(r->driver,"fat",3))
        add(t,_("Binding: volume quarantined/read-only; file details excluded\n"));
    else value(t,_("Binding: "),r->reason,sizeof(r->reason));
}
/* Arbitrary log messages may contain paths, addresses and host names. Only
 * fixed known tags and numeric counters with fixed known keys cross this boundary.
 * Never keep a bare value or unknown key, even from an otherwise trusted tag. */
static void log_text(struct text *t, const char *log, size_t size, int error)
{
    static const char *const tags[]={"[cpu]","[pmm]","[vmm]","[smbios]","[pci]","[usb]",
        "[ata]","[ac97]","[audio]","[acpi]","[pnp]","[bootlog]","[kernel]","[accel]"};
    static const char *const keys[]={"count","bytes","pages","free","usable","reserved",
        "error","status","dropped","generation","irq","width","height","bpp","ms"};
    if (!log) { add(t,_("Unavailable (error %d)\n"),error); return; }
    unsigned hidden=0;
    for (size_t at=0; at<size;) {
        size_t end=at; while (end<size && log[end]!='\n') end++;
        size_t start=at; int found=-1;
        /* Serial/disk record framing can precede the bracketed event tag. */
        for (size_t k=at;k<end && k-at<96 && found<0;k++) if (log[k]=='[')
            for (unsigned j=0;j<sizeof(tags)/sizeof(*tags);j++) {
                size_t n=strlen(tags[j]);
                if (end-k>=n && !memcmp(log+k,tags[j],n)) { found=(int)j; start=k+n; break; }
            }
        if (found<0) hidden++;
        else {
            add(t,"%s",tags[found]);
            while (start<end) {
                while (start<end && log[start]==' ') start++;
                size_t next=start; while (next<end && log[next]!=' ') next++;
                for (unsigned j=0;j<sizeof(keys)/sizeof(*keys);j++) {
                    size_t n=strlen(keys[j]);
                    if (next-start<=n+1 || memcmp(log+start,keys[j],n) || log[start+n]!='=') continue;
                    size_t v=start+n+1, k=v;
                    if (log[k]=='-') k++;
                    for (;k<next && log[k]>='0' && log[k]<='9';k++) {}
                    if (k==next && k>v && next-v<=10) add(t," %s=%.*s",keys[j],(int)(next-v),log+v);
                }
                start=next;
            }
            add(t," [other payload redacted]\n");
        }
        at=end<size ? end+1 : end;
    }
    if (hidden) add(t,_("%u other log records redacted\n"),hidden);
}
/* /System/BUILD.TXT (scripts/build_identity.py): "key=value" lines. Every
 * quoted value is validated against its exact shape first, so nothing
 * arbitrary or invented reaches the report; any violation quotes nothing. */
static int hex_only(const char *s, size_t n)
{
    for (size_t i=0;i<n;i++) if (!((s[i]>='0' && s[i]<='9') || (s[i]>='a' && s[i]<='f'))) return 0;
    return 1;
}
static int digits(const char *s, unsigned from, unsigned to)
{
    for (unsigned i=from;i<to;i++) if (s[i]<'0' || s[i]>'9') return 0;
    return 1;
}
static int date_ok(const char *s, size_t n)
{
    /* YYYY-MM-DDTHH:MM:SSZ */
    if (n!=20 || !digits(s,0,4) || s[4]!='-' || !digits(s,5,7) || s[7]!='-' || !digits(s,8,10) || s[10]!='T' ||
        !digits(s,11,13) || s[13]!=':' || !digits(s,14,16) || s[16]!=':' || !digits(s,17,19) || s[19]!='Z') return 0;
    unsigned month=(unsigned)((s[5]-'0')*10+(s[6]-'0')), day=(unsigned)((s[8]-'0')*10+(s[9]-'0'));
    unsigned hour=(unsigned)((s[11]-'0')*10+(s[12]-'0')), minute=(unsigned)((s[14]-'0')*10+(s[15]-'0')), second=(unsigned)((s[17]-'0')*10+(s[18]-'0'));
    return month>=1 && month<=12 && day>=1 && day<=31 && hour<=23 && minute<=59 && second<=60;
}
enum { BK_SCHEMA, BK_COMMIT, BK_DIRTY, BK_KERNEL, BK_MANIFEST, BK_DATE, BK_COUNT };
static const char *const build_keys[BK_COUNT]={"schema","source_commit","source_dirty","kernel_elf_sha256","build_manifest_id","build_date"};
void hr_build_parse(const struct hr_source *s, struct hr_build *b)
{
    *b=(struct hr_build){0};
    if (s->build_error==-ENOENT) { b->status=HR_BUILD_MISSING; return; }
    if (s->build_error==-EFBIG) { b->status=HR_BUILD_OVERSIZED; return; }
    if (s->build_error) { b->status=HR_BUILD_UNREADABLE; b->error=s->build_error; return; }
    if (!s->build_txt) { b->status=HR_BUILD_UNAVAILABLE; return; }
    if (s->build_length>HR_BUILD_MAX) { b->status=HR_BUILD_OVERSIZED; return; }
    char val[BK_COUNT][96]; unsigned seen=0, why=0;
    for (size_t at=0; at<s->build_length && !why;) {
        size_t end=at; while (end<s->build_length && s->build_txt[end]!='\n') end++;
        size_t stop=end; if (stop>at && s->build_txt[stop-1]=='\r') stop--;
        const char *line=s->build_txt+at; size_t n=stop-at; at=end+1;
        if (!n) continue;
        for (size_t i=0;i<n;i++) if ((unsigned char)line[i]<32 || (unsigned char)line[i]>126) { why=HR_BUILD_WHY_CHARACTER; break; }
        if (why) break;
        const char *eq=memchr(line,'=',n);
        if (!eq || eq==line) { why=HR_BUILD_WHY_LINE; break; }
        size_t kn=(size_t)(eq-line), vn=n-kn-1;
        for (unsigned k=0;k<BK_COUNT;k++) {
            if (strlen(build_keys[k])!=kn || memcmp(build_keys[k],line,kn)) continue;
            if (seen&(1u<<k)) { why=HR_BUILD_WHY_DUPLICATE; b->key=build_keys[k]; }
            else if (vn>=sizeof(val[k])) { why=HR_BUILD_WHY_LONG; b->key=build_keys[k]; }
            else { memcpy(val[k],eq+1,vn); val[k][vn]=0; seen|=1u<<k; }
            break;
        }
    }
    if (!why) for (unsigned k=0;k<BK_COUNT;k++) {
        if (k==BK_DIRTY || (seen&(1u<<k))) continue;
        why=HR_BUILD_WHY_MISSING; b->key=build_keys[k]; break;
    }
    if (!why && strcmp(val[BK_SCHEMA],"1")) why=HR_BUILD_WHY_SCHEMA;
    if (!why && strcmp(val[BK_COMMIT],"unknown") && !(strlen(val[BK_COMMIT])==40 && hex_only(val[BK_COMMIT],40))) why=HR_BUILD_WHY_COMMIT;
    if (!why && (seen&(1u<<BK_DIRTY)) && strcmp(val[BK_DIRTY],"0") && strcmp(val[BK_DIRTY],"1") && strcmp(val[BK_DIRTY],"unknown")) why=HR_BUILD_WHY_DIRTY;
    if (!why && !(strlen(val[BK_KERNEL])==64 && hex_only(val[BK_KERNEL],64))) why=HR_BUILD_WHY_KERNEL;
    if (!why && !(strlen(val[BK_MANIFEST])==64 && hex_only(val[BK_MANIFEST],64))) why=HR_BUILD_WHY_MANIFEST;
    if (!why && !date_ok(val[BK_DATE],strlen(val[BK_DATE]))) why=HR_BUILD_WHY_DATE;
    if (why) { b->status=HR_BUILD_MALFORMED; b->why=why; return; }
    b->status=HR_BUILD_OK; b->has_dirty=!!(seen&(1u<<BK_DIRTY));
    memcpy(b->commit,val[BK_COMMIT],sizeof(b->commit));
    if (b->has_dirty) memcpy(b->dirty,val[BK_DIRTY],sizeof(b->dirty));
    memcpy(b->kernel,val[BK_KERNEL],sizeof(b->kernel));
    memcpy(b->manifest,val[BK_MANIFEST],sizeof(b->manifest));
    memcpy(b->date,val[BK_DATE],sizeof(b->date));
}
static void build_identity(struct text *t, const struct hr_source *s)
{
    static const char path[]="/System/BUILD.TXT";
    struct hr_build b; hr_build_parse(s,&b);
    if (b.status==HR_BUILD_MISSING) { add(t,_("Build file: %s not present on this system\n"),path); return; }
    if (b.status==HR_BUILD_OVERSIZED) { add(t,_("Build file: %s oversized (more than %u bytes); not quoted\n"),path,HR_BUILD_MAX); return; }
    if (b.status==HR_BUILD_UNREADABLE) { add(t,_("Build file: %s unreadable (error %d); not quoted\n"),path,b.error); return; }
    if (b.status==HR_BUILD_UNAVAILABLE) { add(t,_("Build file: %s unavailable (not read)\n"),path); return; }
    if (b.status==HR_BUILD_MALFORMED) {
        char why[64]; const char *bad=why; why[0]=0;
        switch (b.why) {
        case HR_BUILD_WHY_CHARACTER: bad=_("invalid character"); break;
        case HR_BUILD_WHY_LINE: bad=_("line without key=value"); break;
        case HR_BUILD_WHY_DUPLICATE: snprintf(why,sizeof(why),_("duplicate key %s"),b.key); break;
        case HR_BUILD_WHY_LONG: snprintf(why,sizeof(why),_("value too long for %s"),b.key); break;
        case HR_BUILD_WHY_MISSING: snprintf(why,sizeof(why),_("missing key %s"),b.key); break;
        case HR_BUILD_WHY_SCHEMA: bad=_("unsupported schema"); break;
        case HR_BUILD_WHY_COMMIT: bad=_("invalid source_commit"); break;
        case HR_BUILD_WHY_DIRTY: bad=_("invalid source_dirty"); break;
        case HR_BUILD_WHY_KERNEL: bad=_("invalid kernel_elf_sha256"); break;
        case HR_BUILD_WHY_MANIFEST: bad=_("invalid build_manifest_id"); break;
        default: bad=_("invalid build_date"); break;
        }
        add(t,_("Build file: %s present but malformed (%s); not quoted\n"),path,bad); return;
    }
    add(t,_("Build file: %s (read-only, %u bytes)\n"),path,(unsigned)s->build_length);
    add(t,_("Source commit: %s%s\n"),b.commit,strcmp(b.commit,"unknown") ? "" : _(" (source tree without git)"));
    if (b.has_dirty)
        add(t,_("Source tree: %s\n"),!strcmp(b.dirty,"0") ? _("clean") : !strcmp(b.dirty,"1") ? _("modified") : _("unknown"));
    add(t,_("Kernel ELF SHA-256: %s\nBuild manifest id: %s\nBuild date (UTC): %s\n"),b.kernel,b.manifest,b.date);
}
int hr_filter_log(const char *log,size_t size,char *out,size_t cap,size_t *length)
{
    if (!log || !out || !cap || !length) return -EINVAL;
    *length=0; out[0]=0; struct text t={out,0,cap,0};
    log_text(&t,log,size,0);
    if (t.error) { out[0]=0; return t.error; }
    *length=t.n; return 0;
}
int hr_format(const struct hr_source *s, char *out, size_t cap, size_t *length)
{
    if (!s || !out || !cap || !length) return -EINVAL;
    *length=0; out[0]=0; struct text t={out,0,cap,0};
    const struct ciuki_devices_info *d=s->devices;
    if (d && (d->version!=CIUKI_DEVICES_VERSION || d->size!=sizeof(*d) || d->count>64 || d->driver_count>16)) return -EINVAL;
    add(&t,_("CiukiOS Hardware Report\nCIUKIREP.TXT\n\nSections: %s\n\nPrivacy: %s\n\n[CPU]\n"),_(hr_summary),_(hr_privacy));
    if (d) {
        value(&t,_("Vendor: "),d->cpu_vendor,sizeof(d->cpu_vendor));
        value(&t,_("Brand: "),d->cpu_brand,sizeof(d->cpu_brand));
        add(&t,"Family %u model %u stepping %u\n",d->cpu_family,d->cpu_model,d->cpu_stepping); /* l10n-ignore: register-level record, keys stay English */
        /* fx-aboutui: the CPUID identity (signature, Brand ID, cache sizes) and the build number, as call 76 version 3 reports them. */
        add(&t,"CPUID.01 EAX=0x%08x brand=%u extended-max=0x%08x\n",(unsigned)d->cpu_signature,d->cpu_brand_index,(unsigned)d->cpu_extended_max); /* l10n-ignore: register-level record, keys stay English */
        if (d->cpu_cache_source) add(&t,"Cache source=%u L1D=%u KB L1I=%u KB L2=%u KB L3=%u KB\n",d->cpu_cache_source,d->cpu_cache_l1d_kb,d->cpu_cache_l1i_kb,d->cpu_cache_l2_kb,d->cpu_cache_l3_kb); /* l10n-ignore: register-level record, keys stay English */
        add(&t,"Build number %u\n",d->build_number); /* l10n-ignore: register-level record, keys stay English */
    } else add(&t,_("Device inventory unavailable\n"));
    const struct ciuki_hardware_info *h=s->hardware;
    if (h && (h->version!=CIUKI_HARDWARE_VERSION || h->size!=sizeof(*h) || h->log_pending_bytes>sizeof(h->log_pending))) return -EINVAL;
    if (h) add(&t,"CPUID.01 ECX=0x%08x EDX=0x%08x\n",h->cpuid_ecx,h->cpuid_edx); /* l10n-ignore: register-level record, keys stay English */
    else add(&t,_("CPUID feature flags unavailable\n"));
    add(&t,"\n[Memory map]\n");
    if (h) {
        static const char *const names[]={N_("unknown"),N_("usable"),N_("reserved"),N_("ACPI reclaimable"),N_("ACPI NVS"),N_("bad")};
        add(&t,_("Source %u ranges %u (boot map; not current free memory)\n"),h->memmap_source,h->memmap_count);
        for (unsigned i=0;i<6;i++) add(&t,"%s bytes=%llu\n",_(names[i]),(unsigned long long)h->memory_bytes[i]);
    } else add(&t,_("Unavailable\n"));
    add(&t,"\n[SMBIOS]\n");
    if (h && h->smbios_valid) {
        value(&t,_("Vendor: "),h->vendor,sizeof(h->vendor)); value(&t,_("Product: "),h->product,sizeof(h->product));
        value(&t,_("BIOS vendor: "),h->bios_vendor,sizeof(h->bios_vendor));
        value(&t,_("BIOS version: "),h->bios_version,sizeof(h->bios_version));
        value(&t,_("BIOS date: "),h->bios_date,sizeof(h->bios_date));
    } else add(&t,_("Unavailable or invalid firmware table\n"));
    for (unsigned bus=CIUKI_BUS_PCI;bus<=CIUKI_BUS_USB;bus+=2) {
        add(&t,"\n[%s devices]\n",bus==CIUKI_BUS_PCI ? "PCI" : "USB");
        if (!d) { add(&t,_("Unavailable\n")); continue; }
        add(&t,"Inventory generation %u flags=0x%x%s\n",d->generation,d->flags, /* l10n-ignore: register-level record, keys stay English */
            d->flags & CIUKI_DEVICES_TRUNCATED ? " (truncated)" : "");
        unsigned count=0;
        for (unsigned i=0;i<d->count;i++) {
            const struct ciuki_device_record *r=&d->devices[i]; if (r->bus_type!=bus) continue;
            count++; add(&t,"id=%u %02x:%02x.%u %04x:%04x class=%02x:%02x:%02x state=%u flags=0x%x\n",
                r->id,r->bus,r->slot,r->function,r->vendor,r->device,r->pci_class,r->subclass,r->prog_if,r->state,r->flags);
            char name[128]={0};
            if (s->device_name && !s->device_name(s->ctx,bus,r->vendor,r->device,r->sub_vendor,r->sub_device,name,sizeof(name))) value(&t,_("Name: "),name,sizeof(name));
            else value(&t,_("Name: "),r->name,sizeof(r->name));
            value(&t,_("Driver: "),r->driver,sizeof(r->driver)); binding(&t,r);
            resources(&t,r->resources,r->resource_count);
            if (bus==CIUKI_BUS_PCI && r->pci_class==1 && r->subclass==1)
                add(&t,_("ATA chipset: primary=%s secondary=%s bus-master-capable=%u (capability, not active DMA)\n"),
                    r->prog_if&1 ? _("native") : _("compatibility"),r->prog_if&4 ? _("native") : _("compatibility"),!!(r->prog_if&128));
        }
        if (!count) add(&t,_("No devices reported\n"));
    }
    add(&t,"\n[ACPI/PnP inventory]\n");
    if (!s->firmware) add(&t,_("Unavailable\n"));
    else {
        uint32_t cursor=0,generation=0; unsigned pages=0;
        do {
            struct ciuki_firmware_page p={.version=CIUKI_FIRMWARE_VERSION,.size=sizeof(p),.cursor=cursor,.generation=generation};
            int e=s->firmware(s->ctx,&p);
            if (e) { add(&t,_("Unavailable/incomplete (error %d)\n"),e); break; }
            if (p.version!=CIUKI_FIRMWARE_VERSION || p.size!=sizeof(p) || p.count>4 || p.cursor!=cursor ||
                (generation && p.generation!=generation) || (p.next && p.next<=cursor)) { add(&t,_("Invalid/stale firmware page\n")); break; }
            generation=p.generation;
            add(&t,"Page cursor=%u total=%u generation=%u flags=0x%x status=%u SCI=%u\n",cursor,p.total,generation,p.flags,p.status,p.sci_enabled); /* l10n-ignore: register-level record, keys stay English */
            for (unsigned i=0;i<p.count;i++) {
                const struct ciuki_firmware_record *r=&p.records[i];
                add(&t,"Device %u parent=%u origin=%u state=%u capabilities=0x%x flags=0x%x owner=%u lease=%u\n", /* l10n-ignore: register-level record, keys stay English */
                    r->id,r->parent,r->origin,r->state,r->capabilities,r->flags,r->logical_owner,r->vm_lease);
                value(&t,_("Path: "),r->path,sizeof(r->path)); value(&t,"HID: ",r->hid,sizeof(r->hid));
                if (r->cid_count>4 || r->resource_count>8) { add(&t,_("Invalid firmware record\n")); continue; }
                for (unsigned j=0;j<r->cid_count;j++) value(&t,"CID: ",r->cid[j],sizeof(r->cid[j]));
                value(&t,_("Binding: "),r->reason,sizeof(r->reason));
                for (unsigned j=0;j<r->resource_count;j++) {
                    struct ciuki_device_resource copy={r->resources[j].type,r->resources[j].flags,r->resources[j].start,r->resources[j].end};
                    resources(&t,&copy,1);
                }
            }
            cursor=p.next;
        } while (cursor && ++pages<256 && !t.error);
        if (cursor) add(&t,_("Firmware inventory incomplete (page limit or query failure)\n"));
    }
    add(&t,"\n[Power]\n");
    const struct ciuki_power_status *w=s->power;
    if (!w || w->version!=CIUKI_POWER_VERSION || w->size!=sizeof(*w) || w->battery_count>CIUKI_POWER_BATTERIES ||
        w->zone_count>CIUKI_POWER_ZONES) add(&t,_("Unavailable\n"));
    else {
        static const char *const owners[]={N_("firmware"),N_("os"),N_("quarantined"),N_("pending")};
        add(&t,"Provider=%s ownership=%s error=%u ac=%d lid=%d batteries=%u zones=%u\n",
            w->provider==CIUKI_POWER_PROVIDER_ACPI ? "acpi" : w->provider==CIUKI_POWER_PROVIDER_APM ? "apm" : _("none"),
            w->ownership<4 ? _(owners[w->ownership]) : _("unknown"),w->error,(int)w->ac_online,(int)w->lid_open,w->battery_count,w->zone_count);
        for (unsigned i=0;i<w->battery_count;i++) {
            const struct ciuki_power_battery *b=&w->batteries[i];
            add(&t,"Battery %u present=%d unit=%d state=%d full=%d remaining=%d seconds=%d design=%d\n",b->id,(int)b->present, /* l10n-ignore: register-level record, keys stay English */
                (int)b->unit,(int)b->state,(int)b->full,(int)b->remaining,(int)b->seconds,(int)b->design);
        }
    }
    add(&t,"\n[Display]\n");
    const struct ciuki_display_info *v=s->display;
    if (v && v->mode_count<=CIUKI_DISPLAY_MAX_MODES) {
        value(&t,_("Adapter: "),v->product,sizeof(v->product)); value(&t,_("Vendor: "),v->vendor,sizeof(v->vendor));
        add(&t,"PCI %04x:%04x VBE=%x VRAM=%u current=%ux%ux%u\n",v->pci_vendor,v->pci_device,v->vbe_version,v->vram_bytes,v->width,v->height,v->bpp); /* l10n-ignore: register-level record, keys stay English */
        for (unsigned i=0;i<v->mode_count;i++) add(&t,"Mode %04x %ux%ux%u pitch=%u linear=%u current=%u\n", /* l10n-ignore: register-level record, keys stay English */
            v->modes[i].id,v->modes[i].width,v->modes[i].height,v->modes[i].bpp,v->modes[i].pitch,v->modes[i].linear,v->modes[i].current);
    } else add(&t,_("Modes unavailable\n"));
    if (s->engine) {
        add(&t,"2D engine driver=%u capabilities=0x%x quarantined=%u generation=%u\n", /* l10n-ignore: register-level record, keys stay English */
            s->engine->driver,s->engine->capabilities,s->engine->quarantined,s->engine->generation);
        add(&t,_("Engine: %s; operations=%llu fallbacks=%llu (active presenter path in display binding)\n"),
            s->engine->driver==CIUKI_ACCEL_DRIVER_NONE || s->engine->quarantined || !s->engine->capabilities ? "software" :
            _("hardware engine available"),
            (unsigned long long)s->engine->operations,(unsigned long long)s->engine->fallbacks);
    }
    else add(&t,_("2D engine query unavailable; see bindings\n"));
    add(&t,"\n[Audio, network and storage bindings]\n");
    if (d) for (unsigned i=0;i<d->count;i++) {
        const struct ciuki_device_record *r=&d->devices[i];
        if (r->class_id!=CIUKI_DEVICE_SOUND && r->class_id!=CIUKI_DEVICE_NETWORK && r->class_id!=CIUKI_DEVICE_DISK &&
            r->class_id!=CIUKI_DEVICE_CDROM && r->class_id!=CIUKI_DEVICE_DISPLAY && strncmp(r->driver,"ata",3)) continue;
        add(&t,"Class %u state=%u\n",r->class_id,r->state); /* l10n-ignore: register-level record, keys stay English */
        value(&t,_("Device: "),r->name,sizeof(r->name)); value(&t,_("Driver: "),r->driver,sizeof(r->driver));
        binding(&t,r); resources(&t,r->resources,r->resource_count);
    }
    if (s->network) {
        value(&t,_("Network interface driver/type: "),s->network->driver,sizeof(s->network->driver));
        add(&t,"Network present=%u link=%u state=%u\n",s->network->present,s->network->link,s->network->state); /* l10n-ignore: register-level record, keys stay English */
    } else add(&t,_("Network link state unavailable\n"));
    add(&t,"\n[Build identity]\n");
    if (h) value(&t,_("Kernel build: "),h->build_id,sizeof(h->build_id));
    build_identity(&t,s);
    add(&t,_("Image SHA-256: not stored in the image (an image cannot contain its own hash); quote it from the release page\n"));
    add(&t,"\n[Boot log - privacy filtered, first 64 KB maximum]\n"); log_text(&t,s->boot_log,s->boot_length>HR_LOG_MAX ? HR_LOG_MAX : s->boot_length,s->boot_error);
    add(&t,"\n[Latest kernel records - privacy filtered disk ring, 64 KB maximum]\n"); log_text(&t,s->latest_log,s->latest_length>HR_LOG_MAX ? HR_LOG_MAX : s->latest_length,s->latest_error);
    add(&t,"\n[Pending kernel records - privacy filtered RAM snapshot, 4 KB maximum]\n");
    if (h) {
        add(&t,"Disk sink active=%u write-position=%u dropped-records=%u\n",h->log_active,h->log_position,h->log_dropped); /* l10n-ignore: register-level record, keys stay English */
        log_text(&t,h->log_pending,h->log_pending_bytes,0);
        if (!h->log_pending_bytes) add(&t,_("No pending records\n"));
    } else add(&t,_("Unavailable\n"));
    if (t.error) { out[0]=0; return t.error; }
    *length=t.n; return 0;
}
static int save_file(const struct hr_io *io, const char *root, const void *text, size_t n, int logs)
{
    if (!io || !io->open || !io->write || !io->sync || !io->close || !io->rename || !io->remove || !io->present ||
        !root || !root[0] || !text || !n || n>(logs ? HR_FULL_LOG_MAX+1024u : HR_TEXT_MAX)) return -EINVAL;
    char temporary[128],final[128];
    int a=snprintf(temporary,sizeof(temporary),"%s/%s.TMP",root,logs ? "CIUKILOG" : "CIUKIREP");
    int b=snprintf(final,sizeof(final),"%s/%s",root,logs ? "CIUKILOG.GZ" : "CIUKIREP.TXT");
    if (a<0 || b<0 || a>=(int)sizeof(temporary) || b>=(int)sizeof(final)) return -ENAMETOOLONG;
    int e=io->present(io->ctx); if (e) return e;
    int fd=io->open(io->ctx,temporary); if (fd<0) return fd;
    size_t at=0;
    while (at<n) {
        ssize_t wrote=io->write(io->ctx,fd,(const char *)text+at,n-at);
        if (wrote==-EINTR) continue;
        if (wrote<=0 || (size_t)wrote>n-at) { e=wrote<0 ? (int)wrote : -EIO; break; }
        at+=(size_t)wrote;
    }
    if (!e) e=io->sync(io->ctx,fd);
    int close_error=io->close(io->ctx,fd); if (!e) e=close_error;
    if (!e) e=io->present(io->ctx);
    if (!e) e=io->rename(io->ctx,temporary,final);
    if (e) (void)io->remove(io->ctx,temporary);
    return e;
}
int hr_save(const struct hr_io *io,const char *root,const char *text,size_t n)
{ return save_file(io,root,text,n,0); }
int hr_save_logs(const struct hr_io *io,const char *root,const void *data,size_t n)
{ return save_file(io,root,data,n,1); }
unsigned hr_default_drive(uint32_t writable, uint32_t usb, int rescue)
{
    for (unsigned i=0;i<26;i++) if (writable & usb & (1u<<i)) return i;
    if (rescue) return 26;
    for (unsigned i=0;i<2;i++) if (writable & (1u<<i)) return i;
    for (unsigned i=2;i<26;i++) if (writable & (1u<<i)) return i;
    return 26;
}
