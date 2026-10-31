/* fx-selftest2: the desktop's part of the self-test display checks (kernel
 * core/selftest_checks.c, docs/design/self-test.md "Desktop protocol").
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef DESK_SELFTEST_FRAMES_H
#define DESK_SELFTEST_FRAMES_H
#include <stddef.h>
#include <stdint.h>
struct desktop;
/* accel-state: two full-screen damage frames (they re-query the engine and
 * relearn the VRAM rows as any frame does), then "desktop_accel" with the
 * capabilities, cache rows and pointer owner. frame-test: full-screen damage
 * frames, then the topmost movable window across the screen one step a
 * frame and back to where it was, then "desktop_frames" with the composite
 * and present time per frame of each part from the desktop's counters. */
enum { DESK_SELFTEST_IDLE, DESK_SELFTEST_ACCEL, DESK_SELFTEST_FRAMES };
#define DESK_SELFTEST_ACCEL_FRAMES 2u
#define DESK_SELFTEST_FULL_FRAMES 4u
#define DESK_SELFTEST_MOVE_FRAMES 16u
#define DESK_SELFTEST_STEP 24
#define DESK_SELFTEST_LIMIT_NS 10000000000ull
/* Start (or restart) a script. */
void desk_selftest_begin(struct desktop *, int kind, uint64_t now);
/* Once per service turn, before the frame decision: the next step once the
 * previous step's frame was drawn. When the script ends it writes the answer
 * line "[selftest] <figure> key=value..." (at most 240 bytes, the kernel's
 * debug-write bound) and returns its length; otherwise 0. */
int desk_selftest_turn(struct desktop *, uint64_t now, char *out, size_t size);
int desk_selftest_kind(void);
#endif
