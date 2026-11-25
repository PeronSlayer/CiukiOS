/* SPDX-License-Identifier: GPL-2.0-only
 * fx-i915: private state of the Linux v6.1.100 i915 port, shared by port.c
 * (the Linux services of include/ciuki_i915_linux.h) and the platform glue
 * (probe.c, drm.c, region.c, verifier.c, excluded.c). Never exported from
 * the combined object (build.py keeps only i915_port_* global). */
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
/* drm_managed.c: an action or allocation released with the device. */
struct ciuki_drmm { struct list_head link; void (*action)(struct drm_device *, void *); void *data; };

struct i915_port {
    struct i915_port_io io;
    struct i915_port_config cfg;
    struct pci_dev gpu, bridge;
    struct pci_bus bus0;
    struct pci_driver *pci_driver;           /* registered by i915_pci.c */
    struct ciuki_i915_map maps[CIUKI_I915_MAPS];
    unsigned nmaps;
    /* Decision 2 (round 3): the page runs the objects hold (port.c
     * ciuki_i915_run_alloc), and the window entries the port found (restored
     * at destroy, as the owner leased them). */
    struct list_head runs;
    u32 *saved_pte;
    u32 used_pages;
    bool log_leftovers;
    struct drm_i915_private *i915;
    const struct pci_device_id *id;
    /* probe.c: the GGTT clear of the vm and the ballooned ranges. */
    void (*clear_range)(struct i915_address_space *, u64, u64);
    struct drm_mm_node balloon[2];
    struct list_head drmm;                   /* drm_managed actions, run at destroy */
    struct list_head files;                  /* open i915_port_file */
    struct drm_minor minor;                  /* the primary node of the files (drm.c) */
    struct inode anon_inode;                 /* drm_device.anon_inode (no mappings: drm.c) */
    struct idr names;                        /* GEM_FLINK names -> struct ciuki_name (drm.c) */
    /* port.c: every allocation of the port (abandon releases them all). */
    struct ciuki_arena { struct ciuki_arena *prev, *next; } arena;
    u32 arena_live, arena_leftovers;
    u16 saved_imr;
    const struct i915_port_user *user;       /* the current ioctl's caller */
    bool probed_early, probed_mmio, ggtt_probed, ggtt_init, regions, gem_init, gt_init;
    bool gmch_probed, window_touched, abandoned, in_poll;
    const char *fault;
    struct i915_port_stats stats;
};
struct i915_port_file {
    struct list_head link;
    struct i915_port *port;
    struct drm_file file;
    struct pid pid;
    bool opened;
};
extern struct i915_port *ciuki_i915_current;
void ciuki_i915_enter(struct i915_port *);
void ciuki_i915_leave(void);
void ciuki_i915_fault(const char *why);
/* ioremap tokens (port.c). */
void __iomem *ciuki_i915_map(u32 bus, u32 bytes, enum ciuki_i915_map_kind);
/* Page runs (port.c, decision 2): `count` physically contiguous, zeroed
 * pages from the owner within cfg.ram_pages (their consecutive descriptors:
 * nth_page holds), or NULL; free takes the first page of a run. release
 * forgets every run without giving it back (abandon: the hardware may
 * still use them) or gives them all back (give_back). */
struct page *ciuki_i915_run_alloc(u32 count);
void ciuki_i915_run_free(struct page *first);
void ciuki_i915_runs_release(struct i915_port *, bool give_back);
/* Polled interrupt service (probe.c): the breadcrumb signalling of the
 * render engine, called from every wait step and at the end of an entry. */
void ciuki_i915_poll_engines(void);
/* Due timers and work items (port.c), at wait steps and entry exits. */
void ciuki_i915_run_due(void);
/* Frees every allocation still in the port's arena and leaves it empty. */
void ciuki_i915_arena_release(struct i915_port *);
/* drm.c: the core DRM state of the device and its release. */
int ciuki_i915_drm_init(struct i915_port *);
void ciuki_i915_drm_fini(struct i915_port *);
/* region.c: the window-backed system memory region. */
struct intel_memory_region *ciuki_i915_window_region(struct drm_i915_private *, u16 type, u16 instance);
/* verifier.c (decision D5): the CiukiOS gen2 batch verifier around the
 * engine's emit_bb_start. */
int ciuki_i915_verifier_install(struct intel_engine_cs *);
void ciuki_i915_verifier_fini(struct intel_engine_cs *);
/* Upstream entry points of units compiled unchanged that have no header
 * declaration the glue can include. */
int i915_pci_register_driver(void);
void i915_pci_unregister_driver(void);
#endif
