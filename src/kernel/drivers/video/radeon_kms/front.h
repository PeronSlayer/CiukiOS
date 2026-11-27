/* Private KMS front-BO lifetime, not a userspace ABI. SPDX-License-Identifier: MIT */
#ifndef CIUKI_RADEON_KMS_FRONT_H
#define CIUKI_RADEON_KMS_FRONT_H
struct linuxdrm_file;
/* All entries require the existing serialized display/DRM reservation and
 * a retained module/binding, as ddx_transport.h does. This API does not
 * establish that outer lifecycle or a registry view. */
/* Immutable metadata. No field, including token, grants direct CPU access. */
struct radeon_kms_front {
    unsigned int token;
    unsigned int framebuffer;
    unsigned int crtc;
    unsigned int width;
    unsigned int height;
    unsigned int pitch;
    unsigned int format;
    /* Driver/TTM request. Platform memtype may strengthen WC to UC; this
     * is not a PTE/MTRR attestation or permission to create a new alias. */
    unsigned int ttm_caching;
    unsigned long long physical;
    unsigned long long bytes;
};
/* Callback is synchronous under the BO reservation. It must not retain the
 * pointer or enter other display/DRM services. I/O memory, with the cache
 * request above and an authoritative UC/WC mapping query checked before
 * entry; the caller owns display and registry-view exclusion. The read-only
 * linuxdrm_iomap_query may describe this mapping within the callback. */
typedef int (*radeon_kms_front_access_fn)(void *ctx, void *pixels,
                                         const struct radeon_kms_front *front);
int radeon_kms_front_acquire_file(struct linuxdrm_file *, unsigned int framebuffer,
                                 unsigned int crtc, struct radeon_kms_front *out);
int radeon_kms_front_access_file(struct linuxdrm_file *, const struct radeon_kms_front *,
                                radeon_kms_front_access_fn, void *ctx);
/* After owner loss, the lifecycle caller first proves DMA stopped and
 * settles fences through the existing owner teardown. Terminal layer
 * quarantine retains references. Normal VT/master loss permits release. */
int radeon_kms_front_release_file(struct linuxdrm_file *, const struct radeon_kms_front *);
int radeon_kms_front_file_busy(const struct linuxdrm_file *);
int radeon_kms_front_live(void);
int radeon_kms_front_accessing(void);
#endif
