/* SPDX-License-Identifier: MIT */
#ifndef CIUKI_LOGON_FRAME_H
#define CIUKI_LOGON_FRAME_H
#include "ui.h"
#include "../libdeskui/screen.h"
#include "motion.h"
#define LUI_MOTION_SEGMENTS 8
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
    /* fx-animfluid: the screen-change dissolve (motion.h). from holds the
     * outgoing image (the shown design, or the bare static layer for a SHOW)
     * for the rows of box widened by the drift; shown is what the screen
     * shows, so the compositor samples it and every animation frame damages
     * only the pixels whose blended value changed. from is allocated at the
     * first dissolve (the desktop's session-end card never asks for one). */
    uint32_t *from;
    uint32_t scratch[LUI_W];
    struct {
        int pending, kind, direction, active, clock;   /* clock: the progress clock runs */
        uint64_t start_us;
        uint64_t built_us, shown_us;   /* clock time of the frame built / last presented */
        int paced;                     /* a frame of this dissolve is on the screen */
        struct du_rect box;
        unsigned progress;   /* the last frame's eased progress, 0..256 */
        struct du_rect seg[8];   /* the rectangles each frame recomputes (frame.c) */
        unsigned segments;
        int16_t run[LUI_H];      /* plain runs of the static layer across box */
    } tr;
    unsigned tr_started;   /* dissolves started (the native loop's record) */
    /* fx-animfluid: the content bounds of the design (lui_content_bounds);
     * outside them the design equals the static layer. */
    struct du_rect bounds[2];
    int bounds_valid;
};
void lui_frame_bind(struct desktop *, struct lui_frame *, struct lui *);
void lui_frame_pointer(struct desktop *, struct lui *);
unsigned lui_pointer_shape(const struct lui *);
/* Forget the bound screen: the next bind damages everything (mode/theme). */
void lui_frame_invalidate(struct lui_frame *);
void lui_frame_stats_take(struct lui_frame *, struct lui_frame_stats *);
/* fx-animfluid: the next bind animates the change it presents: kind
 * LUI_MOTION_SCREEN dissolves from the image on the screen (needs a bound
 * frame on the same screen; otherwise the change is immediate),
 * LUI_MOTION_SHOW from the bare static layer (the console was elsewhere).
 * direction +1 forward, -1 back. A request while a dissolve runs restarts it
 * from the image shown at that moment, so nothing ever jumps. */
void lui_frame_transition(struct lui_frame *, int kind, int direction);
/* A dissolve is requested or running: bind every frame until it lands. */
int lui_frame_animating(const struct lui_frame *);
/* fx-animfluid round 3: the frame bound last is on the screen (now: the
 * view's microsecond clock). Starts a SHOW's clock after its first frame and
 * bounds how far the next frame may advance (LUI_MOTION_CATCHUP_US). */
void lui_frame_presented(struct lui_frame *, uint64_t now);
/* Cancels a running dissolve: the next bind presents the target at once. */
void lui_frame_transition_cancel(struct lui_frame *);
#endif
