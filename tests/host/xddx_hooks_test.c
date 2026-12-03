/* One X server, several DDX ports (fx-xddxinteg round 5): the server hooks of
 * xddx.h struct xddx_hooks dispatch to the port running the server, every
 * member keeps its documented default without a port, without hooks or for a
 * NULL member, and the server admits one run at a time across ports.
 * Built by tests/host/test_xddx.py with the shared server sources (SHARED).
 * SPDX-License-Identifier: MIT */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "xddx.h"

static unsigned live;
static void *allocate(void *ctx, unsigned long size) { (void)ctx; void *p = calloc(1, size); if (p) live++; return p; }
static void release(void *ctx, void *p, unsigned long size) { (void)ctx; assert(p && size && live); live--; free(p); }
static void delay(void *ctx, unsigned us) { (void)ctx; (void)us; }
static uint64_t now(void *ctx) { (void)ctx; return 0; }
static int map(void *ctx, enum xddx_map_kind kind, uint64_t phys, uint32_t size, void **out)
{ (void)ctx; (void)kind; (void)phys; (void)size; (void)out; return -1; }
static void unmap(void *ctx, enum xddx_map_kind kind, void *p, uint32_t size) { (void)ctx; (void)kind; (void)p; (void)size; }
static uint32_t reg_read(void *ctx, uint32_t at, unsigned width) { (void)ctx; (void)at; (void)width; return 0; }
static void reg_write(void *ctx, uint32_t at, unsigned width, uint32_t v) { (void)ctx; (void)at; (void)width; (void)v; }
static uint8_t port_in(void *ctx, uint16_t port) { (void)ctx; (void)port; return 0; }
static void port_out(void *ctx, uint16_t port, uint8_t v) { (void)ctx; (void)port; (void)v; }
static Bool probe(DriverPtr driver, int flags) { (void)driver; (void)flags; return TRUE; }
static int mode_valid(uint16_t dev, const struct xddx_layout *l, const struct xddx_mode *m, unsigned kb)
{ (void)dev; (void)l; (void)m; (void)kb; return 0; }
static int last_row(ScrnInfoPtr scrn) { (void)scrn; return 0; }
static DriverRec driver = {.Probe = probe};
static const struct xddx_services services = {
    .alloc = allocate, .free = release, .delay_us = delay, .now_us = now,
    .map = map, .unmap = unmap, .reg_read = reg_read, .reg_write = reg_write,
    .port_in = port_in, .port_out = port_out
};

/* Port A registers every hook; each answers with a value no default has and
 * counts its calls. */
static unsigned calls[24];
static ScrnInfoPtr seen_scrn;
static const struct xddx_wait wait_a = {0x40, 32, true, 0x55, 0, 0};
static const char *const modules_a[] = {"ddc", "port_a", NULL};
static char *modes_a[] = {"640x480", NULL};
static bool a_i2c(void) { calls[0]++; return true; }
static bool a_ddc(void) { calls[1]++; return true; }
static bool a_vbe_ddc(void) { calls[2]++; return true; }
static bool a_timeout_proof(void) { calls[3]++; return true; }
static bool a_halt(void) { calls[4]++; return true; }
static bool a_preserve(unsigned long at, unsigned width) { calls[5]++; return at == 0x1234 && width == 8; }
static int a_mapping(uint64_t base, unsigned flags) { calls[6]++; return base == 0xe0000000u && !flags ? 2 : 1; }
static unsigned a_vram(void) { calls[7]++; return 8192; }
static void a_dispose(ScrnInfoPtr s) { calls[8]++; seen_scrn = s; }
static uint32_t a_answer(const struct xddx_wait *w) { calls[9]++; return w->done ^ 0xffu; }
static const char *const *a_modules(void) { calls[10]++; return modules_a; }
static const struct xddx_wait *a_wait_port(unsigned long port, unsigned width)
{ calls[11]++; return port == 0x3da && width == 8 ? &wait_a : NULL; }
static bool a_keep(unsigned long port, unsigned width, uint32_t value) { calls[12]++; return port == 0x3d4 && width == 32 && value == 7; }
static char **a_modes(const struct xddx_layout *l, const struct xddx_mode *m) { calls[13]++; (void)l; (void)m; return modes_a; }
static bool a_individual(void) { calls[14]++; return true; }
static const struct xddx_wait *a_indexed(unsigned long port, unsigned width) { calls[15]++; return port == 0x3cf && width == 8 ? &wait_a : NULL; }
static bool a_writes(void) { calls[16]++; return false; }
static int a_abort(ScrnInfoPtr s) { calls[17]++; seen_scrn = s; return -5; }
static bool a_ready(ScrnInfoPtr s) { calls[18]++; seen_scrn = s; return false; }
static bool a_3d(void) { calls[19]++; return true; }
static int a_resume(ScrnInfoPtr s) { calls[20]++; seen_scrn = s; return 0; }
static int a_idle(ScrnInfoPtr s) { calls[21]++; seen_scrn = s; return -16; }
static bool a_offscreen(void) { calls[22]++; return true; }
static bool a_virtual(void) { calls[23]++; return true; }   /* fx-r300 c25 */
static const struct xddx_hooks hooks_a = {
    .driver_i2c = a_i2c, .driver_ddc = a_ddc, .driver_vbe_ddc = a_vbe_ddc, .driver_timeout_proof = a_timeout_proof,
    .driver_halt_on_fault = a_halt, .wait_preserve_write = a_preserve, .mapping_kind = a_mapping,
    .driver_vram_kb = a_vram, .screen_dispose = a_dispose, .wait_answer = a_answer, .driver_modules = a_modules,
    .wait_port = a_wait_port, .wait_keep = a_keep, .display_modes = a_modes, .individual_modes = a_individual,
    .indexed_wait = a_indexed, .writes_allowed = a_writes, .driver_abort_start = a_abort, .release_ready = a_ready,
    .supported_3d = a_3d, .resume_2d = a_resume, .idle_2d = a_idle, .driver_offscreen = a_offscreen,
    .virtual_from_mode = a_virtual
};
/* Port B registers only its module list (a positional descriptor, as the
 * ports write theirs); port C registers none (hooks == NULL). */
static const char *const modules_b[] = {"ddc", NULL};
static const char *const *b_modules(void) { return modules_b; }
static const struct xddx_hooks hooks_b = {.driver_modules = b_modules};
static const struct xddx_driver port_a = {.driver = &driver, .mode_valid = mode_valid, .last_row = last_row, .hooks = &hooks_a};
static const struct xddx_driver port_b = {&driver, NULL, 0, mode_valid, NULL, last_row, NULL, &hooks_b};
static const struct xddx_driver port_c = {.driver = &driver, .mode_valid = mode_valid, .last_row = last_row};

static const struct xddx_pci pci = {.vendor = 0x1234, .device = 0x5678};
static const struct xddx_wait plain = {0x80, 32, true, 0x11, 0, 0};

/* Every hook at its default (xddx.h): no server run, a port without hooks,
 * or a hooks record whose member is NULL. `modules` is the expected module
 * list (NULL by default). */
static void defaults(const char *const *modules)
{
    struct xddx_layout l = {32, 24, 640};
    struct xddx_mode m = {640, 480, 60};
    assert(!xddx_driver_i2c() && !xddx_driver_ddc() && !xddx_driver_vbe_ddc());
    assert(!xddx_driver_timeout_proof() && !xddx_driver_halt_on_fault());
    assert(!xddx_wait_preserve_write(0x1234, 8));
    assert(xddx_mapping_kind(0xe0000000u, 0) == -1);
    assert(xddx_driver_vram_kb() == 0);
    xddx_screen_dispose(NULL);
    assert(xddx_wait_answer(&plain) == 0x11);
    assert(xddx_driver_modules() == modules);
    assert(!xddx_wait_port(0x3da, 8) && !xddx_wait_keep(0x3d4, 32, 7));
    assert(!xddx_display_modes(&l, &m) && !xddx_individual_modes());
    assert(!xddx_indexed_wait(0x3cf, 8) && xddx_writes_allowed());
    assert(xddx_driver_abort_start(NULL) == -95 && xddx_release_ready(NULL));
    assert(!xddx_3d_supported() && xddx_resume_2d(NULL) == -95 && xddx_idle_2d(NULL) == -95);
    assert(!xddx_driver_offscreen());
    assert(!xddx_virtual_from_mode());
}

int main(void)
{
    struct xddx *a = NULL, *b = NULL, *c = NULL;
    struct xddx_layout l = {32, 24, 640};
    struct xddx_mode m = {640, 480, 60};
    ScrnInfoPtr token = (ScrnInfoPtr)(uintptr_t)0x1000;

    /* No server run: the defaults, and no hook is called. */
    defaults(NULL);

    /* Port A runs the server: every member dispatches to A. */
    assert(xddx_open(&port_a, &pci, &services, NULL, 0, &a) == 0 && a && xddx_current == a);
    assert(xddx_driver_i2c() && xddx_driver_ddc() && xddx_driver_vbe_ddc());
    assert(xddx_driver_offscreen());
    assert(xddx_virtual_from_mode());
    assert(xddx_driver_timeout_proof() && xddx_driver_halt_on_fault());
    assert(xddx_wait_preserve_write(0x1234, 8) && !xddx_wait_preserve_write(0x1234, 16));
    assert(xddx_mapping_kind(0xe0000000u, 0) == 2 && xddx_mapping_kind(0xe1000000u, 0) == 1);
    assert(xddx_driver_vram_kb() == 8192);
    xddx_screen_dispose(token); assert(seen_scrn == token);
    assert(xddx_wait_answer(&plain) == (0x11u ^ 0xffu));
    assert(xddx_driver_modules() == modules_a);
    assert(xddx_wait_port(0x3da, 8) == &wait_a && !xddx_wait_port(0x3da, 16));
    assert(xddx_wait_keep(0x3d4, 32, 7) && !xddx_wait_keep(0x3d4, 32, 8));
    assert(xddx_display_modes(&l, &m) == modes_a && xddx_individual_modes());
    assert(xddx_indexed_wait(0x3cf, 8) == &wait_a && !xddx_writes_allowed());
    seen_scrn = NULL; assert(xddx_driver_abort_start(token) == -5 && seen_scrn == token);
    seen_scrn = NULL; assert(!xddx_release_ready(token) && seen_scrn == token);
    seen_scrn = NULL; assert(xddx_3d_supported() && xddx_resume_2d(token) == 0 && seen_scrn == token);
    seen_scrn = NULL; assert(xddx_idle_2d(token) == -16 && seen_scrn == token);
    for (unsigned i = 0; i < sizeof(calls) / sizeof(*calls); i++) {
        if (!calls[i]) { fprintf(stderr, "FAIL hook member %u never dispatched\n", i); return 1; }
    }

    /* One server, one run: another port cannot open while A runs it, and A's
     * server state is untouched by the refusal. */
    assert(xddx_open(&port_b, &pci, &services, NULL, 0, &b) == -16 && !b && xddx_current == a);
    assert(xddx_driver_modules() == modules_a);
    assert(xddx_destroy(a) == 0 && !xddx_current);

    /* After A: the defaults again, then port B's registered member only. */
    unsigned before[24];
    memcpy(before, calls, sizeof(before));
    defaults(NULL);
    assert(!memcmp(before, calls, sizeof(before)));
    assert(xddx_open(&port_b, &pci, &services, NULL, 0, &b) == 0 && xddx_current == b);
    defaults(modules_b);
    assert(!memcmp(before, calls, sizeof(before)));
    assert(xddx_destroy(b) == 0);

    /* Port C: no hooks record at all. */
    assert(xddx_open(&port_c, &pci, &services, NULL, 0, &c) == 0 && xddx_current == c);
    defaults(NULL);
    assert(xddx_destroy(c) == 0 && !xddx_current);
    assert(!memcmp(before, calls, sizeof(before)));
    assert(live == 0);
    puts("xddx hooks: 24 members dispatch to the running port; defaults without a port, without hooks and for "
         "NULL members; one server run at a time across ports PASS");
    return 0;
}
