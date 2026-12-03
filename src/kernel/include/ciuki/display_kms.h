/* Internal KMS console provider; no user ABI. SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_DISPLAY_KMS_H
#define CIUKI_DISPLAY_KMS_H
#include <ciuki/abi.h>
#include <ciuki/ckm_export.h>
struct display_kms_provider {
    int (*query)(struct ciuki_display_info *);
    int (*refresh)(struct ciuki_display_refresh *);
    int (*set)(uint16_t, uint32_t refresh_millihz);
    int (*blank)(bool);
    int (*firmware_begin)(void);
    int (*firmware_end)(bool broker_released);
    void (*poll)(void);
    uint16_t firmware_mode; /* VBE fallback, independent of provider IDs */
    uint32_t firmware_base;
};
CKM_EXPORT_RETAINS(display_slot, display_kms_unregister) int display_kms_register(const struct display_kms_provider *);
CKM_EXPORT void display_kms_unregister(const struct display_kms_provider *);
CKM_EXPORT void display_kms_changed(void);
#endif
