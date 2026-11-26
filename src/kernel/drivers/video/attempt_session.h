/* Private display-session persistence; no public SDK/ABI.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_VIDEO_ATTEMPT_SESSION_H
#define CIUKI_VIDEO_ATTEMPT_SESSION_H
#include <ciuki/display_driver.h>
/* Worker context, under the caller's bounded VFS request. BEGIN returns
 * previous for an unfinished/held session. The caller logs it as diagnostic
 * history; functional bring-up authorizes hardware. END follows a clean
 * idle/close. Storage errors do not establish a GPU fault. */
int display_attempt_session(struct vfs *, const char *, const struct pci_func *,
    bool clear, bool *previous);
#endif
