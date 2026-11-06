/* SPDX-License-Identifier: MIT */
#ifndef CIUKI_DESKTOP_FILE_ITEM_H
#define CIUKI_DESKTOP_FILE_ITEM_H
#include "../files/model.h"
#include <errno.h>
/* A captured item whose volume, type or media generation changed since the
 * user acted. newlib has no ESTALE; this private outcome never crosses a
 * kernel or SDK boundary (as in apps/control/components.h). */
#ifndef ESTALE
#define ESTALE 116
#endif
/* Private shell identity. Capture once from the displayed object, then pass
 * this value through every queue, confirmation and transfer. Never resolve a
 * captured path through the merged Desktop adapter again. */
struct desk_file_item {
    char path[FM_PATH];
    struct fm_meta meta;
    int volume;
    uint32_t generation;
    int known;
};
#endif
