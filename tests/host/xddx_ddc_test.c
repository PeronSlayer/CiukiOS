/* Upstream X server DDC readers, EDID interpretation and fault model.
 * SPDX-License-Identifier: MIT */
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "xddx.h"
#include "xf86DDC.h"

static unsigned live, alloc_calls, fail_alloc;
static uint64_t time_us;
static bool frozen;
static bool enabled;
bool xddx_driver_i2c(void) { return true; }
bool xddx_driver_ddc(void) { return enabled; }
static void *allocate(void *ctx, size_t size)
{
    if (++alloc_calls == fail_alloc) return NULL;
    void *p = calloc(1, size);
    if (p) live++;
    return p;
}
static void release(void *ctx, void *p, size_t size)
{ assert(p && size && live); live--; free(p); }
static void delay(void *ctx, unsigned us)
{ assert(us && us < 10000); if (!frozen) time_us += us; }
static uint64_t now(void *ctx) { return time_us; }
static int map(void *ctx, enum xddx_map_kind kind, uint64_t phys, uint32_t size, void **out)
{ return -1; }
static void unmap(void *ctx, enum xddx_map_kind kind, void *p, uint32_t size) {}
static uint32_t reg_read(void *ctx, uint32_t at, unsigned width) { return 0; }
static void reg_write(void *ctx, uint32_t at, unsigned width, uint32_t v) {}
static uint8_t port_in(void *ctx, uint16_t port) { return 0; }
static void port_out(void *ctx, uint16_t port, uint8_t v) {}
static Bool probe(DriverPtr driver, int flags) { return TRUE; }
static int mode_valid(uint16_t dev, const struct xddx_layout *l, const struct xddx_mode *m, unsigned kb)
{ return 0; }
static int last_row(ScrnInfoPtr scrn) { return 0; }
static DriverRec driver = {.Probe = probe};
static const struct xddx_driver descriptor = {.driver = &driver, .mode_valid = mode_valid, .last_row = last_row};
static const struct xddx_services services = {
    .alloc = allocate, .free = release, .delay_us = delay, .now_us = now,
    .map = map, .unmap = unmap, .reg_read = reg_read, .reg_write = reg_write,
    .port_in = port_in, .port_out = port_out
};

static unsigned char raw[256 * 128];
static unsigned segment, stops, reads[256], segment_writes, samples, serial_at;
static int fail_block, corrupt_block;
static unsigned failures_left, fast_calls, slow_calls;
static bool absent, segment_absent, fail_segment, constant_signal;
static ScrnInfoRec screen;

static void checksum(unsigned char *p)
{
    unsigned sum = 0;
    p[127] = 0;
    for (unsigned i = 0; i < 127; i++) sum += p[i];
    p[127] = (unsigned char)(0u - sum);
}

static void data(unsigned extensions)
{
    memset(raw, 0, sizeof(raw));
    memset(raw + 1, 255, 6);
    raw[8] = 0x0d; raw[9] = 0x29; /* CII */
    raw[10] = 0x34; raw[11] = 0x12;
    raw[12] = 0x78; raw[13] = 0x56; raw[14] = 0x34; raw[15] = 0xf2;
    raw[16] = 20; raw[17] = 16;
    raw[18] = 1; raw[19] = 4;
    raw[21] = 40; raw[22] = 30; raw[23] = 120; raw[24] = 0xe2;
    raw[35] = 0x20;
    for (unsigned i = 38; i < 54; i++) raw[i] = 1;
    /* 1024x768, 65 MHz; independent of the upstream parser macros. */
    const unsigned char dtd[18] = {0x64, 0x19, 0, 0x40, 0x41, 0, 38, 0x30,
        24, 136, 0x36, 0, 44, 225, 0x10, 0, 0, 0x1e};
    memcpy(raw + 54, dtd, sizeof(dtd));
    raw[75] = 0xfd; raw[77] = 50; raw[78] = 75; raw[79] = 30; raw[80] = 85; raw[81] = 17;
    raw[93] = 0xfc; memcpy(raw + 95, "Ciuki monitor", 13);
    raw[126] = (unsigned char)extensions;
    checksum(raw);
    for (unsigned i = 1; i <= extensions; i++) {
        raw[i * 128] = 2; raw[i * 128 + 1] = 3; raw[i * 128 + 2] = 4;
        raw[i * 128 + 10] = (unsigned char)i;
        checksum(raw + i * 128);
    }
    memset(reads, 0, sizeof(reads));
    segment = stops = segment_writes = samples = serial_at = fast_calls = slow_calls = 0;
    fail_block = corrupt_block = -1;
    failures_left = 0;
    absent = segment_absent = fail_segment = constant_signal = false;
}

static void stop(I2CDevPtr dev) { stops++; segment = 0; }
static Bool address(I2CDevPtr dev, I2CSlaveAddr addr)
{ return !absent && addr == 0x60 && !segment_absent; }
static Bool transfer(I2CDevPtr dev, I2CByte *w, int nw, I2CByte *r, int nr)
{
    I2CBusPtr bus = dev->pI2CBus;
    assert(nw == 1 && w);
    if (dev->SlaveAddr == 0x60) {
        assert(!nr && !r);
        segment_writes++;
        segment = *w;
        bus->I2CStop(dev); /* upstream suppresses STOP during segment setup */
        return !fail_segment;
    }
    assert(dev->SlaveAddr == 0xa0 && nr == 128 && r && (*w == 0 || *w == 128));
    assert(dev->ByteTimeout == 2200 && dev->StartTimeout == 550 && dev->BitTimeout == 40);
    unsigned block = segment * 2 + (*w / 128);
    assert(block < 256);
    reads[block]++;
    bool fail = absent || ((int)block == fail_block && failures_left);
    if ((int)block == fail_block && failures_left) failures_left--;
    if (!fail) {
        memcpy(r, raw + block * 128, 128);
        if ((int)block == corrupt_block) r[127]++;
    }
    bus->I2CStop(dev);
    return !fail;
}
static I2CBusPtr bus_create(void)
{
    I2CBusPtr bus = xf86CreateI2CBusRec();
    assert(bus);
    bus->BusName = "EDID fixture"; bus->scrnIndex = 0;
    bus->I2CWriteRead = transfer; bus->I2CStop = stop; bus->I2CAddress = address;
    assert(xf86I2CBusInit(bus));
    return bus;
}
static void mon_free(xf86MonPtr m)
{ if (m) { xfree(m->rawData); xfree(m); } }
static void check_monitor(xf86MonPtr m)
{
    assert(m && !strcmp(m->vendor.name, "CII") && m->vendor.prod_id == 0x1234);
    assert(m->vendor.serial == 0xf2345678u && m->vendor.year == 2006 && m->ver.revision == 4);
    assert(m->features.gamma == (float)2.2 && m->features.hsize == 40 && m->features.vsize == 30);
    assert(m->det_mon[0].type == DT && m->det_mon[0].section.d_timings.clock == 65000000);
    assert(m->det_mon[0].section.d_timings.h_active == 1024 && m->det_mon[0].section.d_timings.v_active == 768);
    assert(m->det_mon[1].type == DS_RANGES && m->det_mon[1].section.ranges.max_clock == 170);
    assert(m->det_mon[2].type == DS_NAME && !strcmp((char *)m->det_mon[2].section.name, "Ciuki monitor"));
    assert(xf86PrintEDID(m) == m);
}

static void speed(ScrnInfoPtr s, xf86ddcSpeed v)
{ assert(s == &screen); if (v == DDC_FAST) fast_calls++; else slow_calls++; }
static unsigned bit(ScrnInfoPtr s)
{
    assert(s == &screen && ++samples < 10000);
    unsigned at = serial_at++ % (128 * 9), index = at / 9, phase = at % 9;
    return constant_signal ? 0 : phase == 8 ? 1 : (raw[index] >> (7 - phase)) & 1;
}

static void readers(struct xddx *p)
{
    data(3);
    I2CBusPtr bus = bus_create();
    assert(!xf86DoEDID_DDC2(-1, bus) && !xf86DoEDID_DDC2(XDDX_MAX_SCREENS, bus));
    assert(!xf86DoEDID_DDC2(0, NULL) && !xf86DoEDID_DDC1(0, speed, NULL));
    enabled = false;
    assert(!xf86LoadSubModule(&screen, "ddc"));
    assert(!xf86DoEDID_DDC2(0, bus) && !xf86DoEDID_DDC1(0, speed, bit));
    enabled = true;
    assert(xf86LoadSubModule(&screen, "ddc")); /* complete qualified native module */
    xf86MonPtr m = xf86DoEDID_DDC2(0, bus);
    check_monitor(m);
    assert(!memcmp(m->rawData, raw, 128) && m->no_sections == 3 && !m->flags);
    assert(reads[0] == 1 && !reads[1]); mon_free(m);
    m = xf86DoEEDID(0, bus, TRUE);
    check_monitor(m);
    assert(m->flags & MONITOR_EDID_COMPLETE_RAWDATA);
    assert(!memcmp(m->rawData, raw, 512) && reads[1] == 1 && reads[2] == 1 && reads[3] == 1);
    assert(segment_writes == 2 && bus->I2CStop == stop); mon_free(m);
    fail_block = 0; failures_left = 3;
    unsigned before = reads[0];
    m = xf86DoEDID_DDC2(0, bus); assert(m && reads[0] == before + 4); mon_free(m);
    absent = true; before = reads[0];
    assert(!xf86DoEDID_DDC2(0, bus) && reads[0] == before + 4); absent = false;
    corrupt_block = 0; before = reads[0];
    assert(!xf86DoEDID_DDC2(0, bus) && reads[0] == before + 4); corrupt_block = -1;
    raw[0] = 1; checksum(raw);
    assert(!xf86DoEDID_DDC2(0, bus)); raw[0] = 0; checksum(raw);
    raw[18] = 2; checksum(raw);
    assert(!xf86DoEDID_DDC2(0, bus)); raw[18] = 1; checksum(raw);
    fail_block = 1; failures_left = 4;
    assert(!xf86DoEEDID(0, bus, TRUE));
    fail_block = -1; fail_segment = true;
    assert(!xf86DoEEDID(0, bus, TRUE) && bus->I2CStop == stop); fail_segment = false;
    corrupt_block = 2;
    assert(!xf86DoEEDID(0, bus, TRUE) && bus->I2CStop == stop); corrupt_block = -1;
    const struct xddx_option opts[] = {{"NoDDC", "true"}, {"NoDDC1", "true"}, {"NoDDC2", "true"}};
    for (unsigned i = 0; i < 3; i++) {
        p->options = &opts[i]; p->option_count = 1;
        if (i != 1) assert(!xf86DoEDID_DDC2(0, bus));
        if (i != 2) assert(!xf86DoEDID_DDC1(0, speed, bit));
    }
    p->options = NULL; p->option_count = 0;
    for (unsigned rotation = 0; rotation < 9; rotation++) {
        samples = 0; serial_at = rotation;
        m = xf86DoEDID_DDC1(0, speed, bit);
        check_monitor(m); assert(!memcmp(m->rawData, raw, 128)); mon_free(m);
    }
    assert(fast_calls == 9 && slow_calls == 9);
    constant_signal = true; samples = 0;
    assert(!xf86DoEDID_DDC1(0, speed, bit) && samples < 60);
    constant_signal = false; raw[127]++; samples = 0;
    assert(!xf86DoEDID_DDC1(0, speed, bit) && samples < 4700 && fast_calls == slow_calls);
    raw[127]--; memset(raw, 0x55, 128); samples = 0;
    assert(!xf86DoEDID_DDC1(0, speed, bit));
    data(0); raw[0] = 1; checksum(raw); samples = 0;
    unsigned allocations = live;
    assert(!xf86DoEDID_DDC1(0, speed, bit) && live == allocations);
    xddx_free_owner(1);
    assert(!xf86I2CFindBus(0, "EDID fixture"));
    /* No segment pointer device: base/first extension still available, later
     * blocks fail rather than reading the wrong EEPROM segment. */
    data(3); segment_absent = true; bus = bus_create();
    assert(!xf86DoEEDID(0, bus, TRUE));
    xddx_free_owner(1);
    /* All 255 extensions; unsigned extension counts and bounded print loop. */
    data(255); bus = bus_create();
    m = xf86DoEEDID(0, bus, TRUE);
    assert(m && m->no_sections == 255 && !memcmp(m->rawData, raw, sizeof(raw)));
    assert(xf86PrintEDID(m) == m); mon_free(m);
    xddx_free_owner(1);
    puts("DDC: readers, framing, retries, segments, options, malformed data and arena cleanup PASS");
}

static uint64_t random_state = 0x92d68ca2;
static uint64_t random64(void)
{ random_state ^= random_state << 13; random_state ^= random_state >> 7; random_state ^= random_state << 17; return random_state; }
uint32_t ciuki_sf_to_single(uint64_t);
uint32_t ciuki_sf_single_div(uint32_t, uint32_t);
uint32_t ciuki_sf_single_mul(uint32_t, uint32_t);
uint32_t ciuki_sf_single_sub(uint32_t, uint32_t);
uint32_t ciuki_sf_single_add(uint32_t, uint32_t);
uint64_t xddx_rint_bits(uint64_t); /* newlib s_rint.c, tests/host/xddx_rint_bits.c */
DisplayModePtr xf86DDCGetModes(int, xf86MonPtr);
DisplayModePtr xf86GTFMode(int, int, float, int, int);
void xf86EdidMonitorSet(int, MonPtr, xf86MonPtr);
Bool xf86ModeIsReduced(const DisplayModeRec *);
Bool xf86ModesEqual(const DisplayModeRec *, const DisplayModeRec *);
static void check_rint(uint64_t u)
{
    double d; memcpy(&d, &u, sizeof(d));
    double rounded = nearbyint(d);
    uint64_t want; memcpy(&want, &rounded, sizeof(want));
    uint64_t got = xddx_rint_bits(u);
    assert(got == want || (isnan(d) && (got & 0x0008000000000000ull)));
}
static uint32_t float_bits(float f) { uint32_t u; memcpy(&u, &f, 4); return u; }
static bool float_nan(uint32_t u) { return (u & 0x7fffffff) > 0x7f800000; }
static void check_conversion(uint64_t u)
{
    volatile double d; memcpy((void *)&d, &u, 8);
    uint32_t got = ciuki_sf_to_single(u), want = float_bits((float)d);
    assert(got == want || (float_nan(got) && float_nan(want)));
}
static void arithmetic(void)
{
    const uint64_t edges[] = {0, 0x8000000000000000ull, 1, 0x7ff0000000000000ull,
        0xfff0000000000000ull, 0x7ff0000000000001ull, 0x7ff8000000000001ull,
        0x3ff0000010000000ull, 0x3ff0000030000000ull, 0x380fffffe0000000ull,
        0x3690000000000000ull, 0x47efffffe0000000ull, 0x47effffff0000000ull};
    for (unsigned i = 0; i < sizeof(edges) / sizeof(*edges); i++) {
        for (int delta = -2; delta <= 2; delta++) {
            check_conversion(edges[i] + (uint64_t)delta);
            check_rint(edges[i] + (uint64_t)delta);
        }
    }
    for (unsigned i = 0; i < 500000; i++) {
        check_conversion(random64());
        check_rint(random64());
        uint32_t a = (uint32_t)random64(), b = (uint32_t)random64();
        volatile float x, y; memcpy((void *)&x, &a, 4); memcpy((void *)&y, &b, 4);
        uint32_t want = float_bits(x / y), got = ciuki_sf_single_div(a, b);
        assert(want == got || (float_nan(want) && float_nan(got)));
        want = float_bits(x * y); got = ciuki_sf_single_mul(a, b);
        assert(want == got || (float_nan(want) && float_nan(got)));
        want = float_bits(x + y); got = ciuki_sf_single_add(a, b);
        assert(want == got || (float_nan(want) && float_nan(got)));
        want = float_bits(x - y); got = ciuki_sf_single_sub(a, b);
        assert(want == got || (float_nan(want) && float_nan(got)));
    }
    for (int twice = -257; twice <= 257; twice++) {
        double d = twice / 2.0; uint64_t u; memcpy(&u, &d, 8); check_rint(u);
    }
    puts("DDC: soft binary32 narrowing/division/multiply/subtract differential and edge tests PASS");
}

static void interpretation(void)
{
    data(1);
    xf86MonPtr m = xf86InterpretEDID(0, raw);
    check_monitor(m); assert(!xf86MonitorIsHDMI(m));
    m->flags = MONITOR_EDID_COMPLETE_RAWDATA;
    raw[130] = 8; raw[132] = 0x63; raw[133] = 3; raw[134] = 12; raw[135] = 0;
    assert(xf86MonitorIsHDMI(m));
    raw[132] = 0x62; assert(!xf86MonitorIsHDMI(m));
    raw[132] = 0x63; raw[130] = 6; assert(!xf86MonitorIsHDMI(m));
    raw[130] = 255; assert(!xf86MonitorIsHDMI(m));
    xfree(m);
    data(0); raw[21] = 16; raw[22] = 9; raw[67] = 169; raw[81] = 6; checksum(raw);
    m = xf86InterpretEDID(0, raw);
    assert(m && m->det_mon[1].section.ranges.max_clock == 65);
    xfree(m);
    /* The clock fix returns immediately upstream; exercise the aspect fix
     * separately once the range no longer needs correction. */
    raw[81] = 17; checksum(raw);
    m = xf86InterpretEDID(0, raw);
    assert(m && m->features.hsize == 30 && m->features.vsize == 17);
    xfree(m);
    for (unsigned i = 0; i < 20000; i++) {
        data(0);
        for (unsigned j = 8; j < 126; j++) raw[j] = (unsigned char)random64();
        raw[18] = 1; raw[19] = (unsigned char)(i % 5); checksum(raw);
        m = xf86InterpretEDID(0, raw);
        assert(m && xf86PrintEDID(m) == m);
        xfree(m);
    }
    assert(!xf86InterpretEDID(0, NULL));
    puts("DDC: EDID fields, hostile CEA bounds and 20000 randomized descriptors PASS");
}

static void allocation_cuts(struct xddx *p)
{
    /* A fresh registry for every cut: no previously registered device masks
     * allocation failures in the normal or complete read paths. */
    for (unsigned path = 0; path < 3; path++) {
        bool reached_success = false;
        for (unsigned cut = 1; cut < 24; cut++) {
            data(3);
            I2CBusPtr bus = bus_create();
            unsigned before = live;
            unsigned base = alloc_calls;
            fail_alloc = base + cut;
            xf86MonPtr m = path == 0 ? xf86DoEDID_DDC1(0, speed, bit) : xf86DoEEDID(0, bus, path == 2);
            reached_success = alloc_calls < fail_alloc;
            fail_alloc = 0;
            if (reached_success) assert(m);
            mon_free(m);
            unsigned devices = 0;
            for (I2CDevPtr dev = bus->FirstDev; dev; dev = dev->NextDev) devices++;
            assert(live == before + devices);
            assert(bus->I2CStop == stop && fast_calls == slow_calls);
            xddx_free_owner(1);
            assert(!xf86I2CFindBus(0, "EDID fixture"));
            if (reached_success) break;
        }
        assert(reached_success);
    }
    puts("DDC: allocation cuts, failure cleanup, callback restoration and retry PASS");
}

static unsigned mode_count(DisplayModePtr modes)
{
    unsigned n = 0;
    for (DisplayModePtr m = modes, prev = NULL; m; prev = m, m = m->next) {
        assert(++n < 1024 && m->prev == prev && m->name);
        assert(m->HDisplay > 0 && m->VDisplay > 0 && m->Clock > 0);
    }
    return n;
}
static void monitor_policy(struct xddx *p)
{
    data(0);
    xf86MonPtr ddc = xf86InterpretEDID(0, raw);
    assert(ddc);
    unsigned before = live;
    MonRec monitor = {0};
    xf86EdidMonitorSet(0, &monitor, ddc);
    assert(monitor.DDC == ddc && monitor.widthmm == 400 && monitor.heightmm == 300);
    assert(monitor.nHsync == 1 && monitor.hsync[0].lo == 30 && monitor.hsync[0].hi == 85);
    assert(monitor.nVrefresh == 1 && monitor.vrefresh[0].lo == 50 && monitor.vrefresh[0].hi == 75);
    assert(monitor.maxPixClock == 170000 && mode_count(monitor.Modes) == 2);
    assert(monitor.Modes->Clock == 65000 && monitor.Modes->HTotal == 1344);
    assert(monitor.Modes->type & M_T_PREFERRED);
    assert(!strcmp(monitor.Modes->name, "1024x768") && monitor.Last->HDisplay == 640);
    xddx_edid_modes_free(monitor.Modes); assert(live == before);

    /* Config policy and an existing non-arena mode must survive failures. */
    DisplayModeRec old = {.name = "configured"};
    MonRec config = {.widthmm = 1, .heightmm = 2, .nHsync = 1, .hsync = {{.lo = 10, .hi = 11}},
        .nVrefresh = 1, .vrefresh = {{.lo = 12, .hi = 13}}, .maxPixClock = 140000,
        .Modes = &old, .Last = &old};
    monitor = config;
    xf86EdidMonitorSet(0, &monitor, ddc);
    assert(monitor.widthmm == 1 && monitor.heightmm == 2 && monitor.hsync[0].hi == 11);
    assert(monitor.vrefresh[0].hi == 13 && monitor.maxPixClock == 140000);
    assert(monitor.Modes == &old && monitor.Last && old.next->prev == &old);
    DisplayModePtr appended = old.next; appended->prev = NULL; old.next = NULL;
    xddx_edid_modes_free(appended); assert(live == before);
    bool success = false;
    for (unsigned cut = 1; cut < 40; cut++) {
        monitor = config;
        fail_alloc = alloc_calls + cut;
        xf86EdidMonitorSet(0, &monitor, ddc);
        success = alloc_calls < fail_alloc;
        fail_alloc = 0;
        if (success) {
            assert(old.next);
            appended = old.next; appended->prev = NULL; old.next = NULL;
            xddx_edid_modes_free(appended);
        } else assert(!memcmp(&monitor, &config, sizeof(config)) && !old.next);
        assert(live == before && p->alloc_owner == 1);
        if (success) break;
    }
    assert(success);
    /* No range descriptor: derive ranges from the generated modes. */
    ddc->det_mon[1].type = 0xff;
    monitor = (MonRec){0};
    xf86EdidMonitorSet(0, &monitor, ddc);
    assert(monitor.nHsync == 1 && monitor.nVrefresh == 1);
    assert(monitor.hsync[0].lo > 30 && monitor.hsync[0].hi < 50);
    assert(monitor.vrefresh[0].lo > 59 && monitor.vrefresh[0].hi < 61);
    xddx_edid_modes_free(monitor.Modes); assert(live == before);
    monitor = config; monitor.nHsync = MAX_HSYNC + 1;
    MonRec snapshot = monitor;
    xf86EdidMonitorSet(0, &monitor, ddc);
    assert(!memcmp(&monitor, &snapshot, sizeof(monitor)));
    xf86EdidMonitorSet(-1, &monitor, ddc);
    xf86EdidMonitorSet(0, NULL, ddc);
    xf86EdidMonitorSet(0, &monitor, NULL);
    ScrnInfoRec second = {.scrnIndex = 1};
    xf86Screens[1] = &second;
    monitor = (MonRec){0};
    xf86EdidMonitorSet(1, &monitor, ddc);
    assert(monitor.Modes && p->alloc_owner == 1);
    for (DisplayModePtr it = monitor.Modes; it; it = it->next) {
        assert(xddx_allocation_owned_by(it, 2) && xddx_allocation_owned_by(it->name, 2));
    }
    xddx_free_owner(2); xf86Screens[1] = NULL;
    assert(live == before);
    xfree(ddc); /* raw is caller-owned */

    /* Pin actual standard timing algorithms and DMT/RB selection. */
    DisplayModePtr m = FindDMTMode(1024, 768, 60, FALSE);
    assert(m && m->Clock == 65000 && m->HSyncStart == 1048 && m->VSyncStart == 771);
    xf86DeleteMode(&m, m); assert(!m);
    m = FindDMTMode(1920, 1200, 60, TRUE);
    assert(m && m->Clock == 154000 && xf86ModeIsReduced(m)); xf86DeleteMode(&m, m);
    m = FindDMTMode(1920, 1200, 60, FALSE);
    assert(m && m->Clock == 193250 && !xf86ModeIsReduced(m)); xf86DeleteMode(&m, m);
    m = xf86CVTMode(1024, 768, 60, FALSE, FALSE);
    assert(m && m->Clock == 63500 && m->HTotal == 1328 && m->VTotal == 798);
    xf86DeleteMode(&m, m);
    m = xf86GTFMode(1024, 768, 60, FALSE, FALSE);
    assert(m && m->Clock == 64108 && m->HTotal == 1344 && m->VTotal == 795);
    xf86DeleteMode(&m, m);
    xf86Monitor fixture = {0};
    for (unsigned i = 0; i < 4; i++) fixture.det_mon[i].type = 0xff;
    /* The final descriptor has five standard timings, unlike the base's
     * eight. ASan checks that the parser never reads into flags/rawData. */
    fixture.det_mon[3].type = DS_STD_TIMINGS;
    const struct std_timings standards[5] = {
        {.hsize = 640, .vsize = 480, .refresh = 60},
        {.hsize = 800, .vsize = 600, .refresh = 60},
        {.hsize = 1024, .vsize = 768, .refresh = 60},
        {.hsize = 1280, .vsize = 1024, .refresh = 60},
        {.hsize = 1600, .vsize = 1200, .refresh = 60},
    };
    memcpy(fixture.det_mon[3].section.std_t, standards, sizeof(standards));
    m = xf86DDCGetModes(0, &fixture);
    assert(mode_count(m) == 5); xddx_edid_modes_free(m);
    fixture.det_mon[3].type = DS_CVT;
    memset(&fixture.det_mon[3].section, 0, sizeof(fixture.det_mon[3].section));
    fixture.det_mon[3].section.cvt[0].width = 1024;
    fixture.det_mon[3].section.cvt[0].height = 768;
    fixture.det_mon[3].section.cvt[0].rates = 0x1f;
    m = xf86DDCGetModes(0, &fixture);
    assert(mode_count(m) == 5); xddx_edid_modes_free(m);
    fixture.det_mon[3].type = DS_EST_III;
    memset(&fixture.det_mon[3].section, 0, sizeof(fixture.det_mon[3].section));
    fixture.det_mon[3].section.est_iii[0] = 1; /* valid low bit omitted upstream */
    m = xf86DDCGetModes(0, &fixture);
    assert(mode_count(m) == 1 && m->HDisplay == 1152); xddx_edid_modes_free(m);
    fixture.det_mon[3].section.est_iii[0] = 0;
    fixture.det_mon[3].section.est_iii[5] = 0xf; /* reserved bits */
    assert(!xf86DDCGetModes(0, &fixture));
    memset(fixture.det_mon[3].section.est_iii, 255, 6);
    m = xf86DDCGetModes(0, &fixture);
    unsigned count = mode_count(m); assert(count >= 30 && count <= 44);
    xddx_edid_modes_free(m);
    fixture.det_mon[3].type = 0xff;
    fixture.timings2[0] = (struct std_timings){.hsize = 1152, .vsize = 720, .refresh = 60};
    fixture.ver.revision = 1;
    assert(!xf86DDCGetModes(0, &fixture)); /* pre-GTF sink: no invented mode */
    fixture.ver.revision = 2;
    m = xf86DDCGetModes(0, &fixture);
    DisplayModePtr expected = xf86GTFMode(1152, 720, 60, 0, 0);
    assert(mode_count(m) == 1 && xf86ModesEqual(m, expected));
    xddx_edid_modes_free(m); xf86DeleteMode(&expected, expected);
    fixture.ver.revision = 4; fixture.features.msc = 1;
    m = xf86DDCGetModes(0, &fixture); expected = xf86CVTMode(1152, 720, 60, 0, 0);
    assert(mode_count(m) == 1 && xf86ModesEqual(m, expected));
    xddx_edid_modes_free(m); xf86DeleteMode(&expected, expected);
    fixture.timings2[0].hsize = 1360; fixture.timings2[0].vsize = 765;
    m = xf86DDCGetModes(0, &fixture);
    assert(m && m->HDisplay == 1366 && m->VDisplay == 768); xddx_edid_modes_free(m);
    fixture.timings2[0] = (struct std_timings){0};
    memcpy(fixture.vendor.name, "MAX", 4); fixture.vendor.prod_id = 1516;
    fixture.timings1.t1 = 0x21; fixture.timings1.t2 = 0x40;
    m = xf86DDCGetModes(0, &fixture);
    unsigned preferred = 0;
    for (DisplayModePtr it = m; it; it = it->next) if (it->type & M_T_PREFERRED) {
        preferred++; assert(it->HDisplay == 800 && it->Clock == 40000);
    }
    assert(preferred == 1); xddx_edid_modes_free(m);
    memcpy(fixture.vendor.name, "FCM", 4); fixture.vendor.prod_id = 13600;
    m = xf86DDCGetModes(0, &fixture); preferred = 0;
    for (DisplayModePtr it = m; it; it = it->next) if (it->type & M_T_PREFERRED) {
        preferred++; assert(it->HDisplay == 800 && it->Clock == 49500);
    }
    assert(preferred == 1); xddx_edid_modes_free(m);
    memset(&fixture.timings1, 0, sizeof(fixture.timings1));
    fixture.det_mon[0].type = DT;
    struct detailed_timings *dt = &fixture.det_mon[0].section.d_timings;
    *dt = (struct detailed_timings){.h_active = 1920, .v_active = 540, .clock = 74250000,
        .h_blanking = 280, .h_sync_off = 88, .h_sync_width = 44, .v_blanking = 22,
        .v_sync_off = 2, .v_sync_width = 5, .sync = 3, .interlaced = 1};
    m = xf86DDCGetModes(0, &fixture);
    assert(m && m->VDisplay == 1080 && m->VTotal == 1125 && (m->Flags & V_INTERLACE));
    xddx_edid_modes_free(m);
    dt->stereo = 1; assert(!xf86DDCGetModes(0, &fixture)); dt->stereo = 0;
    dt->h_sync_width = 1000; assert(!xf86DDCGetModes(0, &fixture));
    puts("DDC monitor: full descriptor families, reserved bounds, standard revisions, quirks and interlace PASS");
    puts("DDC monitor: modes, physical size, ranges, config precedence, allocation rollback, DMT/CVT/GTF PASS");
}

static void ddc_properties(struct xddx *p)
{
    data(3);
    unsigned char *copy = xddx_alloc(512, 0);
    assert(copy); memcpy(copy, raw, 512);
    xf86MonPtr ddc = xf86InterpretEDID(0, copy);
    assert(ddc);
    MonRec monitor = {0};
    screen.monitor = &monitor;
    Atom edid1 = MakeAtom("XFree86_DDC_EDID1_RAWDATA", 25, TRUE);
    Atom edid2 = MakeAtom("XFree86_DDC_EDID2_RAWDATA", 25, TRUE);
    assert(edid1 && edid2);
    assert(xf86SetDDCproperties(&screen, ddc));
    Atom type; int format; unsigned long length;
    const void *old = xddx_root_property(0, edid1, &type, &format, &length);
    assert(old && type == 19 && format == 8 && length == 128 && !memcmp(old, raw, 128));
    assert(monitor.DDC == ddc && mode_count(monitor.Modes) == 2);
    xddx_edid_modes_free(monitor.Modes); monitor = (MonRec){0};
    ddc->flags = MONITOR_EDID_COMPLETE_RAWDATA;
    assert(xf86SetDDCproperties(&screen, ddc));
    old = xddx_root_property(0, edid1, NULL, NULL, &length);
    assert(length == 512 && !memcmp(old, raw, 512));
    xddx_edid_modes_free(monitor.Modes); monitor = (MonRec){0};
    /* Truncated complete raw data fails before a copy or state change. */
    ddc->no_sections = 4;
    assert(!xf86SetDDCproperties(&screen, ddc));
    assert(xddx_root_property(0, edid1, NULL, NULL, NULL) == old && !monitor.Modes);
    ddc->no_sections = 3;
    enabled = false; assert(!xf86SetDDCproperties(&screen, ddc)); enabled = true;
    assert(!xf86SetDDCproperties(NULL, ddc) && !xf86SetDDCproperties(&screen, NULL));
    ScrnInfoRec foreign = screen;
    assert(!xf86SetDDCproperties(&foreign, ddc));
    /* EDID2 bad total checksum but valid EDID1 checksum stages both names. */
    ddc->flags = 0; ddc->ver.version = 2; copy[128] = 1;
    unsigned before = live;
    bool success = false;
    for (unsigned cut = 1; cut < 64; cut++) {
        MonRec snapshot = monitor;
        fail_alloc = alloc_calls + cut;
        Bool result = xf86SetDDCproperties(&screen, ddc);
        success = alloc_calls < fail_alloc;
        fail_alloc = 0;
        if (!success) {
            assert(!result && !memcmp(&monitor, &snapshot, sizeof(monitor)));
            assert(xddx_root_property(0, edid1, NULL, NULL, NULL) == old);
            assert(!xddx_root_property(0, edid2, NULL, NULL, NULL));
            assert(live == before && p->alloc_owner == 1);
        } else {
            assert(result && mode_count(monitor.Modes) == 2);
            assert(xddx_root_property(0, edid1, NULL, NULL, &length) && length == 128);
            assert(xddx_root_property(0, edid2, NULL, NULL, &length) && length == 256);
            break;
        }
    }
    assert(success);
    xddx_edid_modes_free(monitor.Modes); monitor = (MonRec){0};
    /* DisplayID remains upstream's explicit no-op, without EDID-only reads. */
    ddc->flags = MONITOR_DISPLAYID;
    assert(xf86SetDDCproperties(&screen, ddc) && !monitor.DDC && !monitor.Modes);
    xddx_properties_forget_screen(0);
    mon_free(ddc); screen.monitor = NULL;
    puts("DDC properties: EDID1/2, extension capacity, opt-in, atomic replacement/allocation cuts and DisplayID PASS");
}

/* The pre-round-4 DJB hash mapped these distinct names to one token. */
static unsigned old_atom_hash(const char *name)
{
    unsigned h = 5381;
    while (*name) h = h * 33 + (unsigned char)*name++;
    return h | 0x10000u;
}
static void properties(struct xddx *p)
{
    assert(old_atom_hash("Aa") == old_atom_hash("B@"));
    unsigned before = live;
    assert(!MakeAtom("missing", 7, FALSE) && live == before);
    assert(!MakeAtom(NULL, 0, TRUE));
    assert(!MakeAtom("x", 4097, TRUE)); /* reject before reading */
    assert(MakeAtom("INTEGER", 7, FALSE) == 19);
    assert(MakeAtom("WM_TRANSIENT_FOR", 16, FALSE) == 68);
    assert(!ValidAtom(0) && !NameForAtom(0) && !NameForAtom(0xffffffffu));
    fail_alloc = alloc_calls + 1;
    assert(!MakeAtom("Aa", 2, TRUE) && live == before && p->alloc_owner == 1);
    fail_alloc = 0;
    Atom a = MakeAtom("Aa", 2, TRUE), b = MakeAtom("B@", 2, TRUE);
    assert(a > 68 && b == a + 1);
    assert(!strcmp(NameForAtom(a), "Aa") && !strcmp(NameForAtom(19), "INTEGER"));
    assert(MakeAtom("Aa suffix", 2, FALSE) == a);
    assert(MakeAtom("Aa", 1, TRUE) != a && ValidAtom(b));
    Atom type; int format; unsigned long length;
    void *v = xddx_alloc(128, 1);
    assert(v);
    memset(v, 0x42, 128);
    void *batch_value = xddx_alloc(4, 1);
    assert(batch_value);
    const struct xddx_property_update batch[2] = {{a, 19, 8, 128, v}, {b, 19, 8, 4, batch_value}};
    before = live;
    fail_alloc = alloc_calls + 2; /* second node: first must be rolled back */
    assert(xddx_root_properties_set(0, batch, 2) == BadAlloc);
    fail_alloc = 0;
    assert(live == before && !xddx_root_property(0, a, NULL, NULL, NULL));
    assert(!xddx_root_property(0, b, NULL, NULL, NULL) && xddx_allocation_owned_by(v, 1));
    assert(xddx_root_properties_set(0, NULL, 1) == BadValue);
    assert(xddx_root_properties_set(0, batch, 3) == BadValue);
    xfree(batch_value);
    assert(xf86RegisterRootWindowProperty(-1, a, 19, 8, 128, v) == BadMatch);
    assert(xf86RegisterRootWindowProperty(XDDX_MAX_SCREENS, a, 19, 8, 128, v) == BadMatch);
    assert(xf86RegisterRootWindowProperty(0, 0, 19, 8, 128, v) == 5);
    assert(xf86RegisterRootWindowProperty(0, a, 0, 8, 128, v) == 5);
    assert(xf86RegisterRootWindowProperty(0, a, 19, 7, 128, v) == BadValue);
    assert(xf86RegisterRootWindowProperty(0, a, 19, 32, ~0ul, v) == BadValue);
    assert(xf86RegisterRootWindowProperty(0, a, 19, 8, 129, v) == BadMatch);
    assert(xf86RegisterRootWindowProperty(0, a, 19, 8, 1, NULL) == BadMatch);
    assert(xf86RegisterRootWindowProperty(0, a, 19, 8, 1, raw) == BadMatch);
    before = live;
    fail_alloc = alloc_calls + 1;
    assert(xf86RegisterRootWindowProperty(0, a, 19, 8, 128, v) == BadAlloc);
    assert(live == before && !xddx_root_property(0, a, NULL, NULL, NULL));
    assert(xddx_allocation_owned_by(v, 1));
    fail_alloc = 0;
    assert(!xf86RegisterRootWindowProperty(0, a, 19, 8, 128, v));
    assert(xddx_root_property(0, a, &type, &format, &length) == v);
    assert(type == 19 && format == 8 && length == 128 && ((unsigned char *)v)[127] == 0x42);
    assert(!xf86RegisterRootWindowProperty(0, a, 19, 16, 64, v)); /* same allocation */
    assert(xf86RegisterRootWindowProperty(0, b, 19, 8, 128, v) == BadMatch);
    /* Invalid replacement preserves the old value/metadata. */
    assert(xf86RegisterRootWindowProperty(0, a, 19, 8, 129, v) == BadMatch);
    assert(xddx_root_property(0, a, &type, &format, &length) == v && format == 16 && length == 64);
    ScrnInfoRec second = {.scrnIndex = 1};
    xf86Screens[1] = &second;
    assert(xf86RegisterRootWindowProperty(1, a, 19, 8, 128, v) == BadMatch);
    p->alloc_owner = 0;
    void *replacement = xddx_alloc(4, 1);
    assert(replacement && xddx_allocation_owned_by(replacement, 0));
    before = live;
    assert(!xf86RegisterRootWindowProperty(0, a, 19, 32, 1, replacement));
    assert(live == before - 1 && p->alloc_owner == 0 && xddx_allocation_owned_by(replacement, 1));
    void *independent = xddx_alloc(4, 1);
    assert(!xf86RegisterRootWindowProperty(1, a, 19, 8, 4, independent));
    assert(xddx_allocation_owned_by(independent, 2));
    xddx_free_owner(1);
    assert(!xddx_root_property(0, a, NULL, NULL, NULL));
    assert(MakeAtom("Aa", 2, FALSE) == a); /* atoms survive eviction */
    assert(xddx_root_property(1, a, NULL, NULL, NULL) == independent);
    assert(!xf86RegisterRootWindowProperty(1, a, 19, 8, 0, NULL));
    assert(!xddx_allocation_bytes(independent));
    assert(xf86RegisterRootWindowProperty(1, b, 19, 8, 0, NULL) == Success);
    xddx_forget_screen(1);
    assert(!p->properties[1]);
    assert(xf86RegisterRootWindowProperty(1, a, 19, 8, 0, NULL) == BadMatch);
    /* Bound exhaustion without token reuse or a partial insertion. */
    for (unsigned i = p->atom_count; i < 1024; i++) {
        char name[32]; int n = snprintf(name, sizeof(name), "fixture_%u", i);
        assert(n > 0 && MakeAtom(name, (unsigned)n, TRUE));
    }
    before = live;
    assert(!MakeAtom("over_limit", 10, TRUE) && live == before);
    assert(MakeAtom("Aa", 2, TRUE) == a);
    xddx_free_owner(2);
    p->alloc_owner = 1;
    puts("DDC prerequisite: atoms, pending properties, faults, eviction and ownership PASS");
}

int main(void)
{
    arithmetic();
    const struct xddx_pci pci = {0};
    for (unsigned cycle = 0; cycle < 3; cycle++) {
        struct xddx *p = NULL;
        assert(!xddx_open(&descriptor, &pci, &services, NULL, 0, &p));
        p->alloc_owner = 1; screen.scrnIndex = 0; xf86Screens[0] = &screen;
        enabled = true;
        readers(p); interpretation(); allocation_cuts(p); monitor_policy(p); ddc_properties(p); properties(p);
        xf86Screens[0] = NULL;
        xddx_destroy(p);
        assert(!live && !xddx_current);
    }
    puts("DDC: three server lifecycles, balanced allocations PASS");
    return 0;
}
