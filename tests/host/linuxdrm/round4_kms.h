/* SPDX-License-Identifier: GPL-2.0-only
 * fx-gpuplat round 4, host tests only: the display "hardware" of the
 * ciukikms test module (round4_kms.c) as both halves of
 * linuxdrm_kms_test.c see it. Plain C types only. */
#ifndef CIUKI_ROUND4_KMS_H
#define CIUKI_ROUND4_KMS_H
struct ciuki_kms_hw {
    int connected;               /* the connector's detect answer */
    int enabled;                 /* the pipe scans out */
    unsigned width, height, fb_id;
    void *scanout;               /* the scanned-out buffer's memory */
    unsigned enables, disables, updates, mode_sets;
};
extern struct ciuki_kms_hw ciuki_kms_hw;
extern const struct linuxdrm_module ciuki_kms_provider, ciuki_kms_objects, ciuki_kms_nopolicy, ciuki_kms_badpolicy,
    ciuki_kms_unknownpolicy, ciuki_kms_legacy_provider, ciuki_kms_legacy_objects, ciuki_kms_render_provider;
int ciuki_kms_hotplug(void *arg);      /* drm_kms_helper_hotplug_event */
int ciuki_kms_misbehave(void *arg);    /* the module commits in-kernel: *(int *)arg gets the answers */
int ciuki_kms_legacy_misbehave(void *arg);   /* the legacy module's set_config: *(int *)arg */
int ciuki_kms_i2c_test(void *arg);
int ciuki_kms_i2c_oom(void *arg);
#endif
