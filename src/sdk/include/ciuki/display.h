/* SPDX-License-Identifier: MIT */
#ifndef CIUKI_DISPLAY_H
#define CIUKI_DISPLAY_H
#include <ciuki/abi.h>
/* These calls return 0 or a negative errno (they do not translate to -1).
 * Query requires version=CIUKI_DISPLAY_VERSION and size=sizeof(*info). */
int ciuki_display_query(struct ciuki_display_info *);
/* Return 0 or a negative errno. Initialize version/size before either call. */
int ciuki_display_recovery_query(struct ciuki_display_recovery *);
int ciuki_display_recovery_retry(struct ciuki_display_recovery *);
/* The desktop's UI language for the kernel's recovery screens:
 * CIUKI_DISPLAY_LANGUAGE_ENGLISH or CIUKI_DISPLAY_LANGUAGE_ITALIAN. Only the
 * desktop process may call it (-EPERM otherwise). */
int ciuki_display_language(unsigned language);
int ciuki_display_set(uint16_t mode_id);
int ciuki_display_set_refresh(uint16_t mode_id,uint32_t millihz);
int ciuki_display_monitor(struct ciuki_monitor_info *);
int ciuki_display_refresh(struct ciuki_display_refresh *);
int ciuki_display_refresh_request(struct ciuki_display_refresh *);
#endif
