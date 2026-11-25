/* Upstream X server I2C, exercised through its actual bit callbacks.
 * SPDX-License-Identifier: MIT */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "xddx.h"
#include "xf86i2c.h"

static unsigned live, alloc_calls, fail_alloc, delays;
static uint64_t time_us;
static bool frozen;
static bool enabled;
bool xddx_native_i2c_enabled(void) { return enabled; }
static void *allocate(void *ctx, unsigned long size)
{
    if (++alloc_calls == fail_alloc) return NULL;
    void *p = calloc(1, size);
    if (p) live++;
    return p;
}
static void release(void *ctx, void *p, unsigned long size)
{ assert(p && size && live); live--; free(p); }
static void delay(void *ctx, unsigned us)
{ assert(us && us < 10000); delays++; if (!frozen) time_us += us; }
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

struct wire {
    int scl, sda, slave;
    bool active, sampled, read, stuck;
    unsigned bit, shift, segment_bytes, received_count, read_count, ack_count, starts, stops, gets;
    unsigned stretch, stretch_left, nack_at, stuck_after;
    unsigned char received[32], data[16], acks[16];
};
static void put_bits(I2CBusPtr bus, int scl, int sda)
{
    struct wire *w = bus->DriverPrivate.ptr;
    if (w->scl && scl && w->sda != sda) {
        if (!sda) { w->starts++; w->active = true; w->bit = 0; w->shift = 0; w->segment_bytes = 0; w->read = false; }
        else { w->stops++; w->active = false; }
        w->sampled = false;
    } else if (w->active && !w->scl && scl) {
        w->sampled = true;
        w->stretch_left = w->stretch;
        if (w->read) {
            if (w->bit < 8) {
                assert(w->read_count < sizeof(w->data));
                w->slave = (w->data[w->read_count] >> (7 - w->bit)) & 1;
            } else {
                assert(w->ack_count < sizeof(w->acks));
                w->acks[w->ack_count++] = (unsigned char)sda;
                w->slave = 1;
            }
        } else if (w->bit < 8) {
            w->shift = (w->shift << 1) | (unsigned)sda;
            w->slave = sda;
            if (w->bit == 7) {
                assert(w->received_count < sizeof(w->received));
                w->received[w->received_count++] = (unsigned char)w->shift;
                w->segment_bytes++;
            }
        } else w->slave = w->nack_at == w->received_count;
    } else if (w->active && w->scl && !scl && w->sampled) {
        w->sampled = false;
        if (++w->bit == 9) {
            w->bit = 0;
            if (w->read) w->read_count++;
            else if (w->segment_bytes == 1 && w->shift == 0xa1) w->read = true;
            w->shift = 0;
        }
    }
    w->scl = scl; w->sda = sda;
}
static void get_bits(I2CBusPtr bus, int *scl, int *sda)
{
    struct wire *w = bus->DriverPrivate.ptr;
    assert(++w->gets < 10000); /* A missing countdown would fail locally. */
    *scl = w->stuck || w->stretch_left || (w->stuck_after && w->received_count >= w->stuck_after) ? 0 : w->scl;
    if (w->stretch_left) w->stretch_left--;
    *sda = w->slave;
}
static I2CBusPtr make_bus(int index, const char *name, struct wire *w)
{
    I2CBusPtr b = xf86CreateI2CBusRec(); assert(b);
    b->BusName = (char *)name; b->scrnIndex = index;
    b->I2CPutBits = put_bits; b->I2CGetBits = get_bits; b->DriverPrivate.ptr = w;
    assert(xf86I2CBusInit(b));
    return b;
}
static void reset_wire(struct wire *w)
{ memset(w, 0, sizeof(*w)); w->scl = w->sda = w->slave = 1; }
static void protocol(void)
{
    struct wire w; reset_wire(&w);
    I2CBusPtr b = make_bus(0, "pins", &w);
    I2CDevPtr d = xf86CreateI2CDevRec(); assert(d);
    d->DevName = "monitor"; d->SlaveAddr = 0xa0; d->pI2CBus = b;
    assert(xf86I2CDevInit(d));
    assert(xf86I2CFindDev(b, 0xa0) == d && !xf86I2CFindDev(b, 0xa2));
    I2CByte offset = 0, bytes[2] = {0};
    for (unsigned clock = 0; clock < 2; clock++) {
        frozen = clock != 0;
        for (unsigned stretch = 0; stretch < 2; stretch++) {
            reset_wire(&w); w.data[0] = 0x95; w.data[1] = 0x6a; w.stretch = stretch;
            unsigned before = delays; uint64_t start = time_us;
            assert(xf86I2CWriteRead(d, &offset, 1, bytes, 2));
            assert(bytes[0] == 0x95 && bytes[1] == 0x6a);
            assert(w.received_count == 3 && !memcmp(w.received, "\xa0\x00\xa1", 3));
            assert(w.starts == 2 && w.stops == 1 && !w.active);
            assert(w.ack_count == 2 && w.acks[0] == 0 && w.acks[1] == 1);
            assert(delays > before && (frozen ? time_us == start : time_us > start));
        }
        for (unsigned nack = 1; nack <= 3; nack++) {
            reset_wire(&w); w.nack_at = nack;
            assert(!xf86I2CWriteRead(d, &offset, 1, bytes, 2));
            assert(!w.active && w.stops >= 1 && w.gets < 200);
            assert(w.received_count == nack);
        }
        reset_wire(&w); w.stuck = true;
        assert(!xf86I2CWriteRead(d, &offset, 1, bytes, 2));
        /* A failed clock raise emits no START, hence no STOP is owed. */
        assert(w.gets && w.gets < 10 && !w.starts && !w.stops && !w.active);
        reset_wire(&w); w.stuck_after = 1;
        assert(!xf86I2CWriteRead(d, &offset, 1, bytes, 2));
        assert(w.starts == 1 && w.stops == 1 && !w.active && w.gets < 100);
    }
    frozen = false;
    xf86DestroyI2CBusRec(b, TRUE, TRUE);
    assert(!xf86I2CFindBus(0, "pins"));
    puts("I2C: upstream bytes, repeated start, final NACK, stop, NACK failures, stretched/stuck SCL, moving/frozen clock PASS");
}
static void lifecycle(struct xddx *p)
{
    struct wire w; reset_wire(&w);
    p->alloc_owner = 1;
    assert(!xf86I2CBusInit(NULL));
    I2CBusPtr invalid = xf86CreateI2CBusRec(); assert(invalid);
    invalid->BusName = "invalid"; invalid->scrnIndex = 0;
    assert(!xf86I2CBusInit(invalid) && !xf86I2CBusInit(invalid));
    assert(!xf86I2CFindBus(0, "invalid"));
    xfree(invalid);
    fail_alloc = alloc_calls + 1;
    assert(!xf86CreateI2CBusRec()); fail_alloc = 0;
    fail_alloc = alloc_calls + 1;
    assert(!xf86CreateI2CDevRec()); fail_alloc = 0;
    I2CBusPtr a = make_bus(0, "same", &w);
    I2CBusPtr aux = make_bus(0, "aux", &w);
    p->alloc_owner = 2;
    I2CBusPtr b = make_bus(1, "same", &w);
    b->RiseFallTime = 0;
    xf86DestroyI2CBusRec(b, FALSE, TRUE);
    assert(xf86I2CBusInit(b) && b->RiseFallTime > 0);
    I2CBusPtr duplicate = xf86CreateI2CBusRec(); assert(duplicate);
    duplicate->BusName = "same"; duplicate->scrnIndex = 1;
    assert(!xf86I2CBusInit(duplicate)); xfree(duplicate);
    assert(xf86I2CFindBus(0, "same") == a && xf86I2CFindBus(1, "same") == b);
    I2CBusPtr *list = NULL;
    assert(xf86I2CGetScreenBuses(0, &list) == 2 && list[0] == aux && list[1] == a); xfree(list);
    assert(xf86I2CGetScreenBuses(1, NULL) == 1);
    fail_alloc = alloc_calls + 1;
    assert(xf86I2CGetScreenBuses(0, &list) == -1 && !list); fail_alloc = 0;
    unsigned before = live;
    fail_alloc = alloc_calls + 2;
    assert(xf86I2CGetScreenBuses(0, &list) == -1 && !list && live == before); fail_alloc = 0;
    I2CDevPtr d = xf86CreateI2CDevRec(); assert(d);
    d->DevName = "device"; d->pI2CBus = b; d->SlaveAddr = 0xa0;
    assert(xf86I2CDevInit(d));
    I2CDevRec odd = {.pI2CBus = b, .SlaveAddr = 0xa1};
    assert(!xf86I2CDevInit(&odd));
    odd.SlaveAddr = 0xa0; assert(!xf86I2CDevInit(&odd));
    xddx_free_owner(1);
    assert(!xf86I2CFindBus(0, "same") && xf86I2CFindBus(1, "same") == b);
    xddx_free_owner(2);
    assert(xf86I2CGetScreenBuses(1, &list) == 0 && !list);
    p->alloc_owner = 1;
    (void)make_bus(0, "same", &w); /* Reuse an evicted screen index/name. */
    I2CBusRec global = {.BusName = "global", .scrnIndex = -1,
        .I2CPutBits = put_bits, .I2CGetBits = get_bits};
    assert(xf86I2CBusInit(&global));
    /* A global/static bus can contain a device from an evictable arena. */
    d = xf86CreateI2CDevRec(); assert(d);
    d->DevName = "global-device"; d->pI2CBus = &global; d->SlaveAddr = 0xa0;
    assert(xf86I2CDevInit(d));
    xddx_free_owner(1);
    assert(!global.FirstDev && xf86I2CFindBus(-1, "global") == &global);
    /* A dynamically allocated bus with global screen index must be unlinked
     * when its allocation arena is evicted, too. */
    (void)make_bus(-1, "arena-global", &w);
    xddx_free_owner(1);
    assert(!xf86I2CFindBus(-1, "arena-global"));
    xddx_free_all(); /* Stack/global records must not reach free(). */
    assert(!xf86I2CFindBus(-1, "global") && !xf86I2CFindBus(0, "same"));
    assert(live == 1); /* Only the server object itself. */
    puts("I2C: registry, per-screen ownership, allocation failure, eviction and static-record cleanup PASS");
}
int main(void)
{
    struct xddx *p = NULL;
    const struct xddx_pci pci = {0};
    fail_alloc = 1;
    assert(xddx_open(&descriptor, &pci, &services, NULL, 0, &p) < 0 && !live);
    fail_alloc = 0;
    enabled = false;
    /* Unqualified ports cannot accidentally enable additional chip probes. */
    assert(!xf86I2CBusInit(NULL));
    enabled = true;
    for (unsigned i = 0; i < 3; i++) {
        assert(!xddx_open(&descriptor, &pci, &services, NULL, 0, &p));
        protocol(); lifecycle(p);
        xddx_destroy(p);
        assert(!live && !xddx_current);
    }
    puts("I2C: repeated server open/destroy, balanced allocations PASS");
    return 0;
}
