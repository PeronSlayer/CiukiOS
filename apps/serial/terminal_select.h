/* SPDX-License-Identifier: MIT
 * fx-area-accessories: shared mouse selection of the Serial Terminal and Telnet windows (screen.h
 * struct screen_selection). Header-only: both views draw the same 80x24 grid. */
#ifndef CIUKI_SERIAL_TERMINAL_SELECT_H
#define CIUKI_SERIAL_TERMINAL_SELECT_H
#include "screen.h"
#include "../libdeskui/deskui.h"
#include <stdlib.h>
#include <string.h>
/* Left-button press, drag and release on the grid. Returns 1 when the selection changed (repaint). */
static inline int terminal_select_pointer(struct screen_selection *sel, const struct screen *s, int scroll_back,
                                          struct du_rect grid, int cell_w, int cell_h, const struct du_event *e)
{
    if (e->type != DU_EV_POINTER) return 0;
    if (e->index != DU_POINTER_DOWN && e->index != DU_POINTER_MOVE) return 0;
    if (e->key != 1) return 0;
    int col = (e->x - grid.x) / cell_w, row = (e->y - grid.y) / cell_h;
    if (e->x < grid.x) col = 0;
    if (e->y < grid.y) row = 0;
    if (col < 0) col = 0; else if (col >= SCREEN_COLS) col = SCREEN_COLS - 1;
    if (row < 0) row = 0; else if (row >= SCREEN_ROWS) row = SCREEN_ROWS - 1;
    unsigned line = screen_view_line(s, scroll_back, row);
    int was = sel->active;
    if (e->index == DU_POINTER_DOWN) { screen_select_begin(sel, line, (unsigned)col); return was; }
    unsigned old_line = sel->line, old_col = sel->col;
    screen_select_extend(sel, line, (unsigned)col);
    return was != sel->active || old_line != sel->line || old_col != sel->col;
}
/* Copies the selection to the clipboard; returns 0, or -1 when there is none or memory is short. */
static inline int terminal_select_copy(const struct screen *s, const struct screen_selection *sel)
{
    size_t n = screen_selection_text(s, sel, NULL, 0);
    if (!sel->active) return -1;
    char *text = malloc(n + 1); if (!text) return -1;
    screen_selection_text(s, sel, text, n + 1);
    int r = du_clipboard_set_n(text, n); free(text); return r ? -1 : 0;
}
#endif
