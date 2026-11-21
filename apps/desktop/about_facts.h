/* SPDX-License-Identifier: MIT
 * About CiukiOS (fx-aboutui): the machine summary a user cares about, built from the kernel's real
 * inventory (call 76 device records, call 70 memory and uptime, /dev/media space of C:). Pure
 * functions over caller-owned storage: no kernel calls, no windows, no translated text, so the host
 * tests feed them the records a real machine reports. The page (about_ui.inc) adds the wording.
 *
 * Primary sources of the model (checked 2026-11-19; docs/validation/2026-11-19-aboutui-cpuid.md):
 *  - Microsoft, "Windows 98 Resource Kit", chapter 27 "Troubleshooting Tools", Table 27.1: Microsoft System
 *    Information (Msinfo32.exe) displays hardware resources, devices and drivers; the short summary here and
 *    that detailed report are two surfaces, as in Windows 98 (System Properties / MSInfo).
 *  - Intel, "Intel Processor Identification and the CPUID Instruction" (AP-485, 241618-031): table 3-3, table 5-1
 *    (Brand ID) and the brand string of section 5.2, which is shown as is (blanks and the (R)/(TM) marks tidied):
 *    https://kib.kiev.ua/x86docs/Intel/AppNote485/241618-031.pdf
 *  - AMD, "AMD Processor Recognition Application Note", publication 20734 rev 3.13, table 3:
 *    https://kib.kiev.ua/x86docs/AMD/AMD-CPUID-Spec/20734-r3.13.pdf
 *  - Cyrix, "Cyrix CPU Detection Guide" 1997 (preliminary 1.01), table 1 and application notes 112 and 118:
 *    https://bitsavers.mirrorservice.org/components/cyrix/appnotes/Cyrix_CPU_Detection_Guide_1997.pdf
 *    https://shot.org/mirrors/dos/dosdays.co.uk/media/cyrix/M2/118ap.pdf
 *  - IDT/Centaur WinChip 2 data sheet (Sept. 1998) https://gkernel.sourceforge.net/specs/via/WinChip.pdf.bz2 ;
 *    VIA C3 Nehemiah data sheet 1.13: https://www.elite.parts/datasheets/2r2mv8lo.pdf ;
 *    VIA Eden ESP data sheet 1.4: https://bitsavers.mirrorservice.org/components/viaTechnologies/Eden_v1.4_2002.pdf ;
 *    VIA Cyrix III data sheet (Nov. 2000): https://bitsavers.mirrorservice.org/components/cyrix/VIA_Cyrix_III_Processor_Data_Sheet_200011.pdf ;
 *    VIA C3 Samuel 2 data sheet (Oct. 2004): https://datasheets.chipdb.org/VIA/Samuel2/VIA%20C3%20Samuel%202%20Datasheet%20V1.12.pdf ;
 *    VIA C3 in EBGA data sheet (July 2003): https://datasheets.chipdb.org/VIA/EBGA/C3%20EBGA%20Datasheet.pdf ;
 *    Cyrix application note 120, Cyrix III CPU BIOS Writer's Guide: https://datasheets.chipdb.org/VIA/Joshua/cyr3_bios.pdf
 *  - Microsoft, ShellAboutW (a program's own About: its name and icon in the header):
 *    https://learn.microsoft.com/en-us/windows/win32/api/shellapi/nf-shellapi-shellaboutw
 *  - docs/design/device-manager.md: device classes, states and the READY/FIRMWARE/QUARANTINED rank. */
#ifndef DESK_ABOUT_FACTS_H
#define DESK_ABOUT_FACTS_H
#include <ciuki/abi.h>
#include "memory_figure.h"   /* fx-areafix2: one RAM figure everywhere */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

#define ABOUT_NAME 96
enum { ABOUT_DISK_UNKNOWN, ABOUT_DISK_KNOWN, ABOUT_DISK_COUNTING };
enum { ABOUT_UNIT_KB, ABOUT_UNIT_MB, ABOUT_UNIT_GB };
struct about_facts {
    int devices_read;                         /* the inventory was queried for this window */
    char cpu[ABOUT_NAME], adapter[ABOUT_NAME], sound[ABOUT_NAME], network[ABOUT_NAME];   /* "" = not detected */
    unsigned bpp;                                      /* colour depth of the display mode (32 when unknown) */
    unsigned cpu_family, cpu_model, cpu_stepping;     /* CPUID identity, for the support report */
    uint32_t cpu_signature; unsigned cpu_brand_index;  /* CPUID.1 EAX and EBX[7:0] */
    unsigned cache_l1d_kb, cache_l1i_kb, cache_l2_kb, cache_l3_kb; int cache_known;   /* cache sizes the CPU reported */
    unsigned build_number;                             /* the build as users read it (commit count; 0 = unknown) */
    uint64_t memory_total_k, memory_free_k; int memory_valid;
    uint64_t disk_total, disk_free; int disk_state;     /* C:, in bytes */
    uint32_t uptime_s; uint64_t uptime_ns;              /* kernel uptime and the desktop clock when it was read */
    /* fx-areafix2: the PCI identity of the display adapter's inventory record, so the display query
     * (which carries no subsystem) is named by its subsystem row when the ids match. */
    unsigned display_vendor, display_device, display_sub_vendor, display_sub_device;
};

/* Length of a registration mark at p: "(R)", "(C)" or "(TM)" in any case; 0 when there is none. */
static inline size_t about_mark(const char *p)
{
    if (p[0] != '(' || !p[1] || !p[2]) return 0;
    if (p[2] == ')' && (p[1] == 'R' || p[1] == 'r' || p[1] == 'C' || p[1] == 'c')) return 3;
    if (p[3] == ')' && (p[1] == 'T' || p[1] == 't') && (p[2] == 'M' || p[2] == 'm')) return 4;
    return 0;
}
/* Blanks collapsed and trimmed; the (R), (TM) and (C) marks and the words "CPU" and "Processor" that
 * CPUID brand strings carry as noise removed; "1133MHz" becomes "1133 MHz". */
static inline void about_tidy_name(char *out, size_t cap, const char *in)
{
    char word[ABOUT_NAME * 2]; size_t o = 0;
    if (!cap) return;
    out[0] = 0;
    for (const char *s = in ? in : ""; *s;) {
        while (*s == ' ' || *s == '\t' || (*s && (unsigned char)*s < 32)) s++;
        size_t n = 0;
        while (*s && *s != ' ' && *s != '\t' && (unsigned char)*s >= 32 && n + 2 < sizeof(word)) {
            size_t mark = about_mark(s);
            if (mark) { s += mark; continue; }
            word[n++] = *s++;
        }
        word[n] = 0;
        if (!n || !strcasecmp(word, "CPU") || !strcasecmp(word, "Processor")) continue;
        /* "1133MHz" and "2.40GHz": a blank before the unit. */
        size_t k = 0;
        while ((word[k] >= '0' && word[k] <= '9') || (k && word[k] == '.')) k++;
        if (k && (!strcasecmp(word + k, "MHz") || !strcasecmp(word + k, "GHz"))) {
            memmove(word + k + 1, word + k, n - k + 1); word[k] = ' ';
        }
        if (o && o + 1 < cap) out[o++] = ' ';
        for (size_t j = 0; word[j] && o + 1 < cap; j++) out[o++] = word[j];
        out[o] = 0;
    }
}
static inline const char *about_cpu_vendor(const char *vendor)
{
    static const struct { const char *id, *name; } known[] = {
        {"GenuineIntel", "Intel"}, {"AuthenticAMD", "AMD"}, {"CyrixInstead", "Cyrix"}, {"CentaurHauls", "VIA"},
        {"GenuineTMx86", "Transmeta"}, {"Geode by NSC", "National Semiconductor"}, {"UMC UMC UMC ", "UMC"}, {"NexGenDriven", "NexGen"}, /* l10n-ignore: vendor and product names are identities */
    };
    for (unsigned k = 0; k < sizeof(known) / sizeof(known[0]); k++) if (!strncmp(vendor, known[k].id, 12)) return known[k].name;
    return vendor;
}
/* Intel brand ID (CPUID.1 EBX[7:0], Intel AP-485 revision 031 table 5-1; the brand ID exists from the Pentium III
 * model 8 on). `signature` is CPUID.1 EAX; the table's two signature conditions are applied. NULL: unsupported or
 * reserved. */
static inline const char *about_intel_brand(unsigned id, uint32_t signature)
{
    switch (id) {
    case 0x01: return "Intel Celeron"; /* l10n-ignore: vendor and product names are identities */
    case 0x02: return "Intel Pentium III"; /* l10n-ignore: vendor and product names are identities */
    case 0x03: return signature == 0x6B1u ? "Intel Celeron" : "Intel Pentium III Xeon"; /* l10n-ignore: vendor and product names are identities */
    case 0x04: return "Intel Pentium III"; /* l10n-ignore: vendor and product names are identities */
    case 0x06: return "Mobile Intel Pentium III Processor-M"; /* l10n-ignore: vendor and product names are identities */
    case 0x07: case 0x0F: case 0x13: case 0x17: return "Mobile Intel Celeron"; /* l10n-ignore: vendor and product names are identities */
    case 0x08: return signature >= 0xF13u ? "Intel Genuine processor" : "Intel Pentium 4"; /* l10n-ignore: vendor and product names are identities */
    case 0x09: return "Intel Pentium 4"; /* l10n-ignore: vendor and product names are identities */
    case 0x0A: case 0x14: return "Intel Celeron"; /* l10n-ignore: vendor and product names are identities */
    case 0x0B: return signature < 0xF13u ? "Intel Xeon MP" : "Intel Xeon"; /* l10n-ignore: vendor and product names are identities */
    case 0x0C: return "Intel Xeon MP"; /* l10n-ignore: vendor and product names are identities */
    case 0x0E: return signature < 0xF13u ? "Intel Xeon" : "Mobile Intel Pentium 4-M"; /* l10n-ignore: vendor and product names are identities */
    case 0x11: case 0x15: return "Mobile Genuine Intel processor"; /* l10n-ignore: vendor and product names are identities */
    case 0x12: return "Intel Celeron M"; /* l10n-ignore: vendor and product names are identities */
    case 0x16: return "Intel Pentium M"; /* l10n-ignore: vendor and product names are identities */
    default: return NULL;
    }
}
/* CPUs older than the CPUID brand string (Pentium III, K6, Athlon) report family, model, the brand ID and cache
 * descriptors only. The names are the vendors' documented identifications, checked 2026-11-19:
 *  - Intel AP-485 revision 031 (241618-031), table 3-3 "Intel486 and Subsequent Processor Signatures" with its
 *    notes 5-7 (models that share a signature are told apart by the L2 size or the brand ID), and table 5-1:
 *    https://kib.kiev.ua/x86docs/Intel/AppNote485/241618-031.pdf
 *  - AMD publication 20734 revision 3.13, table 3 "Processor Signatures for AMD Athlon, AMD Duron, and AMD
 *    Legacy Processors": https://kib.kiev.ua/x86docs/AMD/AMD-CPUID-Spec/20734-r3.13.pdf
 * A model the table does not list is not named (the caller falls back to "Family N Model M"); a signature shared by
 * several brands that nothing in the record can separate is named as the brands it can be. */
struct about_cpu_id { char vendor[16]; unsigned family, model, brand_index, l2_kb; uint32_t signature; int cache; };
static inline const char *about_cpu_marketing(const struct about_cpu_id *info)
{
    const unsigned family = info->family, model = info->model;
    const int cache = info->cache;
    if (!strncmp(info->vendor, "GenuineIntel", 12)) {
        if (family == 4) return "Intel 486"; /* l10n-ignore: vendor and product names are identities */
        if (family == 5) return model == 4 ? "Intel Pentium MMX" : model >= 1 && model <= 3 ? "Intel Pentium" : NULL; /* l10n-ignore: vendor and product names are identities */
        if (family == 6 && model >= 8 && info->brand_index) {   /* Brand ID: Pentium III model 8 and later */
            const char *brand = about_intel_brand(info->brand_index, info->signature);
            if (brand) return brand;
        }
        if (family == 6) switch (model) {
            case 1: return "Intel Pentium Pro"; /* l10n-ignore: vendor and product names are identities */
            case 3: return "Intel Pentium II"; /* l10n-ignore: vendor and product names are identities */
            case 5:   /* Pentium II, Pentium II Xeon and Celeron share the signature: no L2 is a Celeron, 1-2 MB a Xeon (note 5) */
                if (!cache) return "Intel Pentium II or Celeron"; /* l10n-ignore: vendor and product names are identities */
                return !info->l2_kb ? "Intel Celeron" : info->l2_kb >= 1024 ? "Intel Pentium II Xeon" : "Intel Pentium II"; /* l10n-ignore: vendor and product names are identities */
            case 6: return "Intel Celeron"; /* l10n-ignore: vendor and product names are identities */
            case 7:   /* Pentium III and Pentium III Xeon: 1 or 2 MB of L2 is the Xeon (note 6) */
                return cache && info->l2_kb >= 1024 ? "Intel Pentium III Xeon" : "Intel Pentium III"; /* l10n-ignore: vendor and product names are identities */
            case 8: return "Intel Pentium III or Celeron"; /* l10n-ignore: vendor and product names are identities */
            case 9: case 13: return "Intel Pentium M or Celeron M"; /* l10n-ignore: vendor and product names are identities */
            case 10: return "Intel Pentium III Xeon"; /* l10n-ignore: vendor and product names are identities */
            case 11: return "Intel Pentium III"; /* l10n-ignore: vendor and product names are identities */
            default: return NULL;
        }
        if (family == 15) return "Intel Pentium 4"; /* l10n-ignore: vendor and product names are identities */
    } else if (!strncmp(info->vendor, "AuthenticAMD", 12)) {
        if (family == 4) return (model & 1) ? "AMD Am486 or Am5x86" : NULL; /* l10n-ignore: vendor and product names are identities */
        if (family == 5) return model <= 3 ? "AMD K5" : model <= 7 && model >= 6 ? "AMD K6" : model == 8 ? "AMD K6-2" : model == 9 ? "AMD K6-III" : NULL; /* l10n-ignore: vendor and product names are identities */
        if (family == 6) switch (model) {
            case 1: case 2: case 4: return "AMD Athlon"; /* l10n-ignore: vendor and product names are identities */
            case 3: case 7: return "AMD Duron"; /* l10n-ignore: vendor and product names are identities */
            case 6: return "AMD Athlon or Duron"; /* l10n-ignore: vendor and product names are identities */
            case 8: case 10: return "AMD Athlon XP or Sempron"; /* l10n-ignore: vendor and product names are identities */
            default: return NULL;
        }
    } else if (!strncmp(info->vendor, "CyrixInstead", 12)) {
        /* Cyrix CPU Detection Guide 1997 table 1 and application note 118 (the MII returns the 6x86MX's 06h family and
         * model 0; they are told apart by DIR0/DIR1, which the kernel does not read). 5x86 and the Cx486 have no CPUID. */
        if (family == 4) return model == 4 ? "Cyrix MediaGX" : NULL; /* l10n-ignore: vendor and product names are identities */
        if (family == 5) return model == 2 ? "Cyrix 6x86 or 6x86L" : model == 4 ? "Cyrix GXm" : NULL; /* l10n-ignore: vendor and product names are identities */
        if (family == 6 && model == 0) return "Cyrix 6x86MX or MII"; /* l10n-ignore: vendor and product names are identities */
        /* Cyrix application note 120 (Cyrix III CPU BIOS Writer's Guide, rev. 1.1, 1999) table 1 and 3: the Cyrix III has
         * CyrixInstead, family 6, model 5. */
        if (family == 6 && model == 5) return "Cyrix III"; /* l10n-ignore: vendor and product names are identities */
    } else if (!strncmp(info->vendor, "CentaurHauls", 12)) {
        /* IDT WinChip 2 data sheet (September 1998) section 3.3.5: C6 is family 5 model 4, WinChip 2 is 5/8. WinChip 3 is
         * 5/9 in Linux arch/x86/kernel/cpu/centaur.c (no IDT data sheet of it could be read). The VIA data sheets' section
         * 3.3.5 "EDX value after reset": Cyrix III (Nov. 2000) 6/6; C3 Samuel 2 (Oct. 2004) 6/7; C3 in EBGA (July 2003)
         * Samuel 2 6/7 from stepping 0, Ezra 6/7 from stepping 8, Ezra-T 6/8; C3 Nehemiah (rev. 1.13) 6/9. The Eden ESP
         * data sheets give the same values for the same cores, so a C3 and an Eden of one core cannot be told apart here. */
        if (family == 5) return model == 4 ? "IDT WinChip C6" : model == 8 ? "IDT WinChip 2" : model == 9 ? "IDT WinChip 3" : NULL; /* l10n-ignore: vendor and product names are identities */
        if (family == 6) switch (model) {
            case 6: return "VIA Cyrix III"; /* l10n-ignore: vendor and product names are identities */
            case 7: return (info->signature & 15u) >= 8 ? "VIA C3 or Eden (Ezra)" : "VIA C3 or Eden (Samuel 2)"; /* l10n-ignore: vendor and product names are identities */
            case 8: return "VIA C3 or Eden (Ezra-T)"; /* l10n-ignore: vendor and product names are identities */
            case 9: return "VIA C3 or Eden (Nehemiah)"; /* l10n-ignore: vendor and product names are identities */
            default: return NULL;
        }
    }
    return NULL;
}
/* The processor as a user reads it: the brand string; else the documented name of its brand ID, family and
 * model; else "Intel x86 Family 6 Model 14" (Windows 98's System Properties wording); else the kernel's machine
 * name. */
static inline void about_cpu_text(char *out, size_t cap, const struct ciuki_devices_info *info, const char *machine)
{
    out[0] = 0;
    if (info) {
        char brand[sizeof(info->cpu_brand) + 1], vendor[sizeof(info->cpu_vendor) + 1];
        struct about_cpu_id id;   /* the vendor string is a bounded copy: the record may not terminate it */
        memcpy(brand, info->cpu_brand, sizeof(info->cpu_brand)); brand[sizeof(info->cpu_brand)] = 0;
        memcpy(vendor, info->cpu_vendor, sizeof(info->cpu_vendor)); vendor[sizeof(info->cpu_vendor)] = 0;
        about_tidy_name(out, cap, brand);
        if (!out[0] && vendor[0]) {
            memset(&id, 0, sizeof(id));
            memcpy(id.vendor, vendor, sizeof(id.vendor) - 1);
            id.family = info->cpu_family; id.model = info->cpu_model; id.signature = info->cpu_signature;
            id.brand_index = info->cpu_brand_index; id.cache = info->cpu_cache_source != CIUKI_CPU_CACHE_NONE; id.l2_kb = info->cpu_cache_l2_kb;
            const char *known = about_cpu_marketing(&id);
            char name[ABOUT_NAME];
            about_tidy_name(name, sizeof(name), about_cpu_vendor(vendor));
            if (known) snprintf(out, cap, "%s", known);
            else snprintf(out, cap, "%s x86 Family %u Model %u", name, info->cpu_family, info->cpu_model); /* l10n-ignore: the support report is English by design */
        }
    }
    if (!out[0]) snprintf(out, cap, "%s", machine && machine[0] ? machine : "x86");
}
/* One table entry by its exact key (quotes included). The closing quote of the key means a device key
 * "vvvv:dddd" never matches inside a subsystem key "vvvv:dddd:ssss:SSSS". 0 on success. */
static inline int about_hwid_entry(const char *db, const char *key, char *out, size_t cap)
{
    const char *p = strstr(db, key);
    if (!p) return -1;
    p += strlen(key);
    while (*p == ' ' || *p == ':') p++;
    if (*p++ != '"') return -1;
    size_t i = 0;
    while (p[i] && p[i] != '"' && i + 1 < cap) { out[i] = p[i]; i++; }
    if (p[i] != '"' || !i) return -1;
    out[i] = 0;
    char tidy[ABOUT_NAME];
    about_tidy_name(tidy, sizeof(tidy), out);
    snprintf(out, cap, "%s", tidy);
    return 0;
}
/* Name of a PCI device in the hardware-id table (assets/hwids/pci-ids.json, the table Control Panel and
 * the hardware report use), as Windows names a device by its most specific matching hardware ID
 * (fx-areafix2): the subsystem key `"vvvv:dddd:ssss:SSSS"` (vendor, device, subvendor, subdevice) when
 * both subsystem ids match one, else the device key `"vvvv:dddd"`; lower-case hex. 0 on success. */
static inline int about_hwid_name_subsys(const char *db, unsigned vendor, unsigned device, unsigned sub_vendor,
                                         unsigned sub_device, char *out, size_t cap)
{
    if (!db || !cap || !vendor) return -1;
    char key[32];
    if (sub_vendor || sub_device) {
        snprintf(key, sizeof(key), "\"%04x:%04x:%04x:%04x\"", vendor & 0xffffu, device & 0xffffu,
                 sub_vendor & 0xffffu, sub_device & 0xffffu);
        if (!about_hwid_entry(db, key, out, cap)) return 0;
    }
    snprintf(key, sizeof(key), "\"%04x:%04x\"", vendor & 0xffffu, device & 0xffffu);
    return about_hwid_entry(db, key, out, cap);
}
static inline int about_hwid_name(const char *db, unsigned vendor, unsigned device, char *out, size_t cap)
{ return about_hwid_name_subsys(db, vendor, device, 0, 0, out, cap); }
/* The device of one class a user would call "the" adapter: ready first, then the firmware's own
 * settings, then a stopped one; absent entries and nameless placeholders are skipped. A PCI device the
 * id table knows is shown by that name ("Intel PRO/100 Ethernet"), else by the kernel's class name. */
static inline void about_device_text(char *out, size_t cap, const struct ciuki_devices_info *info, unsigned class_id, const char *db)
{
    const struct ciuki_device_record *best = NULL; int best_rank = 4;
    unsigned count = info ? (info->count > CIUKI_DEVICES_MAX ? CIUKI_DEVICES_MAX : info->count) : 0;
    for (unsigned i = 0; i < count; i++) {
        const struct ciuki_device_record *r = &info->devices[i];
        int rank = r->state == CIUKI_DEVICE_READY ? 0 : r->state >= CIUKI_DEVICE_FIRMWARE_FIRST ? 1 : r->state == CIUKI_DEVICE_QUARANTINED ? 2 : 4;
        if (r->class_id != class_id || rank >= 4 || !r->name[0] || rank >= best_rank) continue;
        best = r; best_rank = rank;
    }
    out[0] = 0;
    if (!best) return;
    if (best->bus_type == CIUKI_BUS_PCI &&
        !about_hwid_name_subsys(db, best->vendor, best->device, best->sub_vendor, best->sub_device, out, cap)) return;
    char raw[sizeof(best->name) + 1]; memcpy(raw, best->name, sizeof(best->name)); raw[sizeof(best->name)] = 0;
    about_tidy_name(out, cap, raw);
}
/* Fills what the device inventory knows; the memory, disk and uptime fields are the caller's. */
static inline void about_facts_devices(struct about_facts *f, const struct ciuki_devices_info *info, const char *machine, const char *db)
{
    about_cpu_text(f->cpu, sizeof(f->cpu), info, machine);
    if (info) {
        f->cpu_family = info->cpu_family; f->cpu_model = info->cpu_model; f->cpu_stepping = info->cpu_stepping;
        f->cpu_signature = info->cpu_signature; f->cpu_brand_index = info->cpu_brand_index;
        f->cache_known = info->cpu_cache_source != CIUKI_CPU_CACHE_NONE;
        f->cache_l1d_kb = info->cpu_cache_l1d_kb; f->cache_l1i_kb = info->cpu_cache_l1i_kb;
        f->cache_l2_kb = info->cpu_cache_l2_kb; f->cache_l3_kb = info->cpu_cache_l3_kb;
        f->build_number = info->build_number;
    }
    about_device_text(f->adapter, sizeof(f->adapter), info, CIUKI_DEVICE_DISPLAY, db);
    f->display_vendor = f->display_device = f->display_sub_vendor = f->display_sub_device = 0;
    unsigned count = info ? (info->count > CIUKI_DEVICES_MAX ? CIUKI_DEVICES_MAX : info->count) : 0;
    for (unsigned i = 0; i < count; i++) {
        const struct ciuki_device_record *r = &info->devices[i];
        if (r->class_id != CIUKI_DEVICE_DISPLAY || r->bus_type != CIUKI_BUS_PCI || !r->vendor) continue;
        f->display_vendor = r->vendor; f->display_device = r->device;
        f->display_sub_vendor = r->sub_vendor; f->display_sub_device = r->sub_device;
        break;
    }
    about_device_text(f->sound, sizeof(f->sound), info, CIUKI_DEVICE_SOUND, db);
    about_device_text(f->network, sizeof(f->network), info, CIUKI_DEVICE_NETWORK, db);
    f->devices_read = 1;
}
/* The display adapter as Control Panel names it: the id table by the adapter's PCI id, else the VBE
 * product string; the device record's name stays when the display query failed. */
static inline void about_facts_display(struct about_facts *f, const struct ciuki_display_info *v, const char *db)
{
    f->bpp = 32;
    if (!v) return;
    if (v->bpp) f->bpp = v->bpp;
    char name[ABOUT_NAME];
    int same = v->pci_vendor && v->pci_vendor == f->display_vendor && v->pci_device == f->display_device;
    if (!about_hwid_name_subsys(db, v->pci_vendor, v->pci_device, same ? f->display_sub_vendor : 0, same ? f->display_sub_device : 0,
                                name, sizeof(name))) snprintf(f->adapter, sizeof(f->adapter), "%s", name);
    else if (v->product[0]) {
        char raw[sizeof(v->product) + 1]; memcpy(raw, v->product, sizeof(v->product)); raw[sizeof(v->product)] = 0;
        about_tidy_name(f->adapter, sizeof(f->adapter), raw);
    }
}
/* Windows units: KB below 1 MB, whole MB below 1 GB, GB with one decimal. Rounds to the nearest. */
static inline void about_size_parts(uint64_t bytes, unsigned *whole, unsigned *tenth, int *unit)
{
    const uint64_t kb = 1024, mb = kb * 1024, gb = mb * 1024;
    *tenth = 0;
    if (bytes + kb / 2 < mb) { *unit = ABOUT_UNIT_KB; *whole = (unsigned)((bytes + kb / 2) / kb); }
    else if (bytes + mb / 2 < gb) { *unit = ABOUT_UNIT_MB; *whole = (unsigned)((bytes + mb / 2) / mb); }
    else { uint64_t x = (bytes * 10 + gb / 2) / gb; *unit = ABOUT_UNIT_GB; *whole = (unsigned)(x / 10); *tenth = (unsigned)(x % 10); }
}
/* The shown uptime in seconds: the kernel's value plus the desktop clock that ran since it was read. */
static inline uint32_t about_uptime(const struct about_facts *f, uint64_t now_ns)
{
    uint64_t extra = now_ns > f->uptime_ns ? (now_ns - f->uptime_ns) / 1000000000ull : 0;
    return (uint32_t)(f->uptime_s + (extra > 0xffffffffull - f->uptime_s ? 0 : extra));
}
static inline void about_size_english(char *out, size_t cap, uint64_t bytes)
{
    unsigned whole, tenth; int unit; about_size_parts(bytes, &whole, &tenth, &unit);
    if (unit == ABOUT_UNIT_GB) snprintf(out, cap, "%u.%u GB", whole, tenth);
    else snprintf(out, cap, "%u %s", whole, unit == ABOUT_UNIT_MB ? "MB" : "KB");
}
static inline void about_uptime_text(char *out, size_t cap, uint32_t s)
{
    if (s >= 86400u) snprintf(out, cap, "%u:%02u:%02u:%02u", s / 86400u, s / 3600u % 24u, s / 60u % 60u, s % 60u);
    else snprintf(out, cap, "%u:%02u:%02u", s / 3600u, s / 60u % 60u, s % 60u);
}
/* About for a program (fx-aboutui, Windows 98 ShellAbout): the one About window shows the program's own name and
 * icon in its header. A program asks with DESK_LAUNCH "about" and the argument "<name>[\n<text>]": the name (1 to 63
 * bytes) and up to two lines of its own text, already in the user's language. The desktop adds the requester's
 * icon (its own window icon, else its program icon). An empty argument is CiukiOS's own About. */
#define ABOUT_APP_NAME 64
#define ABOUT_APP_TEXT 100
#define ABOUT_APP_ARGUMENT 160
struct about_app {
    int active;                              /* 0: CiukiOS's own About */
    char name[ABOUT_APP_NAME], text[ABOUT_APP_TEXT], icon[64];   /* icon: the Tango name of the program's icon */
    int has_pixels; uint32_t pixels[32 * 32];                    /* the window's own 32 x 32 icon (straight ARGB), when it has one */
};
/* The hIcon of a Win32 ShellAbout call (DESK_V3_WINDOW_ICON with size 32|DESK_V3_ICON_ABOUT), kept until the same window's
 * About request arrives or any other About request drops it. */
struct about_icon_pending { uint32_t window_id; int valid; uint32_t pixels[32 * 32]; };
/* 0 when `argument` is a well-formed request; -1 otherwise (too long, control bytes other than the line break, a
 * name that is empty or does not fit). Fills name and text (truncated at a character boundary). */
static inline int about_utf8_ok(const char *s, size_t n)
{
    for (size_t i = 0; i < n;) {
        unsigned char c = (unsigned char)s[i++];
        unsigned extra = c < 0x80 ? 0 : c >= 0xc2 && c <= 0xdf ? 1 : c >= 0xe0 && c <= 0xef ? 2 : c >= 0xf0 && c <= 0xf4 ? 3 : 4;
        if (extra == 4) return 0;
        if (extra > n - i) return 0;
        while (extra--) if (((unsigned char)s[i++] & 0xc0) != 0x80) return 0;
    }
    return 1;
}
static inline int about_app_parse(struct about_app *a, const char *argument)
{
    size_t length = argument ? strlen(argument) : 0;
    if (!length || length > ABOUT_APP_ARGUMENT) return -1;
    for (size_t i = 0; i < length; i++) {
        unsigned char ch = (unsigned char)argument[i];
        if ((ch < 32 && ch != '\n') || ch == 127) return -1;
    }
    if (!about_utf8_ok(argument, length)) return -1;
    const char *eol = strchr(argument, '\n');
    size_t name_length = eol ? (size_t)(eol - argument) : length;
    while (name_length && argument[name_length - 1] == ' ') name_length--;
    while (name_length && *argument == ' ') { argument++; name_length--; }
    if (!name_length || name_length >= ABOUT_APP_NAME) return -1;
    memset(a->name, 0, sizeof(a->name)); memset(a->text, 0, sizeof(a->text));
    memcpy(a->name, argument, name_length);
    const char *text = eol;
    if (text) {
        text++;
        size_t n = strlen(text);
        if (n >= sizeof(a->text)) { n = sizeof(a->text) - 1; while (n && ((unsigned char)text[n] & 0xC0) == 0x80) n--; }
        memcpy(a->text, text, n);
        while (n && (a->text[n - 1] == '\n' || a->text[n - 1] == ' ')) a->text[--n] = 0;
    }
    a->active = 1;
    return 0;
}
/* The L1/L2/L3 sizes the processor reported ("L1 16 KB data + 16 KB instruction, L2 512 KB"); "" when it reported none. */
static inline void about_cache_text(char *out, size_t cap, const struct about_facts *f)
{
    size_t n = 0;
    out[0] = 0;
    if (!cap || !f->cache_known) return;
    if (f->cache_l1d_kb || f->cache_l1i_kb) n += (size_t)snprintf(out + n, cap - n, "L1 %u KB data + %u KB instruction", f->cache_l1d_kb, f->cache_l1i_kb); /* l10n-ignore: the support report is English by design */
    if (f->cache_l2_kb && n < cap) n += (size_t)snprintf(out + n, cap - n, "%sL2 %u KB", n ? ", " : "", f->cache_l2_kb); /* l10n-ignore: the support report is English by design */
    if (f->cache_l3_kb && n < cap) n += (size_t)snprintf(out + n, cap - n, "%sL3 %u KB", n ? ", " : "", f->cache_l3_kb); /* l10n-ignore: the support report is English by design */
}
/* The text Copy puts on the clipboard for a support request: English whatever the UI language, one
 * "Name: value" line each; the build identifier (hash) is included here and hidden from the page itself.
 * `program` is the program whose About was asked for (NULL: CiukiOS itself). */
static inline size_t about_report(char *out, size_t cap, const struct about_facts *f, const char *product, const char *build,
                                  unsigned width, unsigned height, uint64_t now_ns, const char *program)
{
    char a[32], b[32], c[32], d[32];
    const char *none = "not detected"; /* l10n-ignore: the support report is English by design */
    about_size_english(a, sizeof(a), desk_ram_figure_kb(f->memory_total_k) * 1024); about_size_english(b, sizeof(b), f->memory_free_k * 1024);
    about_size_english(c, sizeof(c), f->disk_free); about_size_english(d, sizeof(d), f->disk_total);
    char memory[80], disk[96], up[32], head[256], cache[96], number[40];
    if (f->memory_valid) snprintf(memory, sizeof(memory), "%s, %s free", a, b); else snprintf(memory, sizeof(memory), "unknown");
    if (f->disk_state == ABOUT_DISK_KNOWN) snprintf(disk, sizeof(disk), "%s free of %s", c, d); /* l10n-ignore: the support report is English by design */
    else if (f->disk_state == ABOUT_DISK_COUNTING) snprintf(disk, sizeof(disk), "%s, free space being counted", d); /* l10n-ignore: the support report is English by design */
    else snprintf(disk, sizeof(disk), "unknown");
    about_uptime_text(up, sizeof(up), about_uptime(f, now_ns));
    char cpu[ABOUT_NAME + 128];
    if (f->cpu_family && f->cpu_signature) snprintf(cpu, sizeof(cpu), "%s (family %u, model %u, stepping %u, signature %08X, brand %u)", f->cpu, f->cpu_family, f->cpu_model, f->cpu_stepping, (unsigned)f->cpu_signature, f->cpu_brand_index); /* l10n-ignore: the support report is English by design */
    else if (f->cpu_family) snprintf(cpu, sizeof(cpu), "%s (family %u, model %u, stepping %u)", f->cpu, f->cpu_family, f->cpu_model, f->cpu_stepping); /* l10n-ignore: the support report is English by design */
    else snprintf(cpu, sizeof(cpu), "%s", f->cpu);
    about_cache_text(cache, sizeof(cache), f);
    if (program && program[0]) snprintf(head, sizeof(head), "%s\non %s", program, product); /* l10n-ignore: the support report is English by design */
    else snprintf(head, sizeof(head), "%s", product);
    if (f->build_number) snprintf(number, sizeof(number), "Build number: %u\n", f->build_number); else number[0] = 0; /* l10n-ignore: the support report is English by design */
    int n = snprintf(out, cap,
                     "%s\n%sBuild: %s\nProcessor: %s\n%s%s%sMemory: %s\nDisplay adapter: %s\nScreen mode: %u x %u, %u-bit colour\n" /* l10n-ignore: the support report is English by design */
                     "Sound: %s\nNetwork: %s\nDisk C: %s\nUp time: %s\n", /* l10n-ignore: the support report is English by design */
                     head, number, build && build[0] ? build : "unknown", cpu, cache[0] ? "Cache: " : "", cache, cache[0] ? "\n" : "", memory, /* l10n-ignore: the support report is English by design */
                     f->adapter[0] ? f->adapter : none, width, height, f->bpp ? f->bpp : 32u,
                     f->sound[0] ? f->sound : none, f->network[0] ? f->network : none, disk, up);
    return n < 0 || (size_t)n >= cap ? 0 : (size_t)n;
}
#endif
