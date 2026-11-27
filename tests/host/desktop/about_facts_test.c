/* fx-aboutui: the About summary model (apps/desktop/about_facts.h) on the record shapes the kernel returns and
 * on the repository's own hardware-id table. usage: about_facts_test <assets/hwids/pci-ids.json>. No QEMU.
 * SPDX-License-Identifier: MIT */
#include "../../../apps/desktop/about_facts.h"
#include <assert.h>
#include <stdlib.h>
#include <string.h>

static char *slurp(const char *path)
{
    FILE *f = fopen(path, "rb"); assert(f && !fseek(f, 0, SEEK_END));
    long n = ftell(f); assert(n > 0 && !fseek(f, 0, SEEK_SET));
    char *s = malloc((size_t)n + 1); assert(s && fread(s, 1, (size_t)n, f) == (size_t)n && !fclose(f)); s[n] = 0;
    return s;
}
static void tidy(void)
{
    char out[96];
    about_tidy_name(out, sizeof(out), "Intel(R) Pentium(R) III CPU 1133MHz"); assert(!strcmp(out, "Intel Pentium III 1133 MHz"));
    about_tidy_name(out, sizeof(out), "  AMD Athlon(tm) XP 2200+   "); assert(!strcmp(out, "AMD Athlon XP 2200+"));
    about_tidy_name(out, sizeof(out), "Mobile Intel(R) Pentium(R) 4 CPU - M 1.80GHz"); assert(!strcmp(out, "Mobile Intel Pentium 4 - M 1.80 GHz"));
    about_tidy_name(out, sizeof(out), "Intel(R) Celeron(R) Processor 2.00GHz"); assert(!strcmp(out, "Intel Celeron 2.00 GHz"));
    about_tidy_name(out, sizeof(out), "(R)(TM)"); assert(!out[0]);
    about_tidy_name(out, sizeof(out), "VIA C3 Ezra (C) 800MHz"); assert(!strcmp(out, "VIA C3 Ezra 800 MHz"));
    about_tidy_name(out, sizeof(out), "tab\tseparated\x01name"); assert(!strcmp(out, "tab separated name"));
    about_tidy_name(out, sizeof(out), NULL); assert(!out[0]);
    char tiny[8]; about_tidy_name(tiny, sizeof(tiny), "Intel(R) Pentium(R) III"); assert(strlen(tiny) < sizeof(tiny) && !strncmp(tiny, "Intel P", 7));
    about_tidy_name(tiny, 0, "x");
}
static void cpu(struct ciuki_devices_info *info, const char *vendor, unsigned family, unsigned model, uint32_t signature, unsigned brand,
                int cache, unsigned l2)
{
    memset(info, 0, sizeof(*info));
    strcpy(info->cpu_vendor, vendor); info->cpu_family = family; info->cpu_model = model; info->cpu_stepping = signature & 15;
    info->cpu_signature = signature; info->cpu_brand_index = brand;
    info->cpu_cache_source = cache ? CIUKI_CPU_CACHE_LEAF2 : CIUKI_CPU_CACHE_NONE; info->cpu_cache_l2_kb = l2;
}
static void name_is(const struct ciuki_devices_info *info, const char *want)
{
    char out[96];
    about_cpu_text(out, sizeof(out), info, "i686");
    if (strcmp(out, want)) { fprintf(stderr, "processor: got \"%s\", want \"%s\"\n", out, want); assert(0); }
}
static void processor(void)
{
    static struct ciuki_devices_info info;
    char out[96];
    /* Intel AP-485 rev 031 table 5-1 (Brand ID) with its two signature rules: the ThinkPad T23's Pentium III-M. */
    cpu(&info, "GenuineIntel", 6, 11, 0x6B1, 6, 1, 512); name_is(&info, "Mobile Intel Pentium III Processor-M");
    cpu(&info, "GenuineIntel", 6, 11, 0x6B1, 7, 1, 256); name_is(&info, "Mobile Intel Celeron");
    cpu(&info, "GenuineIntel", 6, 11, 0x6B1, 3, 1, 256); name_is(&info, "Intel Celeron");                 /* brand 3 with signature 6B1: Celeron */
    cpu(&info, "GenuineIntel", 6, 11, 0x6B4, 3, 1, 256); name_is(&info, "Intel Pentium III Xeon");        /* brand 3 otherwise: Xeon */
    cpu(&info, "GenuineIntel", 6, 11, 0x6B1, 2, 1, 256); name_is(&info, "Intel Pentium III");
    cpu(&info, "GenuineIntel", 6, 8, 0x683, 1, 1, 128); name_is(&info, "Intel Celeron");                  /* model 8: the brand ID decides */
    cpu(&info, "GenuineIntel", 6, 8, 0x683, 2, 1, 256); name_is(&info, "Intel Pentium III");
    cpu(&info, "GenuineIntel", 6, 8, 0x683, 0, 1, 256); name_is(&info, "Intel Pentium III or Celeron");   /* no brand ID: both stay possible */
    cpu(&info, "GenuineIntel", 6, 11, 0x6B1, 0, 0, 0); name_is(&info, "Intel Pentium III");               /* table 3-3: "Pentium III processor, model B" */
    cpu(&info, "GenuineIntel", 6, 11, 0x6B1, 0xE3, 1, 0); name_is(&info, "Intel Pentium III");            /* a reserved brand ID falls back to the table */
    assert(!about_intel_brand(0x05, 0) && !about_intel_brand(0xFF, 0) && !about_intel_brand(0, 0));
    assert(!strcmp(about_intel_brand(0x08, 0xF12), "Intel Pentium 4") && !strcmp(about_intel_brand(0x08, 0xF13), "Intel Genuine processor"));
    assert(!strcmp(about_intel_brand(0x0B, 0xF0A), "Intel Xeon MP") && !strcmp(about_intel_brand(0x0B, 0xF13), "Intel Xeon"));
    assert(!strcmp(about_intel_brand(0x0E, 0xF12), "Intel Xeon") && !strcmp(about_intel_brand(0x0E, 0xF13), "Mobile Intel Pentium 4-M"));
    assert(!strcmp(about_intel_brand(0x16, 0x695), "Intel Pentium M") && !strcmp(about_intel_brand(0x12, 0x6D8), "Intel Celeron M"));
    /* Table 3-3 models that share a signature are told apart by the L2 size (notes 5 and 6). */
    cpu(&info, "GenuineIntel", 6, 5, 0x652, 0, 1, 0); name_is(&info, "Intel Celeron");
    cpu(&info, "GenuineIntel", 6, 5, 0x652, 0, 1, 512); name_is(&info, "Intel Pentium II");
    cpu(&info, "GenuineIntel", 6, 5, 0x652, 0, 1, 1024); name_is(&info, "Intel Pentium II Xeon");
    cpu(&info, "GenuineIntel", 6, 5, 0x652, 0, 0, 0); name_is(&info, "Intel Pentium II or Celeron");      /* no cache information */
    cpu(&info, "GenuineIntel", 6, 7, 0x673, 0, 1, 512); name_is(&info, "Intel Pentium III");
    cpu(&info, "GenuineIntel", 6, 7, 0x673, 0, 1, 2048); name_is(&info, "Intel Pentium III Xeon");
    cpu(&info, "GenuineIntel", 6, 7, 0x673, 0, 0, 0); name_is(&info, "Intel Pentium III");
    cpu(&info, "GenuineIntel", 6, 6, 0x665, 0, 1, 128); name_is(&info, "Intel Celeron");                  /* "Celeron processor, model 6" */
    cpu(&info, "GenuineIntel", 6, 10, 0x6A0, 0, 1, 1024); name_is(&info, "Intel Pentium III Xeon");
    cpu(&info, "GenuineIntel", 6, 3, 0x634, 0, 0, 0); name_is(&info, "Intel Pentium II");
    cpu(&info, "GenuineIntel", 6, 1, 0x617, 0, 0, 0); name_is(&info, "Intel Pentium Pro");
    cpu(&info, "GenuineIntel", 6, 9, 0x695, 0, 0, 0); name_is(&info, "Intel Pentium M or Celeron M");
    cpu(&info, "GenuineIntel", 6, 13, 0x6D8, 0, 0, 0); name_is(&info, "Intel Pentium M or Celeron M");
    cpu(&info, "GenuineIntel", 6, 14, 0x6E8, 0, 0, 0); name_is(&info, "Intel x86 Family 6 Model 14");     /* not in the 1998-2004 table: honest generic */
    cpu(&info, "GenuineIntel", 5, 2, 0x52C, 0, 0, 0); name_is(&info, "Intel Pentium");
    cpu(&info, "GenuineIntel", 5, 4, 0x543, 0, 0, 0); name_is(&info, "Intel Pentium MMX");
    cpu(&info, "GenuineIntel", 5, 8, 0x582, 0, 0, 0); name_is(&info, "Intel x86 Family 5 Model 8");        /* not in table 3-3 */
    cpu(&info, "GenuineIntel", 4, 3, 0x435, 0, 0, 0); name_is(&info, "Intel 486");
    cpu(&info, "GenuineIntel", 15, 2, 0xF29, 0, 0, 0); name_is(&info, "Intel Pentium 4");
    /* AMD publication 20734 rev 3.13 table 3. */
    cpu(&info, "AuthenticAMD", 5, 0, 0x500, 0, 0, 0); name_is(&info, "AMD K5");
    cpu(&info, "AuthenticAMD", 5, 6, 0x562, 0, 0, 0); name_is(&info, "AMD K6");
    cpu(&info, "AuthenticAMD", 5, 7, 0x570, 0, 0, 0); name_is(&info, "AMD K6");
    cpu(&info, "AuthenticAMD", 5, 8, 0x588, 0, 0, 0); name_is(&info, "AMD K6-2");
    cpu(&info, "AuthenticAMD", 5, 9, 0x591, 0, 0, 0); name_is(&info, "AMD K6-III");
    cpu(&info, "AuthenticAMD", 5, 13, 0x5D0, 0, 0, 0); name_is(&info, "AMD x86 Family 5 Model 13");        /* K6-2+/III+: not in table 3 */
    cpu(&info, "AuthenticAMD", 6, 1, 0x611, 0, 0, 0); name_is(&info, "AMD Athlon");
    cpu(&info, "AuthenticAMD", 6, 4, 0x644, 0, 0, 0); name_is(&info, "AMD Athlon");
    cpu(&info, "AuthenticAMD", 6, 3, 0x632, 0, 0, 0); name_is(&info, "AMD Duron");
    cpu(&info, "AuthenticAMD", 6, 7, 0x670, 0, 0, 0); name_is(&info, "AMD Duron");
    cpu(&info, "AuthenticAMD", 6, 6, 0x662, 0, 0, 0); name_is(&info, "AMD Athlon or Duron");
    cpu(&info, "AuthenticAMD", 6, 8, 0x681, 0, 0, 0); name_is(&info, "AMD Athlon XP or Sempron");
    cpu(&info, "AuthenticAMD", 6, 10, 0x6A0, 0, 0, 0); name_is(&info, "AMD Athlon XP or Sempron");
    cpu(&info, "AuthenticAMD", 6, 5, 0x650, 0, 0, 0); name_is(&info, "AMD x86 Family 6 Model 5");
    /* Vendors without a table are named generically; a brand string always wins. */
    cpu(&info, "CyrixInstead", 6, 2, 0x620, 0, 0, 0); name_is(&info, "Cyrix x86 Family 6 Model 2");
    cpu(&info, "CyrixInstead", 4, 4, 0x440, 0, 0, 0); name_is(&info, "Cyrix MediaGX");
    cpu(&info, "CyrixInstead", 5, 2, 0x520, 0, 0, 0); name_is(&info, "Cyrix 6x86 or 6x86L");
    cpu(&info, "CyrixInstead", 5, 4, 0x540, 0, 0, 0); name_is(&info, "Cyrix GXm");
    cpu(&info, "CyrixInstead", 6, 0, 0x600, 0, 0, 0); name_is(&info, "Cyrix 6x86MX or MII");
    cpu(&info, "CyrixInstead", 5, 5, 0x550, 0, 0, 0); name_is(&info, "Cyrix x86 Family 5 Model 5");
    cpu(&info, "CyrixInstead", 6, 5, 0x655, 0, 0, 0); name_is(&info, "Cyrix III");   /* AN120 */
    cpu(&info, "CentaurHauls", 5, 4, 0x540, 0, 0, 0); name_is(&info, "IDT WinChip C6");
    cpu(&info, "CentaurHauls", 5, 8, 0x587, 0, 0, 0); name_is(&info, "IDT WinChip 2");
    cpu(&info, "CentaurHauls", 5, 9, 0x590, 0, 0, 0); name_is(&info, "IDT WinChip 3");
    cpu(&info, "CentaurHauls", 6, 6, 0x662, 0, 0, 0); name_is(&info, "VIA Cyrix III");
    cpu(&info, "CentaurHauls", 6, 7, 0x670, 0, 0, 0); name_is(&info, "VIA C3 or Eden (Samuel 2)");
    cpu(&info, "CentaurHauls", 6, 7, 0x677, 0, 0, 0); name_is(&info, "VIA C3 or Eden (Samuel 2)");   /* stepping 0-7 */
    cpu(&info, "CentaurHauls", 6, 7, 0x678, 0, 0, 0); name_is(&info, "VIA C3 or Eden (Ezra)");       /* EBGA data sheet: Ezra from stepping 8 */
    cpu(&info, "CentaurHauls", 6, 7, 0x67f, 0, 0, 0); name_is(&info, "VIA C3 or Eden (Ezra)");
    cpu(&info, "CentaurHauls", 6, 8, 0x680, 0, 0, 0); name_is(&info, "VIA C3 or Eden (Ezra-T)");
    cpu(&info, "CentaurHauls", 6, 9, 0x690, 0, 0, 0); name_is(&info, "VIA C3 or Eden (Nehemiah)");
    cpu(&info, "CentaurHauls", 6, 10, 0x6a0, 0, 0, 0); name_is(&info, "VIA x86 Family 6 Model 10");
    cpu(&info, "AuthenticAMD", 4, 7, 0x470, 0, 0, 0); name_is(&info, "AMD Am486 or Am5x86");         /* table 3: model yyyy1 */
    cpu(&info, "AuthenticAMD", 4, 14, 0x4E0, 0, 0, 0); name_is(&info, "AMD x86 Family 4 Model 14");
    cpu(&info, "SomeVendor99", 6, 2, 0x620, 0, 0, 0); name_is(&info, "SomeVendor99 x86 Family 6 Model 2");
    cpu(&info, "GenuineIntel", 15, 2, 0xF29, 0, 0, 0); strcpy(info.cpu_brand, "Intel(R) Pentium(R) 4 CPU 2.40GHz");
    name_is(&info, "Intel Pentium 4 2.40 GHz");
    about_cpu_text(out, sizeof(out), NULL, "i686"); assert(!strcmp(out, "i686"));
    about_cpu_text(out, sizeof(out), NULL, ""); assert(!strcmp(out, "x86"));
    memset(&info, 0, sizeof(info)); name_is(&info, "i686");                                                  /* an empty record */
    /* A brand string that fills its 64 bytes without a terminator is still bounded. */
    memset(info.cpu_brand, 'A', sizeof(info.cpu_brand)); about_cpu_text(out, sizeof(out), &info, "i686");
    assert(strlen(out) < sizeof(out));
    /* The facts keep the CPUID identity, the cache sizes and the build number for the report. */
    struct about_facts f; memset(&f, 0, sizeof(f));
    cpu(&info, "GenuineIntel", 6, 11, 0x6B1, 6, 1, 512); info.cpu_cache_l1d_kb = 16; info.cpu_cache_l1i_kb = 16; info.build_number = 5768;
    about_facts_devices(&f, &info, "i686", NULL);
    assert(f.cpu_signature == 0x6B1 && f.cpu_brand_index == 6 && f.cache_known && f.cache_l1d_kb == 16 && f.cache_l2_kb == 512 && f.build_number == 5768);
    about_cache_text(out, sizeof(out), &f); assert(!strcmp(out, "L1 16 KB data + 16 KB instruction, L2 512 KB"));
    f.cache_l3_kb = 2048; about_cache_text(out, sizeof(out), &f); assert(!strcmp(out, "L1 16 KB data + 16 KB instruction, L2 512 KB, L3 2048 KB"));
    f.cache_known = 0; about_cache_text(out, sizeof(out), &f); assert(!out[0]);
}
static void program_requests(void)
{
    static struct about_app a;
    assert(!about_app_parse(&a, "CiukPaint") && a.active && !strcmp(a.name, "CiukPaint") && !a.text[0]);
    assert(!about_app_parse(&a, "CiukPaint\nBitmap editor.\nBMP and PNG.") && !strcmp(a.name, "CiukPaint") && !strcmp(a.text, "Bitmap editor.\nBMP and PNG."));
    assert(!about_app_parse(&a, "  Calc  \n") && !strcmp(a.name, "Calc") && !a.text[0]);                       /* blanks trimmed, empty text */
    assert(!about_app_parse(&a, "Pi\xc3\xb9 programma\nTesto") && !strcmp(a.name, "Pi\xc3\xb9 programma"));     /* UTF-8 passes through */
    char name63[64]; memset(name63, 'n', 63); name63[63] = 0;
    assert(!about_app_parse(&a, name63) && strlen(a.name) == 63);
    char name64[65]; memset(name64, 'n', 64); name64[64] = 0;
    assert(about_app_parse(&a, name64) == -1);                                                                    /* the name must fit */
    assert(about_app_parse(&a, NULL) == -1 && about_app_parse(&a, "") == -1 && about_app_parse(&a, "   ") == -1 && about_app_parse(&a, "\nonly text") == -1);
    assert(about_app_parse(&a, "bad\x01name") == -1 && about_app_parse(&a, "name\ttab") == -1 && about_app_parse(&a, "name\x7f") == -1);
    char big[ABOUT_APP_ARGUMENT + 2]; memset(big, 'x', sizeof(big)); big[sizeof(big) - 1] = 0;
    assert(about_app_parse(&a, big) == -1);                                                                       /* over 160 bytes */
    /* A text that does not fit the record is cut at a character boundary. */
    char text[ABOUT_APP_ARGUMENT + 1]; strcpy(text, "A\n"); for (unsigned k = 2; k + 2 < ABOUT_APP_ARGUMENT; k += 2) memcpy(text + k, "\xc3\xa8", 2);
    text[ABOUT_APP_ARGUMENT - 2] = 0;
    assert(about_app_parse(&a, "Name\nbroken \xc3") == -1 && about_app_parse(&a, "Name\n\xff") == -1 && about_app_parse(&a, "\xe2\x82") == -1);   /* invalid UTF-8 */
    assert(!about_app_parse(&a, text) && strlen(a.text) < sizeof(a.text) && strlen(a.text) % 2 == 0);
    for (size_t k = 0; a.text[k]; k += 2) assert((unsigned char)a.text[k] == 0xc3 && (unsigned char)a.text[k + 1] == 0xa8);
}
static void add(struct ciuki_devices_info *info, unsigned class_id, unsigned state, unsigned bus, unsigned vendor, unsigned device, const char *name)
{
    struct ciuki_device_record *r = &info->devices[info->count++];
    memset(r, 0, sizeof(*r)); r->class_id = class_id; r->state = state; r->bus_type = bus; r->vendor = vendor; r->device = device;
    snprintf(r->name, sizeof(r->name), "%s", name);
}
static void devices(const char *db)
{
    static struct ciuki_devices_info info; static struct ciuki_display_info display;
    char out[96];
    memset(&info, 0, sizeof(info)); memset(&display, 0, sizeof(display));
    info.version = CIUKI_DEVICES_VERSION; info.size = sizeof(info);
    /* Ranking: a ready device beats the firmware's own settings, which beat a stopped one; absent entries and
     * nameless records never show. */
    add(&info, CIUKI_DEVICE_SOUND, CIUKI_DEVICE_QUARANTINED, CIUKI_BUS_LEGACY, 0, 0, "Stopped sound card");
    add(&info, CIUKI_DEVICE_SOUND, CIUKI_DEVICE_ABSENT, CIUKI_BUS_LEGACY, 0, 0, "Absent sound card");
    about_device_text(out, sizeof(out), &info, CIUKI_DEVICE_SOUND, db); assert(!strcmp(out, "Stopped sound card"));
    add(&info, CIUKI_DEVICE_SOUND, CIUKI_DEVICE_FIRMWARE_FIRST, CIUKI_BUS_LEGACY, 0, 0, "Firmware sound card");
    about_device_text(out, sizeof(out), &info, CIUKI_DEVICE_SOUND, db); assert(!strcmp(out, "Firmware sound card"));
    add(&info, CIUKI_DEVICE_SOUND, CIUKI_DEVICE_READY, CIUKI_BUS_LEGACY, 0, 0, "");
    about_device_text(out, sizeof(out), &info, CIUKI_DEVICE_SOUND, db); assert(!strcmp(out, "Firmware sound card"));
    add(&info, CIUKI_DEVICE_SOUND, CIUKI_DEVICE_READY, CIUKI_BUS_LEGACY, 0, 0, "Sound Blaster 16");
    about_device_text(out, sizeof(out), &info, CIUKI_DEVICE_SOUND, db); assert(!strcmp(out, "Sound Blaster 16"));
    about_device_text(out, sizeof(out), &info, CIUKI_DEVICE_NETWORK, db); assert(!out[0]);                       /* none: not detected */
    about_device_text(out, sizeof(out), NULL, CIUKI_DEVICE_SOUND, db); assert(!out[0]);
    /* The id table names a PCI device the kernel only classifies (ThinkPad T23). */
    add(&info, CIUKI_DEVICE_NETWORK, CIUKI_DEVICE_READY, CIUKI_BUS_PCI, 0x8086, 0x2449, "PCI Ethernet controller");
    about_device_text(out, sizeof(out), &info, CIUKI_DEVICE_NETWORK, db); assert(!strcmp(out, "Intel PRO/100 Network Connection"));
    about_device_text(out, sizeof(out), &info, CIUKI_DEVICE_NETWORK, NULL); assert(!strcmp(out, "PCI Ethernet controller"));
    info.devices[info.count - 1].device = 0xdead;                                                                  /* unknown id: the class name */
    about_device_text(out, sizeof(out), &info, CIUKI_DEVICE_NETWORK, db); assert(!strcmp(out, "PCI Ethernet controller"));
    /* The display adapter: the id table, else the VBE product, else the record. */
    struct about_facts f; memset(&f, 0, sizeof(f));
    display.pci_vendor = 0x5333; display.pci_device = 0x8c2e; display.bpp = 16; strcpy(display.product, "SuperSavage/IXC");
    add(&info, CIUKI_DEVICE_DISPLAY, CIUKI_DEVICE_READY, CIUKI_BUS_LEGACY, 0, 0, "VBE framebuffer");
    about_facts_devices(&f, &info, "i686", db); assert(!strcmp(f.adapter, "VBE framebuffer") && f.devices_read);
    about_facts_display(&f, &display, db); assert(!strcmp(f.adapter, "S3 Graphics SuperSavage IX/C SDR") && f.bpp == 16);
    display.pci_device = 0xffff; about_facts_display(&f, &display, db); assert(!strcmp(f.adapter, "SuperSavage/IXC"));
    about_facts_display(&f, NULL, db); assert(f.bpp == 32 && !strcmp(f.adapter, "SuperSavage/IXC"));               /* failed query: the record stays */
    /* The table lookup itself: lower-case keys, the ASCII name, no match on a prefix. */
    assert(!about_hwid_name(db, 0x8086, 0x2485, out, sizeof(out)) && !strcmp(out, "Intel 82801CA/CAM AC97 Audio Controller"));
    /* fx-areafix2 (trial upd12j): an ICH3 PRO/100 VE is named by its device, not by one OEM's
     * subsystem-qualified INF row (IBM's "iSeries 2892 10/100 Ethernet Port", SUBSYS_022D1014). */
    assert(!about_hwid_name(db, 0x8086, 0x1031, out, sizeof(out)) && !strcmp(out, "Intel PRO/100 VE Network Connection"));
    /* The subsystem entry only when both subsystem ids match (Windows' most specific hardware ID). */
    assert(!about_hwid_name_subsys(db, 0x8086, 0x1031, 0x1014, 0x022d, out, sizeof(out)) && !strcmp(out, "iSeries 2892 10/100 Ethernet Port"));
    assert(!about_hwid_name_subsys(db, 0x8086, 0x1031, 0x1014, 0x0209, out, sizeof(out)) && !strcmp(out, "Intel PRO/100 VE Network Connection"));
    assert(!about_hwid_name_subsys(db, 0x8086, 0x1031, 0x107b, 0x5350, out, sizeof(out)) && !strcmp(out, "Intel PRO/100 VE Network Connection"));
    assert(!about_hwid_name_subsys(db, 0x8086, 0x1031, 0x022d, 0x1014, out, sizeof(out)) && !strcmp(out, "Intel PRO/100 VE Network Connection"));   /* swapped */
    assert(!about_hwid_name_subsys(db, 0x5333, 0x8c2e, 0x1014, 0x01fc, out, sizeof(out)) && !strcmp(out, "S3 Graphics SuperSavage/IXC 1014"));   /* ThinkPad T23 */
    assert(!about_hwid_name_subsys(db, 0x5333, 0x8c2e, 0x1179, 0x0001, out, sizeof(out)) && !strcmp(out, "S3 Graphics SuperSavage/IXC 1179"));
    assert(!about_hwid_name_subsys(db, 0x5333, 0x8c2e, 0x1028, 0x0001, out, sizeof(out)) && !strcmp(out, "S3 Graphics SuperSavage IX/C SDR"));
    /* An inventory network record of the trial machine (subsystem not IBM's) and of an IBM iSeries port. */
    {
        static struct ciuki_devices_info nic; char name[96];
        memset(&nic, 0, sizeof(nic)); nic.version = CIUKI_DEVICES_VERSION; nic.size = sizeof(nic);
        add(&nic, CIUKI_DEVICE_NETWORK, CIUKI_DEVICE_READY, CIUKI_BUS_PCI, 0x8086, 0x1031, "PCI Ethernet controller");
        nic.devices[0].sub_vendor = 0x8086; nic.devices[0].sub_device = 0x3013;
        about_device_text(name, sizeof(name), &nic, CIUKI_DEVICE_NETWORK, db); assert(!strcmp(name, "Intel PRO/100 VE Network Connection"));
        nic.devices[0].sub_vendor = 0x1014; nic.devices[0].sub_device = 0x022d;
        about_device_text(name, sizeof(name), &nic, CIUKI_DEVICE_NETWORK, db); assert(!strcmp(name, "iSeries 2892 10/100 Ethernet Port"));
    }
    /* The display query carries no subsystem: the inventory's PCI display record supplies it (T23). */
    {
        static struct ciuki_devices_info t23; static struct ciuki_display_info v; struct about_facts g;
        memset(&t23, 0, sizeof(t23)); memset(&v, 0, sizeof(v)); memset(&g, 0, sizeof(g));
        t23.version = CIUKI_DEVICES_VERSION; t23.size = sizeof(t23);
        add(&t23, CIUKI_DEVICE_DISPLAY, CIUKI_DEVICE_READY, CIUKI_BUS_PCI, 0x5333, 0x8c2e, "VBE framebuffer");
        t23.devices[0].sub_vendor = 0x1014; t23.devices[0].sub_device = 0x01fc;
        v.pci_vendor = 0x5333; v.pci_device = 0x8c2e; strcpy(v.product, "SuperSavage/IXC");
        about_facts_devices(&g, &t23, "i686", db); assert(!strcmp(g.adapter, "S3 Graphics SuperSavage/IXC 1014"));
        about_facts_display(&g, &v, db); assert(!strcmp(g.adapter, "S3 Graphics SuperSavage/IXC 1014"));
        t23.devices[0].sub_vendor = 0x1028;   /* another board: the device's name */
        about_facts_devices(&g, &t23, "i686", db); about_facts_display(&g, &v, db); assert(!strcmp(g.adapter, "S3 Graphics SuperSavage IX/C SDR"));
        v.pci_device = 0x8c22;                /* a display that is not the record's: no subsystem borrowed */
        t23.devices[0].sub_vendor = 0x1014; about_facts_devices(&g, &t23, "i686", db); about_facts_display(&g, &v, db);
        assert(!strstr(g.adapter, "IXC 1014"));
    }
    /* The device key never matches inside a subsystem key, nor a subsystem key the device lookup. */
    assert(about_hwid_name(" {\"8086:1031:1014:022d\": \"iSeries\"}", 0x8086, 0x1031, out, sizeof(out)));
    assert(!about_hwid_name(db, 0x8086, 0x1009, out, sizeof(out)) && !strstr(out, "iSeries"));
    assert(!about_hwid_name(db, 0x8086, 0x1011, out, sizeof(out)) && !strstr(out, "iSeries"));
    assert(about_hwid_name(db, 0x8086, 0x248, out, sizeof(out)) && about_hwid_name(NULL, 1, 2, out, sizeof(out)) && about_hwid_name(db, 0, 0, out, sizeof(out)));
    char small[6]; assert(about_hwid_name(db, 0x8086, 0x2485, small, sizeof(small)));                              /* a name that does not fit is refused */
}
/* fx-areafix2 (trial upd12j: System Properties 510 MB, About 511 MB on a 512 MB machine): one RAM figure,
 * Windows 95/98 System Properties' rule, the managed memory rounded up to a multiple of 4 MB. */
static void ram_figure(void)
{
    assert(desk_ram_figure_kb(0) == 0 && desk_ram_figure_kb(1) == 4096 && desk_ram_figure_kb(4096) == 4096);
    assert(desk_ram_figure_kb(130815ull * 4) == 512ull * 1024);              /* the trial's usable_pages=130815 */
    assert(desk_ram_figure_kb(511ull * 1024) == 512ull * 1024 && desk_ram_figure_kb(512ull * 1024) == 512ull * 1024);
    assert(desk_ram_figure_kb(512ull * 1024 + 1) == 516ull * 1024);
    assert(desk_ram_figure_kb(63ull * 1024 + 600) == 64ull * 1024);
    assert(desk_ram_figure_kb(UINT64_MAX) == UINT64_MAX);
    /* About's page and its support report show the same figure as System Properties ("RAM 512 MB"). */
    struct about_facts f; memset(&f, 0, sizeof(f));
    f.memory_valid = 1; f.memory_total_k = 130815ull * 4; f.memory_free_k = 411ull * 1024;
    static char report[4096];
    about_report(report, sizeof(report), &f, "CiukiOS", "host", 1024, 768, 0, NULL);
    assert(strstr(report, "Memory: 512 MB, 411 MB free\n"));
    printf("PASS RAM figure\n");
}
static void numbers_gb(void)
{
    unsigned whole, tenth; int unit;
    about_size_parts(0, &whole, &tenth, &unit); assert(unit == ABOUT_UNIT_KB && whole == 0);
    about_size_parts(1536, &whole, &tenth, &unit); assert(unit == ABOUT_UNIT_KB && whole == 2);                 /* rounds half up */
    about_size_parts(1023ull * 1024, &whole, &tenth, &unit); assert(unit == ABOUT_UNIT_KB && whole == 1023);
    about_size_parts(1024ull * 1024 - 1, &whole, &tenth, &unit); assert(unit == ABOUT_UNIT_MB && whole == 1);   /* never "1024 KB" */
    about_size_parts(511ull * 1024 * 1024, &whole, &tenth, &unit); assert(unit == ABOUT_UNIT_MB && whole == 511);
    about_size_parts(1024ull * 1024 * 1024 - 1, &whole, &tenth, &unit); assert(unit == ABOUT_UNIT_GB && whole == 1 && tenth == 0);   /* never "1024 MB" */
    about_size_parts(1024ull * 1024 * 1024, &whole, &tenth, &unit); assert(unit == ABOUT_UNIT_GB && whole == 1 && tenth == 0);
    about_size_parts(4617089843ull, &whole, &tenth, &unit); assert(unit == ABOUT_UNIT_GB && whole == 4 && tenth == 3);
    about_size_parts(6442450944ull, &whole, &tenth, &unit); assert(unit == ABOUT_UNIT_GB && whole == 6 && tenth == 0);
    about_size_parts(16ull * 1024 * 1024 * 1024 - 1, &whole, &tenth, &unit); assert(unit == ABOUT_UNIT_GB && whole == 16 && tenth == 0);
    about_size_parts(2199023255552ull, &whole, &tenth, &unit); assert(unit == ABOUT_UNIT_GB && whole == 2048 && tenth == 0);   /* 2 TB, no overflow */
    char text[32];
    about_size_english(text, sizeof(text), 4617089843ull); assert(!strcmp(text, "4.3 GB"));
    about_size_english(text, sizeof(text), 402ull * 1024 * 1024); assert(!strcmp(text, "402 MB"));
    about_size_english(text, sizeof(text), 640ull * 1024); assert(!strcmp(text, "640 KB"));
    about_uptime_text(text, sizeof(text), 0); assert(!strcmp(text, "0:00:00"));
    about_uptime_text(text, sizeof(text), 754); assert(!strcmp(text, "0:12:34"));
    about_uptime_text(text, sizeof(text), 3 * 3600 + 5 * 60 + 9); assert(!strcmp(text, "3:05:09"));
    about_uptime_text(text, sizeof(text), 2 * 86400 + 3 * 3600 + 4 * 60 + 5); assert(!strcmp(text, "2:03:04:05"));
    struct about_facts f; memset(&f, 0, sizeof(f)); f.uptime_s = 100; f.uptime_ns = 5000000000ull;
    assert(about_uptime(&f, 5000000000ull) == 100 && about_uptime(&f, 4000000000ull) == 100 && about_uptime(&f, 12999999999ull) == 107);
    f.uptime_s = 0xfffffff0u; assert(about_uptime(&f, 5000000000ull + 100ull * 1000000000ull) == 0xfffffff0u);   /* never wraps */
}
static void report(void)
{
    struct about_facts f; memset(&f, 0, sizeof(f));
    char text[1536];
    strcpy(f.cpu, "Intel Pentium III"); f.cpu_family = 6; f.cpu_model = 11; f.cpu_stepping = 1; f.bpp = 32;
    /* Nothing known: honest words, never a blank or a made-up value. */
    size_t n = about_report(text, sizeof(text), &f, "CiukiOS 1.0.0 Beta 1", "", 1024, 768, 0, NULL);
    assert(n == strlen(text) && strstr(text, "Build: unknown\n") && strstr(text, "Memory: unknown\n") && strstr(text, "Display adapter: not detected\n"));
    assert(strstr(text, "Sound: not detected\n") && strstr(text, "Network: not detected\n") && strstr(text, "Disk C: unknown\n"));
    assert(strstr(text, "Screen mode: 1024 x 768, 32-bit colour\n") && strstr(text, "Processor: Intel Pentium III (family 6, model 11, stepping 1)\n"));
    f.disk_state = ABOUT_DISK_COUNTING; f.disk_total = 6442450944ull;
    about_report(text, sizeof(text), &f, "CiukiOS", "abc", 800, 600, 0, NULL); assert(strstr(text, "Disk C: 6.0 GB, free space being counted\n"));
    f.cpu_family = 0; about_report(text, sizeof(text), &f, "CiukiOS", "abc", 800, 600, 0, NULL); assert(strstr(text, "Processor: Intel Pentium III\n"));
    assert(!strstr(text, "Build number") && !strstr(text, "Cache:"));
    /* The build number, the CPUID signature and brand, the cache sizes and the program (its About) join the report. */
    f.cpu_family = 6; f.cpu_signature = 0x6B1; f.cpu_brand_index = 6; f.build_number = 5768; f.cache_known = 1; f.cache_l1d_kb = 16; f.cache_l1i_kb = 16; f.cache_l2_kb = 512;
    about_report(text, sizeof(text), &f, "CiukiOS 1.0.0 Beta 1", "0123456789ab", 800, 600, 0, "CiukPaint");
    assert(!strncmp(text, "CiukPaint\non CiukiOS 1.0.0 Beta 1\nBuild number: 5768\nBuild: 0123456789ab\n", 70));
    assert(strstr(text, "Processor: Intel Pentium III (family 6, model 11, stepping 1, signature 000006B1, brand 6)\nCache: L1 16 KB data + 16 KB instruction, L2 512 KB\nMemory: unknown\n"));
    /* A report too long for the buffer is refused, not truncated into a half line. */
    assert(about_report(text, 40, &f, "CiukiOS", "abc", 800, 600, 0, NULL) == 0);
}
int main(int argc, char **argv)
{
    assert(argc == 2);
    char *db = slurp(argv[1]);
    tidy(); processor(); program_requests(); devices(db); ram_figure(); numbers_gb(); report();
    free(db);
    puts("PASS About facts: names, processor, device ranking, id table, units, uptime, support report");
    return 0;
}
