/* SPDX-License-Identifier: MIT
 * fx-nv30 round 4: the records of the host test's Linux-side helpers
 * (tests/host/nv30_port_linux.c), shared with the host side
 * (tests/host/nv30_port_test.c). Freestanding: plain C types only. */
#ifndef NV30_PORT_LINUX_H
#define NV30_PORT_LINUX_H

/* The largest client mapping the test makes (pages). */
#define NV30T_MAP_PAGES 1024u

struct linuxdrm_file;
struct linuxdrm_device;

struct nv30t_info {
    struct linuxdrm_device *device;
    unsigned long long ram_user, vram_available, gart_available, kernel_push_addr;
    int kernel_chid, kernel_push_vram, fence_class;
};

/* Run with linuxdrm_call (one layer operation). Round 7: client mappings
 * are the layer's linuxdrm_map/linuxdrm_map_pages (the stand-in ops are
 * gone). */
int nv30t_info_op(void *arg);
struct nv30t_encoder_failure {
    unsigned phase, point;
    void (*fail_after)(unsigned); /* 1: next allocation; 0: disable */
};
int nv61_test_encoders_failure(void *arg);
/* fx-nvops final round: nouveau_hwmon_fini then nouveau_hwmon_init on the
 * bound device (the original pair of nouveau_drm_device_fini/_init), the
 * init with its point-th allocation failed (0: none). Returns the init's
 * answer; registered tells whether drm->hwmon holds a hwmon device. */
struct nv30t_hwmon_cycle {
    struct linuxdrm_device *device;
    unsigned point;
    void (*fail_after)(unsigned);
    int registered;
};
int nv30t_hwmon_cycle_op(void *arg);
#endif
