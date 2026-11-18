/* SPDX-License-Identifier: MIT
 * LOGON_UI uses the desktop presenter with a system-scene callback, but
 * runs no user shell, accessibility overlays, internal windows or clients.
 * Define the presenter's optional hooks explicitly: shipped images must
 * pass the SDK's undefined-symbol check even for weak references.
 * Link this file only into LOGON_UI, never into the desktop or libdeskui.
 */
#include "../desktop/desktop.h"

struct desk_box desk_shell_notification_bounds(const struct desktop *d)
{ (void)d; return (struct desk_box){0}; }
unsigned desk_access_overlay(const struct desktop *d, struct desk_box *boxes)
{ (void)d; (void)boxes; return 0; }
unsigned desk_shell_occluders(const struct desktop *d, struct desk_box *boxes)
{ (void)d; (void)boxes; return 0; }
const uint32_t *desk_shell_window_icon(struct desktop *d, int index, int size)
{ (void)d; (void)index; (void)size; return NULL; }

void desk_shell_background(struct desktop *d, struct desk_box clip)
{ (void)d; (void)clip; }
void desk_shell_topbar(struct desktop *d, struct desk_box clip)
{ (void)d; (void)clip; }
void desk_shell_bar(struct desktop *d, struct desk_box clip)
{ (void)d; (void)clip; }
void desk_shell_overlay(struct desktop *d, struct desk_box clip)
{ (void)d; (void)clip; }
void desk_shell_start(struct desktop *d, struct desk_box clip)
{ (void)d; (void)clip; }
void desk_shell_reconcile(struct desktop *d)
{ (void)d; }
void desk_access_reconcile(struct desktop *d)
{ (void)d; }
void desk_v3_present_complete(struct desktop *d)
{ (void)d; }
void desk_v3_restore_frame(struct desktop *d, uint64_t now_ns)   /* fx-gllost: no leases in LOGON_UI */
{ (void)d; (void)now_ns; }
void desk_gfx_complete(struct desktop *d, int index, int result, uint64_t completed, uint64_t next)
{ (void)d; (void)index; (void)result; (void)completed; (void)next; }
void desk_internal_paint(struct desktop *d, int index, struct desk_box content, struct desk_box clip)
{ (void)d; (void)index; (void)content; (void)clip; }
void access_mag_paint(uint32_t *dst, size_t dst_stride, struct access_mag_box panel,
                      const uint32_t *screen, size_t screen_stride, struct access_mag_box source,
                      unsigned level, int invert, uint32_t border)
{
    (void)dst; (void)dst_stride; (void)panel; (void)screen; (void)screen_stride;
    (void)source; (void)level; (void)invert; (void)border;
}
/* fx-sessionend: the desktop's session-end card (session_screen.c) is not
 * part of LOGON_UI, which paints its own session-end screens. */
void desk_sescreen_reconcile(struct desktop *d)
{ (void)d; }
