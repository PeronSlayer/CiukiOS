/* SPDX-License-Identifier: GPL-2.0-only
 * fx-i915 round 1: private state of the Linux v6.1.100 i915 port, shared by
 * port.c (the Linux services of include/ciuki_i915_linux.h), seam.c (the
 * round-1 submission seam) and excluded.c. Never exported from the combined
 * object (build.py keeps only i915_port_* global). */
#ifndef CIUKI_I915_PRIVATE_PORT_H
#define CIUKI_I915_PRIVATE_PORT_H
/* The upstream headers select their kernel branch (include/uapi/drm/drm.h
 * 37-55) from __KERNEL__, which the recipe also passes; defined here too so
 * that any tool preprocessing the glue alone sees the same branch. */
#ifndef __KERNEL__
#define __KERNEL__ 1
#endif
#include "i915_drv.h"
#include "i915_port.h"

#define CIUKI_I915_MAPS 4u
enum ciuki_i915_map_kind { CIUKI_MAP_REGS = 1, CIUKI_MAP_GTT = 2 };
struct ciuki_i915_map { uintptr_t cookie; u32 bus, bytes; enum ciuki_i915_map_kind kind; };

struct i915_port {
    struct i915_port_io io;
    struct i915_port_config cfg;
    struct pci_dev gpu, bridge;
    struct pci_bus bus0;
    struct pci_driver *pci_driver;           /* registered by i915_pci.c */
    struct ciuki_i915_map maps[CIUKI_I915_MAPS];
    unsigned nmaps;
    /* The window's backing pages: descriptors, use bitmap, entries the port
     * found there (restored at destroy, as the owner leased them). */
    struct page *pages;
    unsigned long *used;
    u32 *saved_pte;
    u32 used_pages;
    struct drm_i915_private *i915;
    struct intel_engine_cs *engine;
    struct intel_context *ce;
    struct intel_breadcrumbs *breadcrumbs;
    struct drm_i915_gem_object *status;      /* status page object */
    struct list_head objects;                /* every object the seam created */
    struct list_head requests;               /* submitted, not yet retired */
    bool gmch_probed, engine_up, ring_set_up, window_touched, abandoned;
    const char *fault;
    struct i915_port_stats stats;
};
extern struct i915_port *ciuki_i915_current;
void ciuki_i915_enter(struct i915_port *);
void ciuki_i915_leave(void);
void ciuki_i915_fault(const char *why);
/* ioremap tokens (port.c). */
void __iomem *ciuki_i915_map(u32 bus, u32 bytes, enum ciuki_i915_map_kind);
/* Window page allocator (port.c): a contiguous run of `count` pages, or -1. */
long ciuki_i915_window_alloc(u32 count);
void ciuki_i915_window_free(u32 first, u32 count);
/* Upstream entry points of units compiled unchanged that have no header
 * declaration the glue can include. */
int i915_pci_register_driver(void);
void i915_pci_unregister_driver(void);
#endif
