/* SPDX-License-Identifier: MIT
 * fx-hlreturn: USER learns of every Mesa frame on the leased screen.
 *
 * USER (user32 display.c app_frames) stops composing a program's windows
 * over the whole lease once the program's own renderer has shown a frame
 * there; the renderer says so with w32_user_display_presented(token,
 * generation). opengl32 reported only the frames it presented itself, so no
 * Mesa family ever did: in trial hl184.log the menu hidden under the first
 * game frame was then written over it as a black 640x480 rectangle.
 *
 * Every w32_gl_swap of the including test goes through this check, over the
 * family's real module and kernel table:
 *  - a full-screen hardware context: exactly one report, the live tuple;
 *  - a window (its GPU region or the RAM composition): no report, the
 *    desktop composes that frame. */
#ifndef CIUKI_MESA_PRESENTED_H
#define CIUKI_MESA_PRESENTED_H
#include <assert.h>
#include <stdio.h>
#include <w32/display_lease.h>
static struct { unsigned reports, frames, windowed, activating; DWORD token, generation; } mesa_presented;
extern int32_t w32_user_display_lease(uintptr_t, DWORD, DWORD, DWORD, struct dd_lease *);
void w32_user_display_presented(DWORD token, DWORD generation)
{
    mesa_presented.reports++; mesa_presented.token = token; mesa_presented.generation = generation;
}
static BOOL mesa_presented_swap(HDC dc, const char *file, int line)
{
    unsigned before = mesa_presented.reports;
    BOOL shown = w32_gl_swap(dc);
    unsigned reports = mesa_presented.reports - before;
    struct gl_context *c = gl_current();
    if (!shown || !c) { assert(!reports); return shown; }
    if (c->mesa_window || !c->mesa_private) { mesa_presented.windowed++; assert(!c->mesa_window || !reports); return shown; }
    /* A swap while the new grant still activates shows nothing (mesa.c
     * follow() == 0); the including test announces it. */
    if (mesa_presented.activating) { mesa_presented.activating--; assert(!reports); return shown; }
    if (reports != 1) {
        fprintf(stderr, "%s:%d: full-screen Mesa frame reported to USER %u times, expected once\n", file, line, reports);
        assert(reports == 1);
    }
    struct dd_lease live = {0};
    assert(!w32_user_display_lease(7, c->sw.width, c->sw.height, c->sw.rgb565 ? 16 : 32, &live) && live.active);
    assert(mesa_presented.token == live.token && mesa_presented.generation == live.generation);
    mesa_presented.frames++;
    return shown;
}
#define w32_gl_swap(dc) mesa_presented_swap((dc), __FILE__, __LINE__)
__attribute__((destructor)) static void mesa_presented_summary(void)
{
    if (mesa_presented.frames || mesa_presented.windowed)
        printf("fx-hlreturn: %u full-screen Mesa frames each reported to USER once with the live lease, "
               "%u window frames not reported PASS\n", mesa_presented.frames, mesa_presented.windowed);
}
#endif
