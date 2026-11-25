/* SPDX-License-Identifier: GPL-2.0-only
 * fx-gpuplat round 6 (lead decision N6): the kernel's firmware hook of the
 * shared Linux DRM layer (struct linuxdrm_platform firmware /
 * firmware_release; docs/design/gpu-platform-complete.md 4.9, 12.6, 16.2).
 *
 * A module's request_firmware("radeon/R300_cp.bin") reads the image's file
 * of that Linux name below the FIRMWARE folder (FOLDER_ID_FIRMWARE,
 * C:/System/firmware; one subfolder level: <folder>/radeon/R300_cp.bin)
 * after checking it against the folder's manifest, which the image build
 * writes (scripts/build_image.py firmware_payloads):
 *
 *   C:/System/firmware/manifest.txt
 *     # comment lines
 *     <sha256, 64 lower-case hex> <bytes, decimal> <Linux firmware name>
 *
 * A name the manifest does not list: -ENOENT (Linux: no such file). A file
 * whose size or SHA-256 differs from its line, a manifest line that does
 * not parse, a name with more than one directory level: -EINVAL, recorded
 * (klog "[linuxdrm] firmware ... refused: ..."), the file never handed to
 * the module. No system volume: -ENOENT. Called in thread context with
 * interrupts enabled (the layer's request_firmware during a probe);
 * otherwise -EBUSY. The data stay in a page run until firmware_release. */
#ifndef CIUKI_LINUXDRM_FIRMWARE_KERNEL_H
#define CIUKI_LINUXDRM_FIRMWARE_KERNEL_H
#include <stddef.h>
#include <stdint.h>

#define LINUXDRM_FIRMWARE_MANIFEST "manifest.txt"
#define LINUXDRM_FIRMWARE_MAX_BYTES (16u << 20)        /* the layer's bound (firmware.c) */
#define LINUXDRM_FIRMWARE_MANIFEST_MAX (64u << 10)

int linuxdrm_kernel_firmware(void *ctx, const char *name, const void **data, size_t *bytes, void **cookie);
void linuxdrm_kernel_firmware_release(void *ctx, void *cookie);

/* The manifest line of `name` in `text` (the manifest's bytes): 0 with the
 * size and digest filled, -ENOENT when no line names it, -EINVAL for a
 * line that names it but does not parse. Exposed for the host tests. */
int linuxdrm_firmware_manifest_find(const char *text, size_t length, const char *name, uint32_t *bytes,
                                    uint8_t digest[32]);

struct linuxdrm_kernel_firmware_stats { uint32_t loaded, missing, refused, released, live; };
void linuxdrm_kernel_firmware_stats(struct linuxdrm_kernel_firmware_stats *);
#endif
