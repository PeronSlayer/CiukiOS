/* SPDX-License-Identifier: MIT
 * fx-nv30: seam of the Linux stable v6.1.100 nouveau port for NV30/NV40
 * (docs/design/f7-family-nvidia-nv30.md). The whole port (the nvkm and nvif
 * units of build.py, lib/rbtree.c and the CiukiOS glue) is linked into one
 * object that exports only nv61_*.
 *
 * Ownership (decision D2 of the design document): the display owner (nv2d)
 * keeps the PCI function, the scanout and the VBE fallback. For a board
 * whose PMC_BOOT_0 chipset is 0x30-0x4f or 0x63/0x67/0x68 it hands PFIFO,
 * PGRAPH, PRAMIN/RAMIN and the RAMIN tail of VRAM to this port and to no
 * other; NV04-NV2x boards go to the Linux v3.3 port (nv2d/mesa) and never
 * reach nv61_create (it refuses them with -ENODEV before touching a
 * register beyond PMC_BOOT_0).
 *
 * Lifecycle (round 4): nv61_bind runs nouveau's own registration and
 * probe (nouveau_drm_init, nouveau_drm_probe, nouveau_drm_device_init) on
 * the shared Linux DRM layer; nv61_unbind runs nouveau_drm_remove. The
 * client interface is the layer's (linuxdrm_open/ioctl/close on
 * nv61_device()): the nouveau DRM ABI 1.3.1 of the upstream units. */
#ifndef CIUKI_NV61_H
#define CIUKI_NV61_H
#ifndef CIUKI_LINUXDRM_LINUX_H   /* the module side has the kernel's uintN_t (ciuki_linuxdrm.h) */
#include <stdint.h>
#endif
#include <stddef.h>

/* Owner services. read/write reach PCI BAR bar at byte offset off (BAR0 the
 * registers, BAR1 the VRAM aperture, BAR2/BAR3 the NV40 RAMIN aperture);
 * the 8/16-bit forms serve the VBIOS/VGA paths. config_* are PCI
 * configuration cycles of the owner's function. Round 4: allocation, time,
 * pages, DMA, vmap, the wait step and the log are the shared layer's
 * platform (linuxdrm.h struct linuxdrm_platform, installed once by
 * linuxdrm_init), no longer the port's. */
struct nv61_io {
    void *ctx;
    uint32_t (*read)(void *, int bar, uint32_t off);
    void (*write)(void *, int bar, uint32_t off, uint32_t value);
    uint16_t (*read16)(void *, int bar, uint32_t off);
    void (*write16)(void *, int bar, uint32_t off, uint16_t value);
    uint8_t (*read8)(void *, int bar, uint32_t off);
    void (*write8)(void *, int bar, uint32_t off, uint8_t value);
    int (*config_read)(void *, int where, uint32_t *value, int bytes);
    int (*config_write)(void *, int where, uint32_t value, int bytes);
    uint8_t (*port_in)(void *, uint16_t port);
    void (*port_out)(void *, uint16_t port, uint8_t value);
    int (*bus_master)(void *, int);
    /* Both optional (NULL: the owner has none).
     * rom: the board's VBIOS image as the owner can read it, for the
     * nvkm bios shadow sources: platform 0 the PCI expansion ROM (the owner
     * enables its decoding and copies it out, bios/shadowpci.c PCIROM),
     * platform 1 the legacy 0xC0000 shadow of the boot VGA device (the
     * PLATFORM source, arch/x86/pci/fixup.c). The bytes stay valid until
     * nv61_unbind; NULL means the source is absent.
     * thermal_shutdown: nvkm's action at the critical temperature
     * (therm/temp.c nv_poweroff_work -> orderly_poweroff): switch the
     * machine off. Without it the port records the event and quarantines. */
    const void *(*rom)(void *, int platform, size_t *bytes);
    void (*thermal_shutdown)(void *);
    /* OS-owned ACPI video facts of this bound function. panel_edid copies
     * bytes (or -errno); lid_open returns 1/0, or -errno if unknown. */
    int (*panel_edid)(void *, uint8_t *, unsigned);
    int (*lid_open)(void *);
    /* Cached external supply: 0 battery, 1 external, -errno unknown/fault.
     * Absent callback has Linux's no-power-class-device mains default. */
    int (*system_supplied)(void *);
    /* Read-only enumerated PCI peers, for the original chipset discovery.
     * The owner checks the BDF and identity; no peer write is permitted. */
    int (*peer_read)(void *, uint16_t bdf, unsigned offset, unsigned width, uint32_t *);
    /* A retained PM owner must first drain clients/IRQ and revoke CPU/BAR
     * views. 0 proves that boundary for the requested native D-state.
     * Without this callback a state-changing request is refused.
     * fx-nvops round A6: asked only after the PCI core's own D3hot
     * preconditions (DMA off, state saved) held; past a 0 a failed PMCSR
     * write is a PCI fault. D3hot comes from nv61_suspend (nouveau's
     * pci_set_power_state), D0 from nv61_resume when the function is still
     * in D3hot (after a power loss it is in D0 and D0 is not asked). A
     * function without a PCI PM capability sleeps in D0 as on Linux (its
     * pci_set_power_state answers are ignored by nouveau): power_ready is
     * then asked once with D3hot after nouveau's suspend and once with D0
     * before its resume, the PMCSR untouched. */
    int (*power_ready)(void *, int state);
};

/* The adapter as the owner found it. bar_bus/bar_bytes are the PCI BARs
 * (bus addresses and lengths; 0 when absent). cookie_base is the start of
 * a reserved, never dereferenced virtual range of cookie_bytes used for the
 * ioremap cookies (an upstream dereference of an __iomem pointer then
 * faults instead of touching memory). cfg/dbg are the nouveau "config" and
 * "debug" module options (may be NULL). */
struct nv61_config {
    uint16_t vendor, device, subsystem_vendor, subsystem_device;
    uint8_t revision, bus, devfn, pcie, agp;
    uint32_t bar_bus[6], bar_bytes[6];
    uint32_t irq;
    uintptr_t cookie_base;
    uint32_t cookie_bytes;
    const char *cfg, *dbg;
};

struct nv61_stats {
    uint64_t reads, writes, irqs, works, warnings, lock_faults, bugs;
    uint32_t excluded_calls;          /* constructors/functions of excluded.c reached */
    uint32_t pm_calls;                /* runtime-PM calls with runtime PM disabled */
    uint32_t verified_pushes, refused_pushes; /* round 4: GEM_PUSHBUF ranges through the verifier */
    uint32_t verifier_syncs;          /* round 4: verified prefixes executed before a memory read */
    uint32_t owned_programs;          /* round 4: draws whose fragment program the GPU read from a kernel copy */
    uint32_t owned_indices;           /* round 5: VB_INDEX_BATCH words the GPU read from the kernel's index area */
    uint32_t chipset, chiprev, card_type, family;
    uint64_t ram_size, ram_user;
    uint32_t channels_max;
    /* Round 2 (nv61_get_stats reads them from the subdevices when asked):
     * the VBIOS version bytes major, chip, minor, micro, patch
     * (bios/base.c), the clocks the clock subdevice reads back from the
     * PLLs in kHz (nvkm_clk_read: core, shader, memory; -errno when the
     * chip's clock unit cannot read one), the GPU temperature in degrees C
     * (nvkm_therm_temp_get; -errno without a calibrated sensor or thermal
     * subdevice) and the registered I2C adapters. */
    uint8_t bios_version[5];
    int32_t clk_core_khz, clk_shader_khz, clk_mem_khz;
    int32_t temperature;
    uint32_t i2c_adapters;
    /* Round 4 (D3): the owner's 3D heap nouveau's VRAM manager was limited
     * to (everything else of [0, ram_user) is held by pinned objects). */
    uint64_t vram_first, vram_bytes;
    /* Round 8: the cookie bytes nvkm's ioremaps of this bind used (the
     * range grows within a bind; nv2d sizes the owner's cookie range from
     * the board's BARs, nouveau61_platform.c cookie_need). */
    uint32_t cookie_used;
    /* Round 10 (design 22.2): the VRAM above BAR1 left to nouveau's TTM
     * manager for the GPU only ([mappable, ram_user)); the owner's kernel
     * views pinned now (nv61_cpu_reach), the objects nouveau moved below
     * mappable for them, and unpins that failed (the object stays pinned). */
    uint64_t vram_gpu_bytes;
    uint32_t cpu_pins, cpu_moves, cpu_pin_leaks;
    /* fx-nvops round A6: system sleep cycles (nv61_suspend/nv61_resume). */
    uint32_t pm_suspends, pm_resumes, pm_refusals, pm_resume_failures;
};

struct nv61;
struct linuxdrm_owner;
struct linuxdrm_device;
/* Round 4: binds the whole nouveau module (nvkm, nvif and the nouveau DRM
 * units, compiled unchanged) to the owner's function through the shared
 * layer: once per boot nouveau's own module init (nouveau_drm_init, which
 * registers its PCI driver), then linuxdrm_bind with a probe that builds
 * the PCI function record and calls the registered driver's probe
 * (nouveau_drm_probe) after matching its ID table, as the PCI core does.
 * `owner` is the layer's view of the same function (BAR1 the whole VRAM
 * aperture, mapped whole through bar_map[1] or on demand through io_map,
 * round 8; vram_first/vram_bytes the 3D heap, decision D3). The layer must be initialised (linuxdrm_init).
 * -ENODEV for a chipset outside NV30-NV4x/NV6x (left to its own owner),
 * read through the owner before any Linux code runs; another -errno when
 * the probe fails (everything released, recorded). */
int nv61_bind(const struct nv61_io *, const struct nv61_config *, const struct linuxdrm_owner *, struct nv61 **);
/* The DDX owner selects this before the bind, while the display is
 * stopped. Same device/probe, KMS PROVIDER policy. No live policy change. */
int nv61_bind_display(const struct nv61_io *, const struct nv61_config *, const struct linuxdrm_owner *, struct nv61 **);
/* nouveau_drm_remove through linuxdrm_unbind; -EBUSY while a file is open
 * or the function is in system sleep (round A6), -EIO after a PCI fault or
 * a failed resume (the device is retained). */
int nv61_unbind(struct nv61 *);
/* The bound layer device (files, ioctls: linuxdrm.h). */
struct linuxdrm_device *nv61_device(struct nv61 *);
/* Polled progress (linuxdrm_poll): interrupts of the polled handler, due
 * timers and work; nonzero once the device is quarantined. */
int nv61_poll(struct nv61 *);
void nv61_get_stats(const struct nv61 *, struct nv61_stats *);
/* fx-nvops round A6 (design section 33): Stand by of the bound function,
 * Linux's PCI system sleep with nouveau's own dev_pm_ops (device.c).
 * suspend: nouveau_pmops_suspend (console and display suspended, VRAM
 * evicted, channels idle, fences and the nvkm object tree suspended, the
 * function saved, DMA off, D3hot through the owner's power_ready); 0, or
 * -errno with the device running again in D0 (-EBUSY: power_ready refused,
 * -EOPNOTSUPP: no PM callbacks), or -EIO (a PCI fault or a failed undo:
 * out of service). The owner holds the layer device (linuxdrm_device_hold
 * or _views) around the whole cycle and keeps no engine work running.
 * resume: D0 and the saved configuration back, the device's interrupt
 * dispatch resumed (linuxdrm_irq_resume), nouveau_pmops_resume (nvkm
 * resumed with a devinit re-POST, fences, VBIOS init tables, display
 * resumed with every CRTC's mode forced again, connectors re-probed).
 * 0, or -errno: the device is out of service for the boot (nouveau's
 * resume has no unwind; nv61_unbind then answers -EIO). While suspended
 * nv61_smoke, nv61_cpu_reach and nv61_poll refuse with -EBUSY, and with
 * -EIO after a failed resume. */
int nv61_suspend(struct nv61 *);
int nv61_resume(struct nv61 *);
/* One fence round trip on the module's kernel channel (the board's DMA
 * fetch from the GART push buffer and the PFIFO reference counter): 0, or
 * -errno (a timeout quarantines through the layer's bounded wait). */
int nv61_smoke(struct nv61 *);
/* Round 10 (design 22.2): before a kernel view of the buffer object
 * `handle` of `file` (the owner's PRESENT), upstream's CPU access rule of
 * pre-NV50 nouveau (nouveau_bo.c:1217-1260 nouveau_ttm_fault_reserve_notify,
 * as a client's fault runs it): a VRAM object at or above BAR1's size is
 * moved below it; then the object is pinned until nv61_cpu_release.
 * 0 with *pin set, -ENOENT (no such handle), -EBUSY (try again), -ENOMEM
 * (no room below BAR1: the object stays), another -errno from the layer. */
struct linuxdrm_file;
int nv61_cpu_reach(struct nv61 *, struct linuxdrm_file *, uint32_t handle, void **pin);
/* fx-gpuhist round 25 (lead decision 2): the same for an object the caller
 * holds (linuxdrm_bo_hold: the window present's frame), never through a
 * handle, preceded by the writers' wait the handle path asks with
 * DRM_IOCTL_NOUVEAU_GEM_CPU_PREP, here its body on the object itself
 * (nouveau_gem.c:949-979 nouveau_gem_ioctl_cpu_prep, flags 0:
 * dma_resv_wait_timeout of the write fences, 30 s, then
 * nouveau_bo_sync_for_cpu): 0 with *pin, -EINVAL (no object), -EBUSY (the
 * writers did not finish, or try again), -ENOMEM, another -errno. The pin
 * holds its own reference until nv61_cpu_release. */
struct drm_gem_object;
int nv61_cpu_reach_object(struct nv61 *, struct drm_gem_object *, void **pin);
void nv61_cpu_release(struct nv61 *, void *pin);
/* 0 consumes the pin; an error retains its reference and backing. An
 * unwound operation requires owner quarantine, never an unchecked retry. */
int nv61_cpu_release_checked(struct nv61 *, void *pin);
/* Name of the n-th excluded entry point reached (NULL past the end). */
const char *nv61_excluded_name(const struct nv61 *, unsigned n);

/* fx-nvops final round: the original monitoring attributes. nouveau_hwmon.c
 * (Linux v6.1.100, CONFIG_HWMON) registers its sensors with the module's
 * hwmon class core (hwmon.c); this is the owner's read-only view of the
 * files Linux would show under /sys/class/hwmon/hwmonN, the same contract
 * as the v3.3 port's nv_mesa_attribute_next/read. Each call runs the
 * original show callback in the layer's call context; a quarantined or
 * unbound module refuses (-EIO/-ENODEV). next: 0 and the first attribute
 * after `after`, -ENOENT at the end. read: the NUL-terminated text (at
 * most bytes-1 bytes) and its length, or the callback's -errno. */
struct nv61_attribute {
    uint32_t id;
    uint32_t mode;
    char device[16];      /* hwmonN */
    char name[32];        /* MAX_SYSFS_ATTR_NAME_LENGTH (hwmon.c) */
};
struct nv61_hwmon_stats {
    uint32_t registered, unregistered, refused, bad_unregisters, leftovers;
    uint32_t reads, read_errors;
    uint32_t devices, files;          /* registered now */
};
int nv61_attribute_next(struct nv61 *, uint32_t after, struct nv61_attribute *);
int nv61_attribute_read(struct nv61 *, uint32_t id, char *, uint32_t bytes);
void nv61_hwmon_get_stats(struct nv61 *, struct nv61_hwmon_stats *);

/* fx-nv30 round 9 (design 21.2): the VRAM nouveau's TTM range manager
 * covers, [0, ram_user), as nvkm computes it before the module is bound, so
 * the owner's 3D heap (D3) never reaches past it. ram_user = the RAM size
 * minus the instance memory nvkm keeps at the end of VRAM
 * (nvkm/engine/device/user.c:158-162):
 *  - RAM size: 0x10020c & 0xff000000 on every NV30-NV4x/NV6x RAM
 *    constructor (fb/ramnv10.c:30, ramnv20.c:31, ramnv40.c:206,
 *    ramnv41.c:30, ramnv44.c:30, ramnv49.c:30, ramnv4e.c:30);
 *  - NV30-NV3x (nv04_instmem_new, engine/device/base.c): 512 KiB
 *    (instmem/nv04.c:165);
 *  - NV40 class (nv40_instmem_new): instmem/nv40.c:164-177, vs the PGRAPH
 *    unit count of 0x001540 bits 8-15, the class rule of nv44_gr_class
 *    (engine/gr/nv40.h:39-45).
 * boot0 is PMC_BOOT_0 (chipset decoded as nvkm_device_ctor does,
 * engine/device/base.c:2962-2963). 0 for a chipset outside NV30-NV4x/NV6x
 * or a RAM size not above the reservation. Shared by the platform
 * (nouveau61_platform.c layout) and the module test, which checks it
 * against the bound module's own ram_user. */
static inline uint64_t nv61_ram_user(uint32_t boot0, uint32_t r10020c, uint32_t r1540)
{
    uint32_t chipset = (boot0 & 0x1ff00000u) >> 20, vs = 0, size = r10020c & 0xff000000u;
    uint64_t reserved;
    if (!(boot0 & 0x1f000000u) || !((chipset >= 0x30 && chipset <= 0x4f) || chipset == 0x63 ||
                                    chipset == 0x67 || chipset == 0x68))
        return 0;
    if (chipset < 0x40) {
        reserved = 512u * 1024u;
    } else {
        int nv44 = (chipset & 0xf0u) == 0x60 || !(0x0aafu & (1u << (chipset & 0x0fu)));
        for (uint32_t bits = (r1540 & 0x0000ff00u) >> 8; bits; bits >>= 1)
            vs += bits & 1u;
        if (chipset == 0x40) reserved = 0x6aa0u * vs;
        else if (chipset < 0x43) reserved = 0x4f00u * vs;
        else if (nv44) reserved = 0x4980u * vs;
        else reserved = 0x4a40u * vs;
        reserved += 16u * 1024u;
        reserved *= 32u;
        reserved += 512u * 1024u;
        reserved += 512u * 1024u;
        reserved = (reserved + 4095u) & ~(uint64_t)4095u;
    }
    return size > reserved ? size - reserved : 0;
}
#endif
