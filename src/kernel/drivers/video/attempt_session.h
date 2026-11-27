/* Private display-session persistence; no public SDK/ABI.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_VIDEO_ATTEMPT_SESSION_H
#define CIUKI_VIDEO_ATTEMPT_SESSION_H
#include <ciuki/display_driver.h>
#include "../../include/ciuki/ckm_export.h"   /* fx-kmod K2: CKM_EXPORT, any include path */
/* Worker context, under the caller's bounded VFS request. BEGIN returns
 * previous for an unfinished/held session. The caller logs it as diagnostic
 * history; functional bring-up authorizes hardware. END follows a clean
 * idle/close. Storage errors do not establish a GPU fault. */
CKM_EXPORT int display_attempt_session(struct vfs *, const char *, const struct pci_func *,
    bool clear, bool *previous);
#endif
