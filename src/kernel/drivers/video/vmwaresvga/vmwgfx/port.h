/* SPDX-License-Identifier: GPL-2.0-only
 * fx-svga round 1: state shared by the glue units of the vmwgfx port
 * (port.c services, pending.c refusals, device.c seam). */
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
#endif
