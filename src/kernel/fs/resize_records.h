/* fx-resizeowner: records on a FAT volume that name its physical layout,
 * for the resizer's record services (fatresize.h). Audit and decisions:
 * docs/validation/fx-resizeowner.md.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_RESIZE_RECORDS_H
#define CIUKI_RESIZE_RECORDS_H
#include "fatresize.h"

/* fatresize_services.check_records / .relocate_records (ctx unused). */
int resize_records_check(void *ctx, const struct fatresize_view *view, char *reason, size_t reason_size);
int resize_records_relocate(void *ctx, const struct fatresize_view *view, char *reason, size_t reason_size);

/* OWNER stores (owner_relocate.c). */
int owner_resize_check(const struct fatresize_view *view, char *reason, size_t reason_size);
int owner_resize_relocate(const struct fatresize_view *view, char *reason, size_t reason_size,
                          unsigned *remapped, unsigned *kept);
#endif
