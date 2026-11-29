/* SPDX-License-Identifier: GPL-2.0-only
 * fx-cardbus host tests (docs/design/pccard-cardbus.md 10): the unchanged
 * Linux v6.12 PC Card units, the port's compat layer and pccard.c on a
 * simulated laptop with two CardBus controllers of different families:
 *   0:0a.0 TI PCI1450, its bus numbers and windows left unconfigured by
 *          the firmware, its INTA not routed (device control "all serial"
 *          on a board without serialized IRQs, GPIO3 not INTA): yenta's TI
 *          override must find and fix the route (ti12xx_irqroute_func0);
 *   0:0b.0 Ricoh RL5C476 II, configured by the firmware (bus 5).
 * Checked: Linux's CardBus bus numbering (probe.c) and windows (setup-bus.c),
 * the PCMCIA resource database (pcmciautils config.opts, port probing),
 * card detect, voltage sense and power (Vcc from the card's key, never
 * above it), reset timing (cs.c reset_time, vcc_settle, unreset_delay),
 * the CIS of every linux-firmware CIS dump parsed by cistpl.c/ds.c
 * against its dump_cis source text, the replacement-CIS path
 * (request_firmware), I/O and IRQ assignment and the card interrupt
 * through the shared chain, removal while in use (the driver told to
 * stop, resources returned, power off), CardBus enumeration behind the
 * unconfigured bridge with BARs inside its windows and the bridge's line,
 * the hotplug records the device registry receives, Stop (card_eject) and
 * the PC Card status the UI reads. Bounded: virtual time only, every
 * buffer fixed. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include "sim.h"
#include "probe.h"
#include "../../../src/kernel/drivers/pcmcia/platform.h"
#include "../../../src/kernel/drivers/pcmcia/pccard.h"
#include <ciuki/abi.h>

static int failures;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); failures++; } } while (0)
#define CHECKF(c, ...) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d: %s: ", __FILE__, __LINE__, #c); \
    fprintf(stderr, __VA_ARGS__); fputc('\n', stderr); failures++; } } while (0)
#define DONOR "third_party/linux-pcmcia-6.12/"

static struct mbridge *ti, *ricoh;
static unsigned ti_sock = 99, ricoh_sock = 99;

/* ---------------------------------------------------------- files */
static size_t slurp(const char *path, uint8_t *buf, size_t size)
{
    FILE *f = fopen(path, "rb");
    if (!f) { fprintf(stderr, "missing %s\n", path); failures++; return 0; }
    size_t n = fread(buf, 1, size, f);
    fclose(f);
    return n;
}
/* What dump_cis printed for the card (linux-firmware cis/src/<name>.cis). */
struct expect {
    char vers[4][48]; unsigned nvers;
    unsigned manf, card; bool has_manf;
    int funcid;                          /* the card's first funcid; -1: none */
    unsigned bases[4], nbases;
    unsigned mfc_functions;
    int fn_funcid[4];
};
static unsigned funcid_code(const char *w)
{
    if (!strncmp(w, "network_adapter", 15)) return 6;
    if (!strncmp(w, "serial_port", 11)) return 2;
    if (!strncmp(w, "multifunction", 13)) return 0;
    return (unsigned)strtoul(w, 0, 0);
}
static bool parse_src(const char *name, struct expect *e)
{
    char path[160]; uint8_t text[4096];
    memset(e, 0, sizeof(*e)); e->funcid = -1;
    snprintf(path, sizeof(path), DONOR "firmware/cis/src/%s", name);
    size_t n = slurp(path, text, sizeof(text) - 1);
    if (!n) return false;
    text[n] = 0;
    bool in_mfc = false;
    for (char *line = (char *)text; line && *line;) {
        char *end = strchr(line, '\n');
        if (end) *end = 0;
        char *p = line; while (isspace((unsigned char)*p)) p++;
        if (!strncmp(p, "mfc", 3)) in_mfc = true;
        if (!strncmp(p, "vers_1", 6) && !e->nvers) {
            for (char *q = strchr(p, '"'); q && e->nvers < 4; q = strchr(q + 1, '"')) {
                char *z = strchr(q + 1, '"'); if (!z) break;
                snprintf(e->vers[e->nvers++], 48, "%.*s", (int)(z - q - 1), q + 1);
                q = z;
            }
        } else if (!strncmp(p, "manfid", 6) && !e->has_manf) {
            e->has_manf = true; sscanf(p + 6, " %x, %x", &e->manf, &e->card);
        } else if (!strncmp(p, "funcid", 6)) {
            unsigned code = funcid_code(p + 7);
            if (in_mfc && e->mfc_functions < 4) e->fn_funcid[e->mfc_functions++] = (int)code;
            else if (e->funcid < 0) e->funcid = (int)code;
        } else if (!strncmp(p, "config base", 11) && e->nbases < 4) {
            e->bases[e->nbases++] = (unsigned)strtoul(p + 12, 0, 0);
        }
        line = end ? end + 1 : 0;
    }
    return true;
}

/* ---------------------------------------------------------- helpers */
static bool socket_state(unsigned n, unsigned mask, unsigned want)
{ return (tprobe_state(n) & mask) == want; }
struct st_wait { unsigned n, mask, want; };
static bool st_cond(void *a) { struct st_wait *w = a; return socket_state(w->n, w->mask, w->want); }
static bool wait_state(unsigned n, unsigned mask, unsigned want, unsigned ms)
{ struct st_wait w = { n, mask, want }; return sim_wait_until(st_cond, &w, ms); }
static struct ciuki_pccard_info info;
static struct ciuki_pccard_socket *query_socket(unsigned n)
{
    pccard_query(&info);
    for (unsigned i = 0; i < info.socket_count; i++) if (info.sockets[i].number == n) return &info.sockets[i];
    return 0;
}

/* ---------------------------------------------------------- the tests */
static void test_start(void)
{
    int bridges = pccard_start();
    CHECKF(bridges == 2, "%d", bridges);
    CHECK(tprobe_register_driver() == 0);
    sim_sleep_ms(3000);                  /* pccardd's 250 ms, pcmcia-socket-startup */
    CHECK(tprobe_socket_count() == 2);
    for (unsigned n = 0; n < 2; n++) {
        struct tprobe_socket s;
        CHECK(tprobe_socket(n, &s));
        if (s.devfn == ti->devfn) ti_sock = n; else ricoh_sock = n;
    }
    CHECK(ti_sock < 2 && ricoh_sock < 2 && ti_sock != ricoh_sock);
    /* probe.c: CardBus buses are always numbered by the scan, from the
     * highest bus seen plus one, with CARDBUS_RESERVE_BUSNR (3) more. */
    uint32_t tb = (uint32_t)ti->cfg[0x18] | ti->cfg[0x19] << 8 | ti->cfg[0x1a] << 16 | (uint32_t)ti->cfg[0x1b] << 24;
    uint32_t rb = (uint32_t)ricoh->cfg[0x18] | ricoh->cfg[0x19] << 8 | ricoh->cfg[0x1a] << 16 | (uint32_t)ricoh->cfg[0x1b] << 24;
    CHECKF(tb == 0xb0040100u, "TI buses %08x", tb);
    CHECKF(rb == 0xb0080500u, "Ricoh buses %08x", rb);
    CHECK(sim_retired_count == 1 && sim_pci_retired[0][0] == 5 && sim_pci_retired[0][1] == 5);
    /* setup-bus.c pci_bus_size_cardbus: two 256-byte I/O windows (ISA
     * aligned by pcibios_align_resource) and 64 MiB of prefetchable plus
     * 64 MiB of memory, from PCIBIOS_MIN_IO / PCIBIOS_MIN_MEM up, clear of
     * the system's ranges; pci_setup_cardbus programmed them. */
    for (unsigned k = 0; k < 2; k++) {
        struct tprobe_socket s; tprobe_socket(k ? ricoh_sock : ti_sock, &s);
        struct mbridge *b = k ? ricoh : ti;
        for (int w = 0; w < 2; w++) {
            CHECKF(s.win_end[w] - s.win_start[w] + 1 == 256 && s.win_start[w] >= 0x1000 && !(s.win_start[w] & 0x300) &&
                   !(s.win_start[w] <= 0x10ff && s.win_end[w] >= 0x1000), "io%d %x-%x", w, s.win_start[w], s.win_end[w]);
            uint32_t base = (uint32_t)b->cfg[0x2c + 8 * w] | b->cfg[0x2d + 8 * w] << 8 | b->cfg[0x2e + 8 * w] << 16;
            CHECKF((base & ~3u) == s.win_start[w], "io%d register %x", w, base);
        }
        for (int w = 2; w < 4; w++) {
            CHECKF(s.win_end[w] - s.win_start[w] + 1 == 64u << 20 && s.win_start[w] >= 0x10000000 && !(s.win_start[w] & 0x3ffffff),
                   "mem%d %x-%x", w - 2, s.win_start[w], s.win_end[w]);
            uint32_t base = (uint32_t)b->cfg[0x1c + 8 * (w - 2)] | b->cfg[0x1d + 8 * (w - 2)] << 8 |
                            b->cfg[0x1e + 8 * (w - 2)] << 16 | (uint32_t)b->cfg[0x1f + 8 * (w - 2)] << 24;
            CHECKF(base == s.win_start[w], "mem%d register %x", w - 2, base);
        }
        CHECK(s.win_flags[2] & 0x2000);   /* window 0 prefetchable */
        CHECK(s.bar0 >= 0x10000000 && !(s.bar0 & 0xfff));
        CHECK(s.setup_done == 1);
        CHECKF(s.irq_mask == 0, "irq mask %x", s.irq_mask);          /* no ISA line offered */
        CHECK(s.features & 0x8000);       /* SS_CAP_CARDBUS: a PCI interrupt was found */
    }
    struct tprobe_socket s; tprobe_socket(ti_sock, &s);
    CHECKF(s.pci_irq == 11, "TI irq %u", s.pci_irq);
    /* ti12xx_irqroute_func0: all-serial failed, devctl back to serial ISA
     * with GPIO3 as INTA, and the parallel interrupt then answered. */
    CHECKF((ti->cfg[0x92] & 0x06) == 0x04 && (ti->cfg[0x8b] & 0xc0) == 0, "devctl %02x gpio3 %02x", ti->cfg[0x92], ti->cfg[0x8b]);
    CHECK(sim_log_has("TI: parallel PCI interrupts ok"));
    tprobe_socket(ricoh_sock, &s);
    CHECKF(s.pci_irq == 10, "Ricoh irq %u", s.pci_irq);
    /* pcmcia-socket-startup: config.opts ranges in the resource database,
     * the ports the system holds probed out (rsrc_nonstatic do_io_probe). */
    char text[1024];
    CHECK(tprobe_sysfs(ti_sock, "available_resources_io", text, sizeof(text)) == 0);
    CHECKF(strstr(text, "0x00000100") && !strstr(text, "0x000003f8 - "), "%s", text);
    CHECK(tprobe_sysfs(ti_sock, "available_resources_mem", text, sizeof(text)) == 0);
    CHECKF(strstr(text, "0x000d0000"), "%s", text);
    /* the table matches the vendored config.opts */
    uint8_t opts[4096]; size_t n = slurp(DONOR "pcmciautils/config.opts", opts, sizeof(opts) - 1); opts[n] = 0;
    unsigned seen = 0;
    for (char *line = (char *)opts; line && *line;) {
        char *end = strchr(line, '\n'); if (end) *end = 0;
        unsigned a, b;
        if (sscanf(line, "include port %x-%x", &a, &b) == 2 || sscanf(line, "include memory %x-%x", &a, &b) == 2) {
            bool mem; uint32_t s0, e0;
            CHECK(pccard_config_opt(seen, &mem, &s0, &e0) && s0 == a && e0 == b && mem == (strstr(line, "memory") != 0));
            seen++;
        }
        line = end ? end + 1 : 0;
    }
    CHECK(seen == pccard_config_opts_count);
    struct ciuki_pccard_socket *q = query_socket(ti_sock);
    CHECK(q && !(q->flags & CIUKI_PCCARD_PRESENT) && q->vendor == 0x104c && q->device == 0xac1b && q->irq == 11);
    CHECK(q && !strcmp(q->controller, "Texas Instruments"));
}

static struct mcard card16;
static uint8_t cis_buf[1024];
static void make_card16(const char *name, unsigned key)
{
    memset(&card16, 0, sizeof(card16));
    char path[160]; snprintf(path, sizeof(path), DONOR "firmware/cis/%s", name);
    card16.cis_len = slurp(path, cis_buf, sizeof(cis_buf));
    card16.cis = cis_buf; card16.key = key; card16.ready_us = 20000;
}
/* Every dump with a source text: insert, let cistpl.c/ds.c read it, check
 * the devices against dump_cis's text, the driver's configuration and its
 * interrupt, then pull the card out while the driver uses it. */
static void test_cis_dumps(void)
{
    static const char *const dumps[] = { "3CCFEM556.cis", "3CXEM556.cis", "COMpad2.cis", "COMpad4.cis", "DP83903.cis",
        "LA-PCM.cis", "MT5634ZLX.cis", "NE2K.cis", "PCMLM28.cis", "PE-200.cis", "PE520.cis", "RS-COM-2P.cis", "tamarack.cis" };
    unsigned baseline = sim_claims();
    for (unsigned i = 0; i < sizeof(dumps) / sizeof(dumps[0]); i++) {
        struct expect e;
        if (!parse_src(dumps[i], &e)) continue;
        make_card16(dumps[i], 50);
        unsigned functions = e.mfc_functions ? e.mfc_functions : 1;
        card16.functions = functions;
        for (unsigned f = 0; f < functions && f < e.nbases; f++) card16.function_base[f] = e.bases[f];
        unsigned probes = tprobe_driver.probes, removes = tprobe_driver.removes, enabled = tprobe_driver.enabled;
        uint32_t gen = pccard_generation();
        sim_insert(ti, &card16);
        CHECKF(wait_state(ti_sock, T_SOCKET_PRESENT, T_SOCKET_PRESENT, 4000), "%s not present", dumps[i]);
        sim_sleep_ms(500);
        struct tprobe_socket s; tprobe_socket(ti_sock, &s);
        CHECKF(s.devices == functions, "%s: %u devices, want %u", dumps[i], s.devices, functions);
        CHECKF(card16.max_vcc == 50 && card16.vcc == 50 && !card16.overvolted, "%s vcc %u", dumps[i], card16.vcc);
        /* cs.c: Vcc, vcc_settle (400 ms), RESET for reset_time (10 us),
         * unreset_delay (100 ms) before READY is polled. */
        CHECKF(card16.reset_pulses >= 1 && card16.reset_pulse_min_us >= 10, "%s reset %u us", dumps[i], card16.reset_pulse_min_us);
        CHECKF(card16.reset_release_us - card16.vcc_on_us >= 400000, "%s settle %llu us", dumps[i],
               (unsigned long long)(card16.reset_release_us - card16.vcc_on_us));
        for (unsigned d = 0; d < s.devices; d++) {
            struct tprobe_device dev;
            CHECK(tprobe_device(ti_sock, d, &dev));
            unsigned fn = dev.func;
            if (fn == 0 || !e.mfc_functions) {
                for (unsigned k = 0; k < e.nvers; k++)
                    CHECKF(!strcmp(dev.prod[k], e.vers[k]), "%s prod %u '%s' want '%s'", dumps[i], k, dev.prod[k], e.vers[k]);
            }
            if (e.has_manf) CHECKF(dev.has_manf && dev.manf_id == e.manf && dev.card_id == e.card, "%s manfid %04x,%04x",
                                   dumps[i], dev.manf_id, dev.card_id);
            int want = e.mfc_functions ? e.fn_funcid[fn] : e.funcid;
            if (want >= 0) CHECKF((int)dev.func_id == want, "%s fn %u funcid %u want %d", dumps[i], fn, dev.func_id, want);
            if (fn < e.nbases) CHECKF(dev.config_base == e.bases[fn], "%s fn %u config base %x want %x", dumps[i], fn,
                                      dev.config_base, e.bases[fn]);
            if (dev.locked) {
                /* pcmcia_enable_device: COR written with the entry's index,
                 * the I/O window, the interrupt to PCI (no ISA line). */
                CHECKF((card16.cor[fn] & 0x3f) == dev.config_index, "%s COR %02x index %x", dumps[i], card16.cor[fn], dev.config_index);
                CHECKF(dev.irq == 11, "%s irq %u", dumps[i], dev.irq);
                CHECKF(sim_claimed(PCP_SPACE_IO, dev.io_start[0], dev.io_end[0]), "%s io %x-%x not claimed", dumps[i],
                       dev.io_start[0], dev.io_end[0]);
                CHECKF(!(dev.io_start[0] >= 0x3f8 && dev.io_start[0] <= 0x3ff) && !(dev.io_start[0] >= 0x2f8 && dev.io_start[0] <= 0x2ff),
                       "%s io %x on a system port", dumps[i], dev.io_start[0]);
            }
        }
        CHECKF(tprobe_driver.probes > probes && tprobe_driver.enabled > enabled, "%s: driver probes %u enabled %u (config %u irq %u enable %u)",
               dumps[i], tprobe_driver.probes - probes, tprobe_driver.enabled - enabled, tprobe_driver.config_failures,
               tprobe_driver.irq_failures, tprobe_driver.enable_failures);
        CHECK((ti->exca[0x03] & 0x0f) == 0 && !(ti->cfg[0x3e] & 0x80) && (ti->exca[0x03] & 0x20));
        /* the card interrupts: the driver's handler runs through the chain */
        unsigned calls = tprobe_driver.irq_calls, handled = sim_handled[11];
        card16.io[7] = 1; sim_card_irq(&card16, true);
        sim_sleep_ms(5);
        CHECKF(tprobe_driver.irq_calls > calls && sim_handled[11] > handled && !card16.ireq, "%s interrupt", dumps[i]);
        struct ciuki_pccard_socket *q = query_socket(ti_sock);
        CHECK(q && (q->flags & CIUKI_PCCARD_PRESENT) && !(q->flags & CIUKI_PCCARD_CARDBUS) && q->vcc == 50 && q->function_count == functions);
        if (q && q->function_count) CHECKF(q->functions[0].flags & CIUKI_PCCARD_FN_BOUND, "%s not bound", dumps[i]);
        CHECK(pccard_generation() != gen);
        /* removal while in use */
        sim_remove(ti);
        CHECKF(wait_state(ti_sock, T_SOCKET_PRESENT | T_SOCKET_INUSE, 0, 4000), "%s not removed", dumps[i]);
        CHECKF(tprobe_driver.removes - removes == tprobe_driver.probes - probes, "%s removes %u", dumps[i], tprobe_driver.removes - removes);
        /* The socket keeps the memory window it reads the CIS through
         * (cistpl.c cis_mem) until the socket itself goes away (ds.c
         * pcmcia_bus_remove_socket -> release_cis_mem): one claim more
         * after the first card, none after the others. */
        if (i == 0) { baseline++; CHECK(sim_claims_of(PCP_SPACE_IO) == 0 && sim_claims_of(PCP_SPACE_MEM) == baseline); }
        CHECKF(sim_claims() == baseline, "%s leaks %u claims", dumps[i], sim_claims() - baseline);
        CHECK((ti->control & 0x70) == 0);
        q = query_socket(ti_sock);
        CHECK(q && !(q->flags & CIUKI_PCCARD_PRESENT) && (q->flags & CIUKI_PCCARD_SURPRISE) && q->function_count == 0);
        sim_sleep_ms(100);
    }
}

/* The three Sierra Wireless serial replacement CIS files have no source
 * text: they must parse into serial-port functions that the driver
 * configures. */
static void test_serial_dumps(void)
{
    static const char *const dumps[] = { "SW_555_SER.cis", "SW_7xx_SER.cis", "SW_8xx_SER.cis" };
    for (unsigned i = 0; i < 3; i++) {
        make_card16(dumps[i], 50);
        card16.functions = 1; card16.function_base[0] = 0;
        unsigned enabled = tprobe_driver.enabled;
        sim_insert(ricoh, &card16);
        CHECKF(wait_state(ricoh_sock, T_SOCKET_PRESENT, T_SOCKET_PRESENT, 4000), "%s", dumps[i]);
        sim_sleep_ms(500);
        struct tprobe_device dev;
        CHECKF(tprobe_device(ricoh_sock, 0, &dev) && dev.func_id == 2 && dev.prod[0][0], "%s funcid %u '%s'", dumps[i], dev.func_id, dev.prod[0]);
        card16.function_base[0] = dev.config_base;
        CHECKF(tprobe_driver.enabled > enabled && dev.irq == 10, "%s not configured (irq %u)", dumps[i], dev.irq);
        sim_remove(ricoh);
        CHECK(wait_state(ricoh_sock, T_SOCKET_PRESENT | T_SOCKET_INUSE, 0, 4000));
    }
}

/* A card whose own CIS names it "BROKEN" "NE2000": the driver's table
 * points at cis/NE2K.cis; ds.c loads it with request_firmware (the CIS
 * files built into the port) and requeries the card with it. */
static uint8_t broken_cis[] = {
    0x01, 0x03, 0x00, 0x00, 0xff,                                  /* CISTPL_DEVICE: no info */
    0x15, 0x11, 0x04, 0x01, 'B', 'R', 'O', 'K', 'E', 'N', 0, 'N', 'E', '2', '0', '0', '0', 0, 0xff,
    0xff,
};
static void test_fake_cis(void)
{
    memset(&card16, 0, sizeof(card16));
    card16.cis = broken_cis; card16.cis_len = sizeof(broken_cis); card16.key = 50; card16.ready_us = 1000;
    card16.functions = 1; card16.function_base[0] = 0x3f8;
    sim_insert(ti, &card16);
    CHECK(wait_state(ti_sock, T_SOCKET_PRESENT, T_SOCKET_PRESENT, 4000));
    sim_sleep_ms(1500);
    struct tprobe_device dev;
    CHECK(tprobe_device(ti_sock, 0, &dev));
    CHECKF(!strcmp(dev.prod[0], "PCMCIA") && !strcmp(dev.prod[1], "Ethernet") && dev.func_id == 6 && dev.config_base == 0x3f8,
           "replacement CIS: '%s' '%s' funcid %u base %x", dev.prod[0], dev.prod[1], dev.func_id, dev.config_base);
    CHECK(dev.locked && (card16.cor[0] & 0x3f) == 0x20);
    /* Stop, as the PC Card tray icon does */
    struct ciuki_pccard_socket *q = query_socket(ti_sock);
    uint32_t gen = info.generation;
    CHECK(pccard_stop(ti_sock) == 0);
    q = query_socket(ti_sock);
    CHECKF(q && (q->flags & CIUKI_PCCARD_STOPPED) && !(q->flags & (CIUKI_PCCARD_PRESENT | CIUKI_PCCARD_SURPRISE | CIUKI_PCCARD_POWERED)),
           "flags %x", q ? q->flags : 0);
    CHECK(info.generation != gen);
    CHECK((ti->control & 0x70) == 0 && card16.vcc == 0);
    CHECK(pccard_stop(ti_sock) == -EALREADY);
    sim_remove(ti);
    sim_sleep_ms(200);
    q = query_socket(ti_sock);
    CHECKF(q && !(q->flags & (CIUKI_PCCARD_STOPPED | CIUKI_PCCARD_SURPRISE)), "flags %x", q ? q->flags : 0);
    CHECK(pccard_stop(ti_sock) == -ENODEV);
}

/* A 3.3 V-only card: never given 5 V. */
static void test_voltage(void)
{
    make_card16("NE2K.cis", 33);
    card16.functions = 1; card16.function_base[0] = 0x3f8;
    sim_insert(ricoh, &card16);
    CHECK(wait_state(ricoh_sock, T_SOCKET_PRESENT, T_SOCKET_PRESENT, 4000));
    CHECKF(card16.vcc == 33 && card16.max_vcc == 33 && !card16.overvolted && ricoh->bad_vcc_requests == 0, "vcc %u", card16.vcc);
    struct ciuki_pccard_socket *q = query_socket(ricoh_sock);
    CHECK(q && q->vcc == 33);
    sim_remove(ricoh);
    CHECK(wait_state(ricoh_sock, T_SOCKET_PRESENT | T_SOCKET_INUSE, 0, 4000));
}

/* A CardBus NIC (RTL8139: I/O 256, memory 256) behind each bridge. */
static struct mcard cardbus;
static void make_cardbus(void)
{
    memset(&cardbus, 0, sizeof(cardbus));
    cardbus.cardbus = true; cardbus.key = 33;
    cardbus.fn[0].present = true;
    uint32_t *c = cardbus.fn[0].cfg;
    c[0] = 0x813910ec; c[2] = 0x02000010; c[3] = 0; c[4] = 1; c[5] = 0; c[11] = 0x813910ec; c[15] = 0x0100;
    cardbus.fn[0].bar_size[0] = 256; cardbus.fn[0].bar_size[1] = 256;
}
static void test_cardbus(struct mbridge *b, unsigned sock)
{
    make_cardbus();
    unsigned events = sim_pci_event_count, stops = sim_driver_stops;
    struct tprobe_socket s; tprobe_socket(sock, &s);
    sim_insert(b, &cardbus);
    CHECK(wait_state(sock, T_SOCKET_PRESENT | T_SOCKET_CARDBUS, T_SOCKET_PRESENT | T_SOCKET_CARDBUS, 4000));
    sim_sleep_ms(100);
    CHECKF(cardbus.vcc == 33 && cardbus.max_vcc == 33 && b->bad_vcc_requests == 0, "CardBus vcc %u", cardbus.vcc);
    /* no configuration cycle reached the card before unreset_delay */
    CHECKF(cardbus.first_access_us && cardbus.first_access_us - cardbus.reset_release_us >= 100000,
           "first access %llu us after CRST#", (unsigned long long)(cardbus.first_access_us - cardbus.reset_release_us));
    CHECK(sim_pci_event_count == events + 1);
    struct sim_pci_event *e = &sim_pci_events[events % 32];
    CHECKF(e->added && e->bus == s.card_bus && e->devfn == 0 && e->vendor == 0x10ec && e->device == 0x8139 && e->irq == b->irq,
           "event bus %u devfn %u irq %u", e->bus, e->devfn, e->irq);
    /* BARs inside the bridge's windows; interrupt line = the bridge's */
    uint32_t io = cardbus.fn[0].cfg[4] & ~3u, mem = cardbus.fn[0].cfg[5] & ~0xfu;
    CHECKF(io >= s.win_start[0] && io + 255 <= s.win_end[1] && !(io & 0xff), "io BAR %x", io);
    CHECKF(mem >= s.win_start[2] && mem + 255 <= s.win_end[3] && !(mem & 0xff), "mem BAR %x", mem);
    CHECKF((cardbus.fn[0].cfg[15] & 0xff) == b->irq, "line %u", cardbus.fn[0].cfg[15] & 0xff);
    struct ciuki_pccard_socket *q = query_socket(sock);
    CHECK(q && (q->flags & (CIUKI_PCCARD_PRESENT | CIUKI_PCCARD_CARDBUS)) == (CIUKI_PCCARD_PRESENT | CIUKI_PCCARD_CARDBUS));
    CHECK(q && q->function_count == 1 && q->functions[0].manf_id == 0x10ec && q->functions[0].card_id == 0x8139 &&
          (q->functions[0].flags & CIUKI_PCCARD_FN_BOUND) && !strcmp(q->functions[0].driver, "sim-nic") &&
          q->functions[0].io_start[0] == io && q->functions[0].mem_start[0] == mem && q->card_bus == s.card_bus);
    /* Stop: the function's driver is told to stop before the card goes */
    CHECK(pccard_stop(sock) == 0);
    CHECK(sim_driver_stops == stops + 1);
    CHECK(sim_pci_event_count == events + 2 && !sim_pci_events[(events + 1) % 32].added);
    CHECK(cardbus.vcc == 0);
    q = query_socket(sock);
    CHECK(q && (q->flags & CIUKI_PCCARD_STOPPED) && q->function_count == 0);
    sim_remove(b);
    sim_sleep_ms(200);
    /* surprise removal of a CardBus card in use */
    make_cardbus();
    sim_insert(b, &cardbus);
    CHECK(wait_state(sock, T_SOCKET_PRESENT, T_SOCKET_PRESENT, 4000));
    sim_sleep_ms(100);
    stops = sim_driver_stops;
    sim_remove(b);
    CHECK(wait_state(sock, T_SOCKET_PRESENT | T_SOCKET_INUSE, 0, 4000));
    CHECK(sim_driver_stops == stops + 1);
    q = query_socket(sock);
    CHECK(q && (q->flags & CIUKI_PCCARD_SURPRISE) && !(q->flags & CIUKI_PCCARD_STOPPED));
}

static void body(void)
{
    test_start();
    test_cis_dumps();
    test_serial_dumps();
    test_fake_cis();
    test_voltage();
    test_cardbus(ti, ti_sock);       /* behind the bridge the firmware left unconfigured */
    test_cardbus(ricoh, ricoh_sock);
    CHECKF(sim_unhandled[11] == 0 && sim_unhandled[10] == 0, "unhandled interrupts %u/%u", sim_unhandled[11], sim_unhandled[10]);
}

int main(void)
{
    ti = sim_bridge(FAMILY_TI1450, 0, 0x50, 11);
    ti->serial_irq_ok = false;
    ricoh = sim_bridge(FAMILY_RICOH476, 0, 0x58, 10);
    ricoh->cfg[0x18] = 0; ricoh->cfg[0x19] = 5; ricoh->cfg[0x1a] = 5;
    sim_run(body);
    if (failures) { fprintf(stderr, "--- log ---\n"); sim_log_dump(); fprintf(stderr, "%d failure(s)\n", failures); return 1; }
    puts("PC Card / CardBus port: TI PCI1450 and Ricoh RL5C476 II models; CardBus bus numbers and windows of an "
         "unconfigured bridge; TI INTA route fixed by the upstream override; pcmciautils resources; detect, "
         "voltage sense, Vcc never above the key, reset timing; 16 linux-firmware CIS dumps (13 against their dump_cis text); replacement CIS through request_firmware; I/O, COR and IRQ through the shared chain; "
         "removal in use; CardBus enumeration, BARs in the windows, the bridge's line; Stop; hotplug records PASS");
    return 0;
}
