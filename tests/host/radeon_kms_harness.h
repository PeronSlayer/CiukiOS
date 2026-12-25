/* SPDX-License-Identifier: GPL-2.0-only
 * fx-r300 rounds 1-4: plain-C interface between the host test
 * (radeon_kms_cp_test.c: libc, the CP/GART/BIOS model, assertions) and the
 * Linux-side harness (radeon_kms_harness.c, compiled with the port's Linux
 * service headers). Round 2: the device is loaded by the CiukiOS seam
 * (radeon_kms_load: the upstream radeon_device_init with the BIOS units);
 * every request below is a real ioctl through radeon_kms_ioctl ->
 * radeon_drm_ioctl -> drm_ioctl -> radeon_ioctls_kms, with its argument in
 * this harness's memory (the "user" memory of the platform copies). */
#ifndef RADEON_KMS_HARNESS_H
#define RADEON_KMS_HARNESS_H
#include <stddef.h>

struct radeon_kms_file;

#define RK_BUS_AGP 0
#define RK_BUS_PCI 1
#define RK_BUS_PCIE 2

struct rk_status {
    int accel_working, ring_ready, wb_enabled, irq_installed, msi_enabled;
    unsigned int family, flags, num_gb_pipes, scratch_reg_fence;
    unsigned long long ring_gpu, wb_gpu, gtt_start, gtt_end, gtt_size, vram_start, vram_end, gart_table;
    unsigned long long stolen_vga_offset, gart_table_offset; /* VRAM byte offsets of the two kernel VRAM objects */
    unsigned long long last_fence_seq;
    int gart_pcie, is_atom_bios, have_bios, needs_reset, agp_head;
    unsigned int default_sclk, default_mclk;
    const char *asic;               /* "r300_asic", "r300_asic_pcie", "r420_asic" */
};

struct rk_reloc { unsigned int handle, read_domains, write_domain, flags; };

/* Real upstream display objects and GETRESOURCES through the primary. */
int rk_display_master(struct radeon_kms_file *f, int set);
int rk_ddx_transport(void);
int rk_ddx_libdrm(void);
int rk_worker_frozen_master(int fd);
int rk_display_pin_accounting(void);
int rk_frozen_pin_check(void);
/* Front-BO fault/proof probes on the real object: pin count, tiling,
 * reservation, unsignaled read/write fence, visibility and CPU flags. */
int rk_front_probe(unsigned int framebuffer, int operation);
void rk_iomap_fault(int fault);
int rk_iomap_probe(unsigned long long physical, int uncached);
int rk_front_mapping_query(const void *address, unsigned long long bytes,
                            unsigned long long *physical, int *applied);
int rk_ddx_queue_event(unsigned int type);
int rk_pid_probe_alloc(void);
int rk_display_disable(struct radeon_kms_file *f);
int rk_display_probe_crtc_alloc(int gamma);
int rk_display_counts(unsigned *crtcs, unsigned *encoders, unsigned *connectors);
int rk_display_coherent(struct radeon_kms_file *f, unsigned *legacy, unsigned *atom);
int rk_display_resources(struct radeon_kms_file *f, unsigned *crtcs, unsigned *encoders, unsigned *connectors);
int rk_identify(unsigned int device, unsigned int *family, unsigned int *flags);
int rk_diagnostics(unsigned int testing, int benchmarking);
void rk_diagnostic_options(int *testing, int *benchmarking);
/* fx-radeonops final round: port.c's device-file registry, sysfs_emit and
 * kstrtox parsers against drivers/base/core.c, fs/sysfs/file.c and
 * lib/kstrtox.c semantics; 0 or the failing check's line. */
int rk_device_file_glue(void);
/* The upstream device record after radeon_kms_load (0 when none). */
int rk_status(struct rk_status *status);

/* ioctls (return the ioctl result, 0 or -errno) */
int rk_version(struct radeon_kms_file *f, int *major, int *minor, int *patch, char *name, size_t name_bytes);
int rk_info(struct radeon_kms_file *f, unsigned int request, unsigned long long *value);
int rk_gem_info(struct radeon_kms_file *f, unsigned long long *gart, unsigned long long *vram, unsigned long long *visible);
int rk_gem_create(struct radeon_kms_file *f, unsigned long long bytes, unsigned int domain, unsigned int flags,
                  unsigned int *handle);
int rk_gem_mmap(struct radeon_kms_file *f, unsigned int handle, unsigned long long *offset);
int rk_gem_set_domain(struct radeon_kms_file *f, unsigned int handle, unsigned int read, unsigned int write);
int rk_gem_wait_idle(struct radeon_kms_file *f, unsigned int handle);
int rk_gem_busy(struct radeon_kms_file *f, unsigned int handle, unsigned int *domain);
int rk_gem_close(struct radeon_kms_file *f, unsigned int handle);
int rk_gem_userptr(struct radeon_kms_file *f);
int rk_gem_userptr_at(struct radeon_kms_file *, unsigned long long addr, unsigned long long size,
                      unsigned flags, unsigned *handle);
int rk_gem_flink(struct radeon_kms_file *f, unsigned int handle);
/* Round 7: DRM_IOCTL_GEM_OPEN of a flink name (the scanout object). */
int rk_gem_open(struct radeon_kms_file *f, unsigned int name, unsigned int *handle, unsigned long long *size);
/* fx-r300 c21: the same through linuxdrm_ioctl as the adapter issues it. */
struct linuxdrm_file;
int rk_layer_gem_open(struct linuxdrm_file *lf, unsigned int name, unsigned int *handle, unsigned long long *size);
int rk_layer_gem_mmap(struct linuxdrm_file *lf, unsigned int handle, unsigned long long *offset);
int rk_layer_gem_close(struct linuxdrm_file *lf, unsigned int handle);
/* fx-hostfail round 2: DROP_MASTER, SET_MASTER and an empty CREATE_LEASE
 * through the same path (the frozen gate's admitted and waiting requests). */
int rk_layer_drop_master(struct linuxdrm_file *lf);
int rk_layer_set_master(struct linuxdrm_file *lf);
int rk_layer_create_lease(struct linuxdrm_file *lf);
int rk_prime_export(struct radeon_kms_file *f, unsigned int handle);
int rk_cp_init(struct radeon_kms_file *f);   /* a DRI1 DRM_ROOT_ONLY number */
int rk_cp_idle(struct radeon_kms_file *f);   /* a DRI1 number answered by drm_invalid_op */
int rk_raw(struct radeon_kms_file *f, unsigned int cmd, void *arg);
/* The upstream CS ioctl with an IB chunk, a reloc chunk and a flags chunk. */
int rk_cs(struct radeon_kms_file *f, const unsigned int *ib, unsigned int ib_dw, const struct rk_reloc *relocs,
          unsigned int nrelocs);
int rk_cs_flags(struct radeon_kms_file *f, const unsigned int *ib, unsigned int ib_dw, const struct rk_reloc *relocs,
                unsigned int nrelocs, unsigned int flags0, unsigned int flags1);
int rk_gem_set_tiling(struct radeon_kms_file *f, unsigned int handle, unsigned int tiling_flags, unsigned int pitch);
/* Round 7: the object moved into the placement of a GEM domain (CPU: TTM_PL_SYSTEM). */
int rk_bo_move(struct radeon_kms_file *f, unsigned int handle, unsigned int domain);
/* Kernel-side facts about an object (through the client's handle). */
int rk_bo_where(struct radeon_kms_file *f, unsigned int handle, unsigned int *mem_type, unsigned long long *gpu,
                int *pinned);
/* radeon_fence_wait_empty on the GFX ring. */
int rk_idle(void);
/* The interrupt handler the module registered (request_irq), its line. */
unsigned int rk_irq_line(void);
#endif
