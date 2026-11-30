/* SPDX-License-Identifier: MIT
 * fx-i740 round 6 (lead decision 1, option (a); amends fx-gpuplat D1,
 * docs/design/gpu-platform-complete.md 13.3.5): the DRM requests opengl32
 * sends for the first device of a process, as Windows 98's opengl32 reads
 * the ICD the display driver registered before its one DrvCreateContext:
 * one read-only QUERY whose reply names the family (ciuki_drm_info.driver),
 * then the selected module's OPEN, with no CLOSE between them (no OPEN a
 * module without a cm_driver for the family refuses and closes).
 *
 * The including WGL test calls open_sequence_note() first in its
 * gl_mesa_host_exchange, open_sequence_reset() after requests it sends
 * itself, and open_sequence_first() once its first context is current. */
#ifndef CIUKI_MESA_OPEN_SEQUENCE_H
#define CIUKI_MESA_OPEN_SEQUENCE_H
#include <assert.h>
#include <stdio.h>
#include <string.h>
static struct { char wire[64]; unsigned n; } open_sequence;
static inline void open_sequence_note(const struct ciuki_w32_render3d_args *a)
{
    char k = a->kind == CIUKI_DRM_QUERY ? 'Q' : a->kind == CIUKI_DRM_OPEN ? 'O' : a->kind == CIUKI_DRM_CLOSE ? 'C' : 0;
    if (k && open_sequence.n < sizeof open_sequence.wire - 1) open_sequence.wire[open_sequence.n++] = k;
}
static inline void open_sequence_reset(void) { memset(&open_sequence, 0, sizeof open_sequence); }
static inline unsigned open_sequence_count(char kind)
{
    unsigned n = 0;
    for (unsigned i = 0; i < open_sequence.n; i++) n += open_sequence.wire[i] == kind;
    return n;
}
/* The requests until the first context is current, exactly: "QO" (the
 * QUERY, then the OPEN); a capability context first (Wine's caps probing,
 * mesa_window_refusal.h WINDOW_MODEL_CAPS) adds its own read-only probe
 * QUERY after the first one ("QQ..."), a 32 bpp window drawable whose OPEN
 * the kernel refuses (EOPNOTSUPP, nothing to close) adds that OPEN
 * ("...OO"). Never a CLOSE; the module is selected by the first QUERY.
 * fx-gpumerge round 4: on the line with fx-gpuhist round 24 every family of
 * these tests presents windows, so the window case (window_model_case,
 * run before the first full-screen context) is a hardware context: its
 * OPEN is accepted and its CLOSE follows when the test deletes it ("...OC"
 * before the last "O"); on a 16 bpp desktop opengl32's window16 metadata
 * QUERY (mesa.c gl_mesa_window_16bit_family, gpuhist round 21) precedes it.
 * The first request is still the selecting QUERY and no CLOSE precedes the
 * first OPEN. */
static inline void open_sequence_first(const char *family, const char *expected)
{
    if (strcmp(open_sequence.wire, expected))
        fprintf(stderr, "%s first device: DRM wire %s, expected %s\n", family, open_sequence.wire, expected);
    assert(!strcmp(open_sequence.wire, expected));
    printf("PASS %s first device: DRM wire %s (the module chosen by the process's first QUERY; no CLOSE)\n",
           family, open_sequence.wire);
}
#endif
