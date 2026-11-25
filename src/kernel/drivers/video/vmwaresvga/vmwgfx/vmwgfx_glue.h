/* SPDX-License-Identifier: GPL-2.0-only
 * fx-svga round 4: state shared by the glue units of the vmwgfx module
 * (glue.c: the family overlay's services; pending.c: refusals of the units
 * not compiled; device.c: the seam and the linuxdrm module). One module is
 * bound at a time (linuxdrm_bind), so one port record exists. */
#ifndef CIUKI_VMWGFX_GLUE_H
#define CIUKI_VMWGFX_GLUE_H
#include "vmwgfx_drv.h"
#include "vmw_port.h"

#define VMW_PORT_FENCES 16

struct vmw_port {
    struct vmw_port_io io;
    struct vmw_port_config cfg;
    struct linuxdrm_device *dev;      /* the layer's bound device */
    struct pci_dev pdev;              /* the owner's function as the PCI core shows it */
    struct pci_driver *pci_driver;    /* recorded by pci_register_driver */
    struct vmw_private *dev_priv;     /* vmw_probe's drm_device */
    struct vmw_buffer_object *scanout;
    struct vmw_fence_obj *fences[VMW_PORT_FENCES];
    bool in_use, registered, probed, lost;
    /* SVGA_REG_ENABLE/CONFIG_DONE/TRACES as the owner left them, restored
     * when a probe BUGs or the device is lost (vmw_device_init leaves
     * ENABLE|HIDE on a FIFO-create failure, design S6 finding 3). */
    uint32_t saved_enable, saved_config_done, saved_traces;
    bool saved_traces_valid;
    /* SVGA_REG_BUSY spins (glue.c ciuki_vmw_inl) */
    uint32_t last_index;
    unsigned long busy_since;
    bool busy_seen;
    /* counters (vmw_port_stats) */
    uint32_t presents, pending_calls, pool_blocks, busy_lockups;
};

extern struct vmw_port *ciuki_vmw_port;
/* A refused entry point of a unit not compiled (pending.c): counted,
 * recorded once, -ENOSYS. */
int ciuki_vmw_pending(const char *what);
#endif
