/* i740 DDX resource transport, private kernel interface. GPL-2.0-only */
#ifndef CIUKI_I740_PLATFORM_H
#define CIUKI_I740_PLATFORM_H
#include <ciuki/registry.h>
#include <ciuki/accel.h>
#include "../xddx/include/xddx_pool.h"
#include "../../../../../third_party/xf86-video-i740-1.3.6/ciuki/i740_port.h"
#define I740_REGISTER_BYTES 0x80000u
#define I740_FONT_BYTES 0x10000u
#define I740_POOL_BYTES (512u * 1024u)
enum i740_lease_index { I740_COLOR, I740_MONO, I740_REGISTERS, I740_OFFSCREEN, I740_FONT, I740_LEASES };
struct i740_platform {
    struct xddx_services services;
    struct xddx_pci pci;
    struct xddx_pool pool;
    int handle[I740_LEASES], frame_handle;
    gen_t generation[I740_LEASES], frame_generation;
    uint32_t frame_bytes, vram;
    void *register_window, *frame_window, *font_window;
    volatile uint8_t *registers, *frame, *font;
    bool initialized, acquired;
};
/* No device access in init. The caller serializes the single display owner. */
void i740_platform_init(struct i740_platform *);
int i740_platform_acquire(struct i740_platform *, const struct pci_func *, const struct fb_device *, uint32_t vram);
bool i740_platform_live(const struct i740_platform *);
/* The caller has destroyed the port or proved idle and restored LeaveVT.
 * false retains every mapping and lease, even on a partially failed start. */
int i740_platform_release(struct i740_platform *, bool restored);
/* The same owner retains its saved desktop while fbdev claims scanout.
 * Requires the port's checked idle/hide/suspended proof, never a VT restore. */
int i740_platform_handoff(struct i740_platform *, const struct xddx *);
#endif
