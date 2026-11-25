/* SPDX-License-Identifier: GPL-2.0-only
 * fx-r300 round 1: seam between the Linux v6.1.100 radeon KMS units (with
 * their service header include/ciuki_radeon_kms_linux.h and port.c) and the
 * CiukiOS side (the radeon2d-hosted owner, owner.c, or a host test). Plain C
 * types only: this header is included both by translation units that use
 * the Linux fixed-width names and by units that use <stdint.h>.
 *
 * One device per boot (the baseline has one display owner); bind() installs
 * the services the port forwards every Linux call to. Nothing here maps a
 * client, probes PCI or installs an interrupt line. */
#ifndef CIUKI_RADEON_KMS_H
#define CIUKI_RADEON_KMS_H
#include <stddef.h>
#include <stdarg.h>

struct radeon_kms_platform {
    void *ctx;
    /* Kernel heap; zeroed by the port when Linux asks for it. */
    void *(*alloc)(void *ctx, size_t bytes);
    void (*free)(void *ctx, void *pointer);
    /* The owner's lent register mapping (BAR2), byte offsets < register_bytes. */
    unsigned int (*read)(void *ctx, unsigned int reg);
    void (*write)(void *ctx, unsigned int reg, unsigned int value);
    unsigned char (*read8)(void *ctx, unsigned int reg);
    void (*write8)(void *ctx, unsigned int reg, unsigned char value);
    unsigned long long (*now_us)(void *ctx);
    void (*delay_us)(void *ctx, unsigned long us);
    /* One scheduler tick of a wait whose condition Linux re-evaluates;
     * non-zero ends the wait (teardown, signal). The port runs the polled
     * interrupt handler and due work after each tick. */
    int (*tick)(void *ctx);
    /* Pinned, coherent, contiguous, below 1 GiB; *bus is the bus address. */
    void *(*dma_alloc)(void *ctx, size_t bytes, unsigned long long *bus);
    void (*dma_free)(void *ctx, void *cpu, size_t bytes, unsigned long long bus);
    /* The FIRMWARE folder: name is the Linux name ("radeon/R300_cp.bin"). */
    int (*firmware)(void *ctx, const char *name, const unsigned char **data, size_t *bytes);
    void (*firmware_release)(void *ctx, const unsigned char *data, size_t bytes);
    /* PCI configuration space of the owner's function (no other device). */
    int (*config)(void *ctx, int write, unsigned int where, unsigned int bytes, unsigned int *value);
    /* The current ioctl caller's memory (the transport's drm_user_copy);
     * both return the bytes not copied, as Linux. */
    unsigned long (*copy_from_user)(void *ctx, void *to, unsigned long long from, unsigned long n);
    unsigned long (*copy_to_user)(void *ctx, unsigned long long to, const void *from, unsigned long n);
    void (*vlog)(void *ctx, int level, const char *fmt, va_list ap);
    /* An upstream BUG/WARN, an excluded path that ran, or an MMIO access
     * outside the lent BAR: the owner quarantines the 3D service. */
    void (*fault)(void *ctx, const char *what, const char *file, int line);
    /* ioremap(register_base) returns register_window, the owner's CPU
     * mapping of BAR2 (only its range is checked; every access inside it
     * goes through read/write above). Other readl/writel addresses are
     * kernel mappings Linux made itself (kmapped VRAM, e.g. the PCIE GART
     * table) and are accessed directly, as Linux does. */
    unsigned long long register_base;
    void *register_window;
    unsigned int register_bytes;
};

struct radeon_kms_counters {
    unsigned long long reads, writes, faults, excluded_calls, irq_polls, work_runs, firmware_loads;
};

/* 0, or -16 (EBUSY) while another platform is bound. */
int radeon_kms_bind(const struct radeon_kms_platform *platform);
/* Refused (-16) while work items or the interrupt handler are registered. */
int radeon_kms_unbind(void);
/* The owner's poll: delivers the polled interrupt (the handler request_irq
 * registered, as if its line fired) and runs due work items. */
void radeon_kms_poll(void);
void radeon_kms_counters(struct radeon_kms_counters *out);
/* Linux v6.1.100 drm_pciids.h identity of an admitted device: family is a
 * radeon_family value, flags the RADEON_* flags of the table entry.
 * -95 (EOPNOTSUPP) for every device outside the frozen list of
 * docs/design/f7-family-radeon-r300.md section 2. */
int radeon_kms_identify(unsigned int vendor, unsigned int device, unsigned int *family, unsigned int *flags);
#endif
