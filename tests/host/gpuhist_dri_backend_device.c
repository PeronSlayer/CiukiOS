/* SPDX-License-Identifier: MIT
 * DMA platform fixture in its own compilation domain, as kernel owners
 * never include both the historical kernel and libdrm struct vocabulary. */
#define _POSIX_C_SOURCE 200112L
#include <assert.h>
#include <stdlib.h>
#include <string.h>
#include "../../src/kernel/drivers/video/drm/dri1_dma.h"
#include "../../src/kernel/drivers/video/drm/dri1_server.h"
static drm_device_t device;
static unsigned allocations, revokes;
static bool busy, revoked, revoke_error;
static unsigned char registers[131072];
static int live(void *ctx, unsigned generation) { (void)ctx; return !revoked && generation == 7 ? 0 : -13; }
static void *allocate(void *ctx, size_t bytes, unsigned alignment, bool dma, uint32_t *bus)
{
    (void)ctx;
    void *p=NULL;
    if (alignment < sizeof(void *)) alignment=sizeof(void *);
    if (posix_memalign(&p, alignment, bytes)) return NULL;
    memset(p, 0, bytes); allocations++;
    if (dma) *bus=0x1000000u + allocations * 65536u;
    return p;
}
static void release(void *ctx, void *p, size_t bytes, bool dma)
{ (void)ctx; (void)bytes; (void)dma; assert(p && allocations); allocations--; free(p); }
static int copy(void *ctx, void *out, const void *in, size_t bytes)
{ (void)ctx; memcpy(out, in, bytes); return 0; }
static uint64_t now(void *ctx) { (void)ctx; return 0; }
static int delay(void *ctx, unsigned us) { (void)ctx; (void)us; return 0; }
static int read32(void *ctx, unsigned off, uint32_t *value) { (void)ctx; (void)off; *value=0; return 0; }
static int write32(void *ctx, unsigned off, uint32_t value)
{ (void)ctx; (void)off; (void)value; assert(!"server services must never write a GPU register"); return -5; }
static int idle(void *ctx) { (void)ctx; return busy ? -16 : 0; }
static int verify(void *ctx, unsigned owner, unsigned generation, const uint32_t *words,
                  unsigned count, const void *sarea, unsigned bytes)
{ (void)ctx; (void)owner; (void)generation; (void)words; (void)count; (void)sarea; (void)bytes; return -95; }
static const struct dri1_dma_platform platform = {.live=live, .alloc=allocate, .free=release,
    .copy_from=copy, .copy_to=copy, .now_us=now, .delay_us=delay,
    .read32=read32, .write32=write32, .idle=idle, .verify=verify};
struct drm_device *backend_device_open(unsigned private_offset)
{
    struct dri1_dma_config c={.generation=7, .buffers=1, .bytes=4096,
        .sarea_offset=private_offset, .sarea_bytes=616, .register_token=registers,
        .register_bytes=sizeof(registers), .register_handle=0x1000};
    assert(!dri1_dma_open(&device, &platform, &c));
    return &device;
}
int backend_device_close(void) { return dri1_dma_close(&device); }
int backend_dma_close_attempt(void) { return dri1_dma_close(&device); }
unsigned backend_allocations(void) { return allocations; }
void backend_busy(bool value) { busy=value; }
void backend_revoked(bool value) { revoked=value; }
void backend_revoke_error(bool value) { revoke_error=value; }
unsigned backend_revokes(void) { return revokes; }
void *backend_sarea(void) { return device.maps[0].handle; }
void backend_sarea_offset(unsigned value) { device.sarea_offset=value; }
void backend_device_quarantined(bool value) { device.quarantined=value; }
int backend_revoke(void *ctx) { (void)ctx; revokes++; return revoke_error ? -5 : 0; }
int backend_context(struct dri1_server *s, unsigned owner, int id)
{ return dri1_server_context_owned(s, owner, id); }
