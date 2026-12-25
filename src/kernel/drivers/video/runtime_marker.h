/* Common display ownership marker; private to fbdev and the attempt store.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_VIDEO_RUNTIME_MARKER_H
#define CIUKI_VIDEO_RUNTIME_MARKER_H
#include <ciuki/display_driver.h>
/* Thread context, outside presenter. BEGIN commits before activation; CLEAR
 * is allowed only for a session this boot began, after a healthy idle proof.
 * Cold markers are consumed only by the keyed ASD / explicit retry policy. */
int display_attempt_runtime(struct vfs *, const char *, const struct pci_func *, bool clear);
#endif
