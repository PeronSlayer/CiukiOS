/* SPDX-License-Identifier: GPL-2.0-only
 * fx-r300 round 1: the radeon2d handover protocol of the R300/R4xx KMS owner
 * (src/kernel/drivers/video/radeon_kms/owner.c) on a fake radeon2d, with the
 * real port.c bound underneath (identity from the Linux v6.1.100 table,
 * register forwarding, firmware serving, faults). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "owner.h"

static int failures;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #c); failures++; } } while (0)
void radeon_kms_owner_reset_for_test(void);
/* port.c (Linux side) entry points the upstream code uses, plain types */
unsigned int ciuki_radeon_kms_readl(const volatile void *addr);
void ciuki_radeon_kms_writel(unsigned int value, volatile void *addr);
void ciuki_radeon_kms_fault(const char *what, const char *file, int line);
struct firmware_k { size_t size; const unsigned char *data; void *priv; };
int ciuki_radeon_kms_request_firmware(const struct firmware_k **fw, const char *name, void *dev); /* request_firmware (port.c) */
void ciuki_radeon_kms_release_firmware(const struct firmware_k *fw);

static struct {
    unsigned int reg[0x4000];
    int valid, busy, idle_calls, quarantines;
    const char *quarantine_reason;
    int fw_missing[2], fw_odd[2];
    unsigned reads, writes;
} r2d;
static unsigned char window[0x10000];

static unsigned h_read(void *c, unsigned reg) { (void)c; r2d.reads++; return r2d.reg[reg / 4]; }
static void h_write(void *c, unsigned reg, unsigned v) { (void)c; r2d.writes++; r2d.reg[reg / 4] = v; }
static unsigned char h_read8(void *c, unsigned reg) { (void)c; return ((unsigned char *)r2d.reg)[reg]; }
static int h_write8(void *c, unsigned reg, unsigned char v) { (void)c; ((unsigned char *)r2d.reg)[reg] = v; return 0; }
static int h_valid(void *c) { (void)c; return r2d.valid; }
static int h_idle(void *c) { (void)c; r2d.idle_calls++; return r2d.busy ? -110 : 0; }
static int h_fw(void *c, const char *file, unsigned char *buf, unsigned bytes, unsigned *got)
{
    (void)c;
    unsigned i = strcmp(file, "R300_cp.bin") ? 1 : 0;
    if (r2d.fw_missing[i]) return -2;
    char path[128];
    snprintf(path, sizeof(path), "third_party/linux-firmware/radeon/%s", file);
    FILE *f = fopen(path, "rb");
    if (!f) return -2;
    *got = (unsigned)fread(buf, 1, bytes, f);
    fclose(f);
    if (r2d.fw_odd[i]) *got -= 4;
    return 0;
}
static void h_quarantine(void *c, const char *why) { (void)c; r2d.quarantines++; r2d.quarantine_reason = why; }
static void *s_alloc(void *c, size_t n) { (void)c; return malloc(n); }
static void s_free(void *c, void *p) { (void)c; free(p); }
static unsigned long long s_now(void *c) { (void)c; return 0; }
static void s_delay(void *c, unsigned long us) { (void)c; (void)us; }
static int s_tick(void *c) { (void)c; return 0; }
static void *s_dma(void *c, size_t n, unsigned long long *bus) { (void)c; *bus = 0x100000; return calloc(1, n); }
static void s_dma_free(void *c, void *p, size_t n, unsigned long long bus) { (void)c; (void)n; (void)bus; free(p); }
static void s_fault(void *c, const char *w, const char *f, int l) { (void)c; (void)w; (void)f; (void)l; }
static unsigned short command = 0x0003; /* memory + I/O, no bus master */
static int s_config(void *c, int write, unsigned where, unsigned bytes, unsigned *v)
{
    (void)c;
    if (where != 4 || bytes != 2) { if (!write) *v = 0; return 0; }
    if (write) command = (unsigned short)*v; else *v = command;
    return 0;
}

#define APER 0xd0000000ull
static struct radeon_kms_owner_host host(unsigned device)
{
    struct radeon_kms_owner_host h = {
        .services = {.alloc = s_alloc, .free = s_free, .read = h_read, .write = h_write, .now_us = s_now, .delay_us = s_delay,
                     .tick = s_tick, .dma_alloc = s_dma, .dma_free = s_dma_free, .fault = s_fault, .config = s_config, .register_bytes = 1,
                     .register_window = window},
        .vendor = 0x1002, .device = device, .aperture_base = APER, .register_base = 0xe9000000ull,
        .register_window = window, .register_bytes = sizeof(window), .read = h_read, .write = h_write, .read8 = h_read8,
        .write8 = h_write8, .valid = h_valid, .idle = h_idle, .read_firmware = h_fw, .quarantine = h_quarantine};
    return h;
}

static void reset(void)
{
    memset(&r2d, 0, sizeof(r2d));
    r2d.valid = 1;
    r2d.reg[0x0148 / 4] = (unsigned)(((APER + (64u << 20) - 1) >> 16) << 16 | (APER >> 16));
    for (unsigned i = 0; i < 0x4000; i++) if (!r2d.reg[i]) r2d.reg[i] = 0x2d000000u | i;
    radeon_kms_owner_reset_for_test();
}

int main(void)
{
    struct radeon_kms_owner_host h;
    /* identity: R100/R200 stay with the DRI1 port */
    reset(); h = host(0x5144); CHECK(radeon_kms_owner_prepare(&h) == -95 && radeon_kms_owner_state() == RADEON_KMS_IDLE);
    reset(); h = host(0x514c); CHECK(radeon_kms_owner_prepare(&h) == -95);
    /* a BIOS layout with VRAM not at BAR0 is refused (no scanout relocation) */
    reset(); r2d.reg[0x0148 / 4] = 0xdfffc000u; h = host(0x4e44);
    CHECK(radeon_kms_owner_prepare(&h) == -19 && !strcmp(radeon_kms_owner_reason(), "fb_location_not_aperture"));
    /* no usable microcode: both missing, or both of a bogus length */
    reset(); r2d.fw_missing[0] = r2d.fw_missing[1] = 1; h = host(0x4e44); CHECK(radeon_kms_owner_prepare(&h) == -2);
    reset(); r2d.fw_odd[0] = r2d.fw_odd[1] = 1; h = host(0x4e44); CHECK(radeon_kms_owner_prepare(&h) == -2);
    /* prepare, a busy 2D engine refuses the enter without touching anything */
    reset(); h = host(0x4e44);
    CHECK(radeon_kms_owner_prepare(&h) == 0 && radeon_kms_owner_state() == RADEON_KMS_PREPARED);
    r2d.busy = 1; unsigned w0 = r2d.writes;
    CHECK(radeon_kms_owner_enter() == -110 && radeon_kms_owner_state() == RADEON_KMS_PREPARED && r2d.writes == w0);
    r2d.busy = 0;
    /* enter: the port forwards to radeon2d's accessors only now */
    CHECK(radeon_kms_owner_enter() == 0 && radeon_kms_owner_state() == RADEON_KMS_ACTIVE);
    unsigned saved[] = {0x16e0, 0x142c, 0x1428, 0x16e8, 0x16ec, 0x16f0, 0x146c, 0x147c, 0x1478, 0x16cc, 0x16c0, 0x3428, 0x1c3c, 0x172c, 0x0b00};
    unsigned before[15];
    for (unsigned i = 0; i < 15; i++) before[i] = r2d.reg[saved[i] / 4];
    CHECK(ciuki_radeon_kms_readl(window + 0x0e40) == r2d.reg[0x0e40 / 4]);
    for (unsigned i = 0; i < 15; i++) ciuki_radeon_kms_writel(0xbad00000u | i, window + saved[i]); /* 3D state over 2D */
    CHECK(r2d.reg[0x146c / 4] == 0xbad00006u);
    /* the CP microcode files Linux asks for are served from the FIRMWARE folder copies */
    const struct firmware_k *fw = 0;
    CHECK(ciuki_radeon_kms_request_firmware(&fw, "radeon/R420_cp.bin", 0) == 0 && fw && fw->size == 2048);
    ciuki_radeon_kms_release_firmware(fw);
    CHECK(ciuki_radeon_kms_request_firmware(&fw, "radeon/R520_cp.bin", 0) != 0 && !fw);
    command |= 4; /* upstream r100_cp_init's pci_set_master */
    /* radeon2d's stop is refused while the session is live */
    CHECK(radeon_kms_owner_stop() == -16 && radeon_kms_owner_state() == RADEON_KMS_ACTIVE);
    /* leave: radeon2d's 2D context back, idle re-proved, port unbound */
    int idles = r2d.idle_calls;
    CHECK(radeon_kms_owner_leave() == 0 && radeon_kms_owner_state() == RADEON_KMS_PREPARED && r2d.idle_calls == idles + 1);
    for (unsigned i = 0; i < 15; i++) CHECK(r2d.reg[saved[i] / 4] == before[i]);
    CHECK(command == 0x0003); /* bus mastering off again */
    CHECK(radeon_kms_owner_stop() == 0 && radeon_kms_owner_state() == RADEON_KMS_IDLE && r2d.quarantines == 0);
    /* lost mapping mid-session: quarantine radeon2d, refuse everything after */
    reset(); h = host(0x5549);
    CHECK(radeon_kms_owner_prepare(&h) == 0 && radeon_kms_owner_enter() == 0);
    r2d.valid = 0;
    CHECK(ciuki_radeon_kms_readl(window + 0x0e40) == 0xffffffffu);
    CHECK(radeon_kms_owner_state() == RADEON_KMS_LOST && r2d.quarantines == 1 && !strcmp(r2d.quarantine_reason, "lent_mapping_invalid"));
    CHECK(radeon_kms_owner_leave() == -5 && radeon_kms_owner_prepare(&h) == -5 && radeon_kms_owner_stop() == 0);
    /* an upstream BUG/WARN in a session: same quarantine, never a halt */
    reset(); h = host(0x4150);
    CHECK(radeon_kms_owner_prepare(&h) == 0 && radeon_kms_owner_enter() == 0);
    ciuki_radeon_kms_fault("bug", "r100.c", 1); /* an upstream BUG the layer recorded (device.c check_layer) */
    CHECK(radeon_kms_owner_state() == RADEON_KMS_LOST && r2d.quarantines == 1 && !strcmp(r2d.quarantine_reason, "bug"));
    radeon_kms_owner_reset_for_test();
    if (failures) { fprintf(stderr, "radeon_kms_owner_test: %d failure(s)\n", failures); return 1; }
    printf("owner: R100/R200 refused, FB layout and microcode checks, busy-2D refusal, enter/forward/serve firmware, "
           "stop refused while active, leave restores 15 2D registers, lost mapping and BUG quarantine radeon2d PASS\n");
    return 0;
}
