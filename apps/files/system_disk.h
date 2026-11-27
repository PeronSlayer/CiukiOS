/* SPDX-License-Identifier: MIT -- private Files system-disk installer. */
#ifndef CIUKI_FILES_SYSTEM_DISK_H
#define CIUKI_FILES_SYSTEM_DISK_H
#include "model.h"
#include <ciuki/abi.h>
struct fm_system_disk {
    unsigned drive;
    uint32_t generation, sectors;
    int (*image)(int write, struct ciuki_floppy_image *, void *);
    int (*cancel)(void *);
    void *ctx;
};
int fm_system_boot_patch(const uint8_t boot[512], uint8_t *image, uint32_t sectors);
int fm_system_disk_install(const struct fm_vfs *, const struct fm_system_disk *);
#endif
