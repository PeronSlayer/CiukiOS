/* SPDX-License-Identifier: MIT */
#ifndef CIUKI_LOGON_FRAME_H
#define CIUKI_LOGON_FRAME_H
#include "ui.h"
#include "../libdeskui/screen.h"
struct lui_frame {
    struct lui *ui;
    uint32_t design[LUI_W * LUI_H];
};
void lui_frame_bind(struct desktop *, struct lui_frame *, struct lui *);
void lui_frame_pointer(struct desktop *, struct lui *);
unsigned lui_pointer_shape(const struct lui *);
#endif
