/* SPDX-License-Identifier: GPL-2.0-only
 * fx-svga: state shared by the glue units of the vmwgfx port (port.c
 * services, drm_adapter.c DRM core adapter, pending.c refusals, device.c
 * seam). */
#ifndef CIUKI_VMW_PORT_PRIVATE_H
#define CIUKI_VMW_PORT_PRIVATE_H
#include "vmwgfx_drv.h"
#include "vmw_port.h"

#define CIUKI_VMW_WORKS 16

struct ciuki_vmw_port {
    struct vmw_port_io io;
    struct vmw_port_config cfg;
    struct pci_dev pdev;
    struct vmw_private *dev_priv;
    /* request_threaded_irq registration (vmw_irq_install) */
    irq_handler_t irq_handler, irq_thread;
    void *irq_cookie;
    unsigned int irq_line;
    bool irq_registered, irq_attached;
    volatile uint32_t irq_raised;      /* set by vmw_port_interrupt */
    struct work_struct *works[CIUKI_VMW_WORKS];
    unsigned long work_due[CIUKI_VMW_WORKS];
    unsigned nworks;
    int in_step;
    /* BUG containment: an upstream BUG() unwinds to the active entry point. */
    void *bug_frame[5];
    int bug_armed;
    const char *fault;
    char fault_text[96];
    bool lost;
    /* accounting */
    uint64_t heap_bytes, dma_bytes, dma_retained;
    uint32_t irqs, irq_threads, work_runs, wait_steps, warnings, pending_calls;
    /* round 2: registration (pci_register_driver), page descriptors of DMA
     * pages (virt_to_page), kernel vmaps, the ioctl in progress (its copied
     * argument and the caller's memory), SVGA_REG_BUSY lockup bound. */
    struct pci_driver *pci_driver;
    struct hlist_head pages[64];
    uint32_t dma_pages;
    struct list_head vmaps;
    uint32_t vmap_count;
    const struct vmw_port_user *user;
    uint64_t arg_address;
    void *arg;
    uint32_t arg_bytes;
    uint32_t last_index;
    unsigned long busy_since;
    bool busy_seen;
    uint32_t files_open, ioctls;
};

extern struct ciuki_vmw_port *ciuki_vmw_current;
/* Every seam entry point runs between enter and leave; enter arms the BUG
 * frame (CIUKI_VMW_GUARD in device.c). */
void ciuki_vmw_enter(struct ciuki_vmw_port *);
void ciuki_vmw_leave(void);
void ciuki_vmw_mark_lost(const char *why);
void ciuki_vmw_run_works(void);
int ciuki_vmw_deliver_irq(void);
void ciuki_vmw_log(const char *);
int ciuki_vmw_pending(const char *what);
/* drm_adapter.c: the devres release of the drm_device (drm_dev_put's last
 * reference after the module's remove); NULL: nothing allocated. */
void ciuki_vmw_drm_release(struct drm_device *);
/* struct file f_flags bit of vmw_port_open(master): drm_open makes the
 * file the device's master (drm_adapter.c, drm_master_open). */
#define CIUKI_VMW_OPEN_MASTER 0x1u
/* Page registry (port.c): every 4 KiB DMA page handed to Linux code. */
void ciuki_vmw_pages_init(struct ciuki_vmw_port *);
#endif
