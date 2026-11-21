/* fx-selftest2: scripted repaint for the self-test (selftest_frames.h). One
 * script at a time, owned by the desktop process. Its figures are deltas of
 * the compositor's own counters (struct desk_frame_stats: every frame
 * desk_redraw draws adds its composite and present time), so they price what
 * an ordinary frame costs, the engine copy of a moved window included.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <stdio.h>
#include <string.h>
#include "desktop.h"
#include "selftest_frames.h"

enum { STAGE_FULL, STAGE_MOVE, STAGE_RESTORE };
struct part { uint64_t frames, composite_ns, present_ns, copies, bytes; };
static struct {
    int kind, stage, window, complete;
    unsigned issued, target;
    uint64_t frames_at, deadline;
    int32_t x0, y0, dx, width, height;
    struct desk_frame_stats base;
    struct part full, move;
} script;

int desk_selftest_kind(void) { return script.kind; }
/* fx-endtask: the counters since the desktop started; d->stats restarts every
 * 2 s sample (desk_stats_sample), so a difference of two d->stats reads can
 * go backwards across a sample boundary. */
static struct desk_frame_stats totals(const struct desktop *d)
{ struct desk_frame_stats t; desk_stats_total(d, &t); return t; }
void desk_selftest_begin(struct desktop *d, int kind, uint64_t now)
{
    memset(&script, 0, sizeof(script));
    script.kind = kind; script.stage = STAGE_FULL; script.window = -1;
    script.target = kind == DESK_SELFTEST_ACCEL ? DESK_SELFTEST_ACCEL_FRAMES : DESK_SELFTEST_FULL_FRAMES;
    script.deadline = now + DESK_SELFTEST_LIMIT_NS;
    script.base = totals(d); script.frames_at = script.base.frames;
}
static void part_end(const struct desktop *d, struct part *p)
{
    const struct desk_frame_stats now = totals(d), *s = &now, *b = &script.base;
    p->frames = s->frames - b->frames; p->composite_ns = s->composite_ns - b->composite_ns;
    p->present_ns = s->present_ns - b->present_ns; p->copies = s->accel_copies - b->accel_copies;
    p->bytes = s->lfb_bytes - b->lfb_bytes;
}
static unsigned long long per_frame(uint64_t value, uint64_t frames, uint64_t unit)
{ return frames ? (unsigned long long)(value / frames / unit) : 0ull; }
/* The topmost window a drag moves with the engine copy (desk_move: an
 * ordinary client window, neither minimized nor rolled up). */
static int movable_window(const struct desktop *d)
{
    int best = -1;
    for (int i = 0; i < DESK_CLIENTS; i++) {
        const struct desk_client *c = &d->clients[i];
        if (!c->window || c->minimized || c->collapsed || c->internal || c->closing || !c->order) continue;
        if (best < 0 || c->order > d->clients[best].order) best = i;
    }
    return best;
}
/* Across the wider free side, one step a frame, at most MOVE_FRAMES steps. */
static unsigned move_plan(const struct desktop *d, int i)
{
    const struct desk_client *c = &d->clients[i];
    script.x0 = c->frame.x; script.y0 = c->frame.y; script.width = c->frame.w; script.height = c->frame.h;
    int32_t right = (int32_t)d->width - c->frame.w - c->frame.x, left = c->frame.x;
    int32_t room = right >= left ? right : left;
    script.dx = right >= left ? DESK_SELFTEST_STEP : -DESK_SELFTEST_STEP;
    unsigned steps = room > 0 ? (unsigned)(room / DESK_SELFTEST_STEP) : 0u;
    return steps > DESK_SELFTEST_MOVE_FRAMES ? DESK_SELFTEST_MOVE_FRAMES : steps;
}
static int window_live(const struct desktop *d)
{ return script.window >= 0 && d->clients[script.window].window && !d->clients[script.window].closing; }
static int answer(const struct desktop *d, char *out, size_t size)
{
    int n;
    if (script.kind == DESK_SELFTEST_ACCEL) {
        const char *pointer = d->hw_cursor ? "hw" : d->hw_cursor_shown ? "hiding" : "sw";
        n = snprintf(out, size, "[selftest] desktop_accel caps=%u vram_rows=%u pointer=%s shown=%d accel=%d frames=%llu complete=%d",
                     (unsigned)d->accel_caps, d->vram_end > d->vram_first ? (unsigned)(d->vram_end - d->vram_first) : 0u,
                     pointer, d->hw_cursor_shown ? 1 : 0, d->accel ? 1 : 0, (unsigned long long)script.full.frames,
                     script.complete);
    } else {
        char window[24];
        if (script.window >= 0) snprintf(window, sizeof(window), "%dx%d", (int)script.width, (int)script.height);
        else snprintf(window, sizeof(window), "none");
        const struct part *f = &script.full, *m = &script.move;
        n = snprintf(out, size, "[selftest] desktop_frames full=%llu full_composite_us=%llu full_present_us=%llu "
                     "move=%llu move_composite_us=%llu move_present_us=%llu move_copies=%llu move_bytes=%llu "
                     "window=%s step=%d complete=%d",
                     (unsigned long long)f->frames, per_frame(f->composite_ns, f->frames, 1000u),
                     per_frame(f->present_ns, f->frames, 1000u), (unsigned long long)m->frames,
                     per_frame(m->composite_ns, m->frames, 1000u), per_frame(m->present_ns, m->frames, 1000u),
                     (unsigned long long)m->copies, per_frame(m->bytes, m->frames, 1u), window, (int)script.dx,
                     script.complete);
    }
    script.kind = DESK_SELFTEST_IDLE;
    return n > 0 && (size_t)n < size ? n : 0;
}
int desk_selftest_turn(struct desktop *d, uint64_t now, char *out, size_t size)
{
    if (!script.kind) return 0;
    if (now >= script.deadline) {
        /* A frame that never came: what was measured, the window put back. */
        if (script.stage == STAGE_FULL) part_end(d, &script.full);
        else if (script.stage == STAGE_MOVE) part_end(d, &script.move);
        if (script.stage != STAGE_FULL && window_live(d)) desk_move(d, script.window, script.x0, script.y0);
        script.complete = 0;
        return answer(d, out, size);
    }
    if (script.issued && totals(d).frames == script.frames_at) return 0; /* its frame is still owed */
    switch (script.stage) {
    case STAGE_FULL:
        if (script.issued < script.target) {
            desk_damage_add(&d->damage, (struct desk_box){0, 0, (int32_t)d->width, (int32_t)d->height}, d->width, d->height);
            break;
        }
        part_end(d, &script.full);
        if (script.kind == DESK_SELFTEST_ACCEL) { script.complete = 1; return answer(d, out, size); }
        script.window = movable_window(d);
        script.target = script.window >= 0 ? move_plan(d, script.window) : 0;
        if (script.target < 2) { script.complete = 1; return answer(d, out, size); }
        script.stage = STAGE_MOVE; script.issued = 0; script.base = totals(d);
        desk_move(d, script.window, script.x0 + script.dx, script.y0); /* the first step */
        break;
    case STAGE_MOVE:
        if (script.issued < script.target && window_live(d)) {
            desk_move(d, script.window, script.x0 + script.dx * (int32_t)(script.issued + 1), script.y0);
            break;
        }
        part_end(d, &script.move);
        script.stage = STAGE_RESTORE; script.issued = 0; script.target = 1;
        if (!window_live(d)) { script.complete = 1; return answer(d, out, size); }
        desk_move(d, script.window, script.x0, script.y0); /* back where it was, not measured */
        break;
    default:
        script.complete = 1;
        return answer(d, out, size);
    }
    script.issued++; script.frames_at = totals(d).frames;
    return 0;
}
