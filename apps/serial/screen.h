/* SPDX-License-Identifier: MIT
 * Terminal screen of the Serial Terminal (AX-8) and Telnet (NW-10): an 80x24
 * character grid with scroll-back and three emulations, as Windows 98
 * HyperTerminal and Telnet offer them: TTY (plain text), VT100/ANSI (DEC
 * VT100 control functions with ANSI X3.64 colours) and VT52. The VT100 set
 * covers cursor motion and addressing, scrolling regions (DECSTBM), index /
 * reverse index, insert/delete line and character, erase in display/line,
 * character erase, tab stops, save/restore cursor, origin and auto-wrap
 * modes, cursor-key and keypad application modes, insert and new-line
 * modes, the G0/G1 character sets with DEC special graphics, the alignment
 * pattern, device attributes and status reports (answered through reply). */
#ifndef CIUKI_SERIAL_SCREEN_H
#define CIUKI_SERIAL_SCREEN_H
#include <stddef.h>
#include <stdint.h>
#define SCREEN_COLS 80
#define SCREEN_ROWS 24
#define SCREEN_SCROLLBACK 399                /* Windows 98 Telnet's largest buffer */
#define SCREEN_BOLD 1
#define SCREEN_REVERSE 2
#define SCREEN_UNDERLINE 4
#define SCREEN_BLINK 8
#define SCREEN_DEFAULT_COLOR 0xff            /* fg in bits 0-3, bg in bits 4-7; 15 = default */
enum screen_emulation { SCREEN_TTY, SCREEN_VT100, SCREEN_VT52 };
struct screen_cell { uint8_t ch, attr, color; };
struct screen {
    struct screen_cell cells[SCREEN_ROWS][SCREEN_COLS];
    struct screen_cell history[SCREEN_SCROLLBACK][SCREEN_COLS]; unsigned history_count, history_first;
    unsigned history_limit;                  /* 0: SCREEN_SCROLLBACK; Telnet's buffer size otherwise */
    int row, col, saved_row, saved_col, attr, color, saved_attr, saved_color, saved_origin, saved_charset[2], saved_shift;
    int state, params[16], nparams, private_mode, wrap_pending, intermediate;
    unsigned bells;
    int ansi;                                /* enum screen_emulation (1 = VT100/ANSI, the default) */
    int top, bottom;                         /* scrolling region, inclusive */
    int origin, autowrap, cursor_keys, keypad, insert, newline, cursor_visible, reverse_video;
    int charset[2], shift;                   /* 'B' ASCII or '0' DEC special graphics; shift selects G1 */
    int form_feed_line;                      /* FF as LF (VT100 User Guide); 0: FF clears the screen (ANSI BBS, TTY) */
    uint8_t tabs[SCREEN_COLS];
    uint8_t reply[64]; unsigned reply_length;    /* bytes the terminal must send back (DA, DSR, VT52 identify) */
};
void screen_init(struct screen *, int emulation);
void screen_clear(struct screen *);
void screen_reset(struct screen *);          /* RIS: modes, region, tabs and the screen */
void screen_feed(struct screen *, const uint8_t *bytes, size_t length);
/* Row as text (no trailing blanks) into out (SCREEN_COLS + 1). */
void screen_row_text(const struct screen *, int row, char *out);
/* A scrolled-off line, 0 = newest; returns 0 when there is none. */
int screen_history_text(const struct screen *, unsigned back, char *out);
const struct screen_cell *screen_history_row(const struct screen *, unsigned back);
/* Keys: the bytes a key sends in the current emulation and modes (arrows,
 * PF1-PF4 on F1-F4, keypad application mode). arrows_cursor: Windows 98
 * Telnet's "VT100 Arrows" preference. Returns the length (0: not a terminal key). */
enum { SCREEN_KEY_UP = 1, SCREEN_KEY_DOWN, SCREEN_KEY_RIGHT, SCREEN_KEY_LEFT, SCREEN_KEY_PF1, SCREEN_KEY_PF2, SCREEN_KEY_PF3, SCREEN_KEY_PF4 };
size_t screen_key(const struct screen *, int key, char out[8]);
/* fx-area-accessories: the mouse selection of a terminal window (Edit > Copy, Paste and Select All of Windows 98
 * HyperTerminal and Telnet). Lines count from the oldest scrolled-off line (0) to the last live row; a selection
 * is the stream of cells from the anchor to the extent, in reading order. A click without a drag selects nothing. */
struct screen_selection { int active; unsigned anchor_line, anchor_col, line, col; };
unsigned screen_line_count(const struct screen *);                       /* history lines + SCREEN_ROWS */
const struct screen_cell *screen_line(const struct screen *, unsigned line);   /* NULL past the end */
unsigned screen_view_line(const struct screen *, int scroll_back, int row);    /* the line shown on a view row */
void screen_select_begin(struct screen_selection *, unsigned line, unsigned col);
void screen_select_extend(struct screen_selection *, unsigned line, unsigned col);
void screen_select_all(struct screen_selection *, const struct screen *);
void screen_select_clear(struct screen_selection *);
int screen_selected(const struct screen_selection *, unsigned line, unsigned col);
/* The selected text, rows joined by CR LF with trailing blanks removed. Returns its length; writes it (and a NUL)
 * only when cap is larger than that length, so a NULL out measures. */
size_t screen_selection_text(const struct screen *, const struct screen_selection *, char *out, size_t cap);
/* XRGB colour of a cell (paper and ink), with the defaults given. */
void screen_cell_colors(const struct screen_cell *, uint32_t default_ink, uint32_t default_paper, uint32_t *ink, uint32_t *paper);
#endif
