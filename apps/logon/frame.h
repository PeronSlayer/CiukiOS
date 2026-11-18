/* SPDX-License-Identifier: MIT */
#ifndef CIUKI_LOGON_FRAME_H
#define CIUKI_LOGON_FRAME_H
#include "ui.h"
#include "../libdeskui/screen.h"
/* fx-logon-latency: per-bind and per-compose costs of the system scene. */
struct lui_frame_stats {
    uint64_t diff_us, compose_us;
    uint64_t composed_px, damage_px;
    unsigned binds, full, damage_boxes;
    /* fx-logonui: design pixels repainted and compared, and the view's
     * paint time, per bind. */
    uint64_t painted_px, diffed_px, paint_us;
};
struct lui_frame {
    struct lui *ui;
    uint32_t design[LUI_W * LUI_H];
    /* fx-logon-latency: the design last handed to the compositor and the
     * physical sampling tables of the screen it was bound to. A bind on the
     * same screen, mode and DPI damages only the physical pixels whose
     * design source changed (hover, typing, status); anything else damages
     * the whole screen once and rebuilds the tables. */
    uint32_t shown[LUI_W * LUI_H];
    int shown_valid;
    const struct desktop *bound;
    unsigned width, height, dpi;
    int16_t rows[2048], band_cols[2048], mid_cols[2048];
    struct lui_frame_stats stats;
};
void lui_frame_bind(struct desktop *, struct lui_frame *, struct lui *);
void lui_frame_pointer(struct desktop *, struct lui *);
unsigned lui_pointer_shape(const struct lui *);
/* Forget the bound screen: the next bind damages everything (mode/theme). */
void lui_frame_invalidate(struct lui_frame *);
void lui_frame_stats_take(struct lui_frame *, struct lui_frame_stats *);
#endif
