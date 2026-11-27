/* SPDX-License-Identifier: MIT
 * Terminal screen model: TTY, DEC VT100 (with ANSI colours) and VT52.
 * Sources: DEC VT100 User Guide EK-VT100-UG-003 chapter 3 (programming
 * the VT100: ANSI mode control functions, VT52 mode escape sequences,
 * character sets, modes, reports), https://vt100.net/docs/vt100-ug/chapter3.html;
 * ECMA-48 5th edition (CSI parameter syntax, SGR 30-47 colours, ICH/DCH/ECH/
 * IL/DL/CHA/VPA); P. Williams' VT500-series parser state diagram
 * (https://vt100.net/emu/dec_ansi_parser) for aborted and private sequences. */
#include "screen.h"
#include <string.h>

enum { S_NORMAL, S_ESC, S_CSI, S_HASH, S_CHARSET0, S_CHARSET1, S_VT52_Y1, S_VT52_Y2 };
static struct screen_cell blank(const struct screen *s) { return (struct screen_cell){' ', 0, (uint8_t)(s->color | 0x0f)}; }
static void erase(struct screen *s, int row, int from, int to)
{ for (int x = from; x <= to && x < SCREEN_COLS; x++) if (x >= 0) s->cells[row][x] = blank(s); }
void screen_clear(struct screen *s)
{
    for (int y = 0; y < SCREEN_ROWS; y++) for (int x = 0; x < SCREEN_COLS; x++) s->cells[y][x] = (struct screen_cell){' ', 0, SCREEN_DEFAULT_COLOR};
    s->row = s->col = 0; s->wrap_pending = 0;
}
void screen_reset(struct screen *s)
{
    s->attr = 0; s->color = SCREEN_DEFAULT_COLOR; s->top = 0; s->bottom = SCREEN_ROWS - 1;
    s->origin = s->cursor_keys = s->keypad = s->insert = s->newline = s->reverse_video = 0; s->autowrap = 1; s->cursor_visible = 1;
    s->charset[0] = s->charset[1] = 'B'; s->shift = 0; s->state = 0;
    s->saved_row = s->saved_col = 0; s->saved_attr = 0; s->saved_color = SCREEN_DEFAULT_COLOR; s->saved_origin = 0;
    s->saved_charset[0] = s->saved_charset[1] = 'B'; s->saved_shift = 0;
    for (int x = 0; x < SCREEN_COLS; x++) s->tabs[x] = x && x % 8 == 0;
    screen_clear(s);
}
void screen_init(struct screen *s, int emulation)
{ memset(s, 0, sizeof(*s)); s->ansi = emulation; screen_reset(s); }
static unsigned limit(const struct screen *s) { return s->history_limit && s->history_limit < SCREEN_SCROLLBACK ? s->history_limit : SCREEN_SCROLLBACK; }
static void keep_history(struct screen *s, const struct screen_cell *row)
{
    unsigned max = limit(s);
    while (s->history_count > max) { s->history_first = (s->history_first + 1) % SCREEN_SCROLLBACK; s->history_count--; }
    unsigned slot;
    if (s->history_count == max) { slot = (s->history_first + max) % SCREEN_SCROLLBACK; s->history_first = (s->history_first + 1) % SCREEN_SCROLLBACK; }
    else { slot = (s->history_first + s->history_count) % SCREEN_SCROLLBACK; s->history_count++; }
    memcpy(s->history[slot], row, sizeof(s->history[0]));
}
/* Scrolls rows top..bottom up (n > 0) or down; lines leaving the full screen's top enter the history. */
static void scroll_region(struct screen *s, int top, int bottom, int n, int history)
{
    if (top > bottom) return;
    int count = bottom - top + 1;
    if (n > count) n = count; if (n < -count) n = -count;
    if (n > 0) {
        if (history && top == 0) for (int i = 0; i < n; i++) keep_history(s, s->cells[i]);
        memmove(s->cells[top], s->cells[top + n], sizeof(s->cells[0]) * (size_t)(count - n));
        for (int y = bottom - n + 1; y <= bottom; y++) erase(s, y, 0, SCREEN_COLS - 1);
    } else if (n < 0) {
        n = -n;
        memmove(s->cells[top + n], s->cells[top], sizeof(s->cells[0]) * (size_t)(count - n));
        for (int y = top; y < top + n; y++) erase(s, y, 0, SCREEN_COLS - 1);
    }
}
static void line_feed(struct screen *s)
{
    if (s->row == s->bottom) scroll_region(s, s->top, s->bottom, 1, 1);
    else if (s->row < SCREEN_ROWS - 1) s->row++;
}
static void reverse_index(struct screen *s)
{
    if (s->row == s->top) scroll_region(s, s->top, s->bottom, -1, 0);
    else if (s->row > 0) s->row--;
}
/* DEC special graphics (VT100 User Guide table 3-9, 0x5f-0x7e): line drawing as
 * ASCII, the degree, plus/minus, pound and centred dot as Latin-1. */
static uint8_t graphic(uint8_t c)
{
    static const uint8_t map[32] = {' ', '*', '#', 'H', 'F', 'C', 'L', 0xb0, 0xb1, 'N', 'V', '+', '+', '+', '+', '+',
                                    '-', '-', '-', '-', '_', '+', '+', '+', '+', '|', '<', '>', 'p', '!', 0xa3, 0xb7};
    return c >= 0x5f && c <= 0x7e ? map[c - 0x5f] : c;
}
static void put(struct screen *s, uint8_t c)
{
    if (s->charset[s->shift] == '0') c = graphic(c);
    if (s->wrap_pending) { s->col = 0; line_feed(s); s->wrap_pending = 0; }
    if (s->insert) memmove(&s->cells[s->row][s->col + 1], &s->cells[s->row][s->col], sizeof(struct screen_cell) * (size_t)(SCREEN_COLS - 1 - s->col));
    s->cells[s->row][s->col] = (struct screen_cell){c, (uint8_t)s->attr, (uint8_t)s->color};
    if (s->col == SCREEN_COLS - 1) s->wrap_pending = s->autowrap; else s->col++;
}
static int param(const struct screen *s, int index, int fallback)
{ return index < s->nparams && s->params[index] > 0 ? s->params[index] : fallback; }
static void reply(struct screen *s, const char *text)
{ size_t n = strlen(text); if (s->reply_length + n <= sizeof(s->reply)) { memcpy(s->reply + s->reply_length, text, n); s->reply_length += (unsigned)n; } }
static void move_to(struct screen *s, int row, int col)
{
    int top = s->origin ? s->top : 0, bottom = s->origin ? s->bottom : SCREEN_ROWS - 1;
    row += top; s->row = row < top ? top : row > bottom ? bottom : row;
    s->col = col < 0 ? 0 : col >= SCREEN_COLS ? SCREEN_COLS - 1 : col; s->wrap_pending = 0;
}
static void save_cursor(struct screen *s)
{
    s->saved_row = s->row; s->saved_col = s->col; s->saved_attr = s->attr; s->saved_color = s->color; s->saved_origin = s->origin;
    s->saved_charset[0] = s->charset[0]; s->saved_charset[1] = s->charset[1]; s->saved_shift = s->shift;
}
static void restore_cursor(struct screen *s)
{
    s->row = s->saved_row; s->col = s->saved_col; s->attr = s->saved_attr; s->color = s->saved_color; s->origin = s->saved_origin;
    s->charset[0] = s->saved_charset[0]; s->charset[1] = s->saved_charset[1]; s->shift = s->saved_shift; s->wrap_pending = 0;
}
static void set_mode(struct screen *s, int on)
{
    for (int i = 0; i < (s->nparams ? s->nparams : 1); i++) {
        int p = s->params[i];
        if (s->private_mode) switch (p) {
            case 1: s->cursor_keys = on; break;
            case 2: if (!on) s->ansi = SCREEN_VT52; break;      /* DECANM reset: VT52 mode */
            case 5: s->reverse_video = on; break;
            case 6: s->origin = on; move_to(s, 0, 0); break;
            case 7: s->autowrap = on; if (!on) s->wrap_pending = 0; break;
            case 25: s->cursor_visible = on; break;
            default: break;                                      /* DECCOLM, DECSCLM, DECARM, DECINLM: no effect on this display */
        } else if (p == 4) s->insert = on; else if (p == 20) s->newline = on;
    }
}
static void sgr(struct screen *s)
{
    if (!s->nparams) { s->attr = 0; s->color = SCREEN_DEFAULT_COLOR; return; }
    for (int i = 0; i < s->nparams; i++) {
        int p = s->params[i] < 0 ? 0 : s->params[i];
        if (p == 0) { s->attr = 0; s->color = SCREEN_DEFAULT_COLOR; }
        else if (p == 1) s->attr |= SCREEN_BOLD; else if (p == 4) s->attr |= SCREEN_UNDERLINE;
        else if (p == 5) s->attr |= SCREEN_BLINK; else if (p == 7) s->attr |= SCREEN_REVERSE;
        else if (p == 22) s->attr &= ~SCREEN_BOLD; else if (p == 24) s->attr &= ~SCREEN_UNDERLINE;
        else if (p == 25) s->attr &= ~SCREEN_BLINK; else if (p == 27) s->attr &= ~SCREEN_REVERSE;
        else if (p >= 30 && p <= 37) s->color = (s->color & 0xf0) | (p - 30);
        else if (p == 39) s->color |= 0x0f;
        else if (p >= 40 && p <= 47) s->color = (s->color & 0x0f) | ((p - 40) << 4);
        else if (p == 49) s->color |= 0xf0;
    }
}
static void csi(struct screen *s, uint8_t final)
{
    if (final != 'm' && final != 'n' && final != 'c' && final != 'h' && final != 'l') s->wrap_pending = 0;
    if (s->private_mode && final != 'h' && final != 'l' && final != 'J' && final != 'K') return;
    int n = param(s, 0, 1);
    switch (final) {
    case 'A': { int stop = s->row >= s->top ? s->top : 0; s->row = s->row - n < stop ? stop : s->row - n; break; }
    case 'B': { int stop = s->row <= s->bottom ? s->bottom : SCREEN_ROWS - 1; s->row = s->row + n > stop ? stop : s->row + n; break; }
    case 'C': s->col = s->col + n >= SCREEN_COLS ? SCREEN_COLS - 1 : s->col + n; break;
    case 'D': s->col = s->col - n < 0 ? 0 : s->col - n; break;
    case 'E': s->col = 0; for (int i = 0; i < n; i++) if (s->row < s->bottom) s->row++; break;
    case 'F': s->col = 0; for (int i = 0; i < n; i++) if (s->row > s->top) s->row--; break;
    case 'G': case '`': s->col = n - 1 >= SCREEN_COLS ? SCREEN_COLS - 1 : n - 1; break;
    case 'd': move_to(s, n - 1, s->col); break;
    case 'H': case 'f': move_to(s, param(s, 0, 1) - 1, param(s, 1, 1) - 1); break;
    case 'J': {
        int mode = s->nparams && s->params[0] > 0 ? s->params[0] : 0;
        if (mode == 2) { for (int y = 0; y < SCREEN_ROWS; y++) erase(s, y, 0, SCREEN_COLS - 1); }
        else if (mode == 1) { for (int y = 0; y < s->row; y++) erase(s, y, 0, SCREEN_COLS - 1); erase(s, s->row, 0, s->col); }
        else { erase(s, s->row, s->col, SCREEN_COLS - 1); for (int y = s->row + 1; y < SCREEN_ROWS; y++) erase(s, y, 0, SCREEN_COLS - 1); }
        break;
    }
    case 'K': {
        int mode = s->nparams && s->params[0] > 0 ? s->params[0] : 0;
        if (mode == 2) erase(s, s->row, 0, SCREEN_COLS - 1); else if (mode == 1) erase(s, s->row, 0, s->col); else erase(s, s->row, s->col, SCREEN_COLS - 1);
        break;
    }
    case 'L': if (s->row >= s->top && s->row <= s->bottom) scroll_region(s, s->row, s->bottom, -n, 0); s->col = 0; break;
    case 'M': if (s->row >= s->top && s->row <= s->bottom) scroll_region(s, s->row, s->bottom, n, 0); s->col = 0; break;
    case '@': {
        if (n > SCREEN_COLS - s->col) n = SCREEN_COLS - s->col;
        memmove(&s->cells[s->row][s->col + n], &s->cells[s->row][s->col], sizeof(struct screen_cell) * (size_t)(SCREEN_COLS - s->col - n));
        erase(s, s->row, s->col, s->col + n - 1); break;
    }
    case 'P': {
        if (n > SCREEN_COLS - s->col) n = SCREEN_COLS - s->col;
        memmove(&s->cells[s->row][s->col], &s->cells[s->row][s->col + n], sizeof(struct screen_cell) * (size_t)(SCREEN_COLS - s->col - n));
        erase(s, s->row, SCREEN_COLS - n, SCREEN_COLS - 1); break;
    }
    case 'X': erase(s, s->row, s->col, s->col + n - 1); break;
    case 'S': scroll_region(s, s->top, s->bottom, n, 1); break;
    case 'T': scroll_region(s, s->top, s->bottom, -n, 0); break;
    case 'r': {
        int top = param(s, 0, 1) - 1, bottom = param(s, 1, SCREEN_ROWS) - 1;
        if (bottom >= SCREEN_ROWS) bottom = SCREEN_ROWS - 1;
        if (top < bottom) { s->top = top; s->bottom = bottom; move_to(s, 0, 0); }     /* DECSTBM homes the cursor */
        break;
    }
    case 's': save_cursor(s); break;
    case 'u': restore_cursor(s); break;
    case 'm': sgr(s); break;
    case 'g': if (!s->nparams || s->params[0] <= 0) s->tabs[s->col] = 0; else if (s->params[0] == 3) memset(s->tabs, 0, sizeof(s->tabs)); break;
    case 'h': set_mode(s, 1); break;
    case 'l': set_mode(s, 0); break;
    case 'n':
        if (s->nparams && s->params[0] == 5) reply(s, "\x1b[0n");
        else if (s->nparams && s->params[0] == 6) {
            char text[24]; int row = s->row - (s->origin ? s->top : 0) + 1, col = s->col + 1, k = 0;
            text[k++] = 0x1b; text[k++] = '[';
            if (row >= 10) text[k++] = (char)('0' + row / 10); text[k++] = (char)('0' + row % 10); text[k++] = ';';
            if (col >= 10) text[k++] = (char)('0' + col / 10); text[k++] = (char)('0' + col % 10); text[k++] = 'R'; text[k] = 0;
            reply(s, text);
        }
        break;
    case 'c': if (!s->nparams || s->params[0] <= 0) reply(s, "\x1b[?1;0c"); break;    /* a VT100 with no options */
    default: break;
    }
}
static void vt52(struct screen *s, uint8_t c)
{
    s->state = S_NORMAL; s->wrap_pending = 0;
    switch (c) {
    case 'A': if (s->row > 0) s->row--; break;
    case 'B': if (s->row < SCREEN_ROWS - 1) s->row++; break;
    case 'C': if (s->col < SCREEN_COLS - 1) s->col++; break;
    case 'D': if (s->col > 0) s->col--; break;
    case 'F': s->charset[0] = '0'; break;
    case 'G': s->charset[0] = 'B'; break;
    case 'H': s->row = s->col = 0; break;
    case 'I': reverse_index(s); break;
    case 'J': erase(s, s->row, s->col, SCREEN_COLS - 1); for (int y = s->row + 1; y < SCREEN_ROWS; y++) erase(s, y, 0, SCREEN_COLS - 1); break;
    case 'K': erase(s, s->row, s->col, SCREEN_COLS - 1); break;
    case 'Y': s->state = S_VT52_Y1; break;
    case 'Z': reply(s, "\x1b/Z"); break;
    case '=': s->keypad = 1; break;
    case '>': s->keypad = 0; break;
    case '<': s->ansi = SCREEN_VT100; break;
    default: break;
    }
}
static void esc(struct screen *s, uint8_t c)
{
    s->state = S_NORMAL;
    switch (c) {
    case '[': s->state = S_CSI; s->nparams = 0; s->private_mode = 0; s->intermediate = 0; memset(s->params, 0, sizeof(s->params)); s->params[0] = -1; break;
    case '#': s->state = S_HASH; break;
    case '(': s->state = S_CHARSET0; break;
    case ')': s->state = S_CHARSET1; break;
    case '7': save_cursor(s); break;
    case '8': restore_cursor(s); break;
    case 'D': s->wrap_pending = 0; line_feed(s); break;
    case 'E': s->wrap_pending = 0; s->col = 0; line_feed(s); break;
    case 'M': s->wrap_pending = 0; reverse_index(s); break;
    case 'H': s->tabs[s->col] = 1; break;
    case 'Z': reply(s, "\x1b[?1;0c"); break;
    case 'c': screen_reset(s); break;
    case '=': s->keypad = 1; break;
    case '>': s->keypad = 0; break;
    default: break;
    }
}
void screen_feed(struct screen *s, const uint8_t *bytes, size_t length)
{
    for (size_t i = 0; i < length; i++) {
        uint8_t c = bytes[i];
        if (s->state != S_NORMAL && (c == 0x18 || c == 0x1a)) { s->state = S_NORMAL; if (c == 0x1a) put(s, '?'); continue; }   /* CAN, SUB abort */
        switch (s->state) {
        case S_ESC: if (c == 0x1b) continue; if (c < 0x20) break; if (s->ansi == SCREEN_VT52) vt52(s, c); else esc(s, c); continue;
        case S_HASH: s->state = S_NORMAL;
            if (c == '8') { for (int y = 0; y < SCREEN_ROWS; y++) for (int x = 0; x < SCREEN_COLS; x++) s->cells[y][x] = (struct screen_cell){'E', 0, SCREEN_DEFAULT_COLOR}; s->row = s->col = 0; }
            continue;
        case S_CHARSET0: case S_CHARSET1: s->charset[s->state == S_CHARSET1] = c == '0' ? '0' : 'B'; s->state = S_NORMAL; continue;
        case S_VT52_Y1: s->params[0] = c - 32; s->state = S_VT52_Y2; continue;
        case S_VT52_Y2: { int r = s->params[0], col = c - 32; if (r >= 0 && r < SCREEN_ROWS) s->row = r; if (col >= 0 && col < SCREEN_COLS) s->col = col; s->state = S_NORMAL; s->wrap_pending = 0; continue; }
        case S_CSI:
            if (c >= '0' && c <= '9') {
                if (!s->nparams) s->nparams = 1;
                int *p = &s->params[s->nparams - 1];
                if (*p < 0) *p = 0;
                if (*p < 10000) *p = *p * 10 + (c - '0');
                continue;
            }
            if (c == ';') { if (!s->nparams) s->nparams = 1; if (s->params[s->nparams - 1] < 0) s->params[s->nparams - 1] = 0; if (s->nparams < 16) { s->nparams++; s->params[s->nparams - 1] = -1; } continue; }
            if (c == '?' || c == '>' || c == '=') { s->private_mode = 1; continue; }
            if (c >= 0x20 && c <= 0x2f) { s->intermediate = c; continue; }
            if (c >= 0x40 && c <= 0x7e) {
                for (int k = 0; k < s->nparams; k++) if (s->params[k] < 0) s->params[k] = 0;
                s->state = S_NORMAL; if (!s->intermediate) csi(s, c); continue;
            }
            if (c >= 0x20) continue;
            break;                                                 /* C0 controls act inside a sequence */
        default: break;
        }
        switch (c) {
        case 0x1b: if (s->ansi != SCREEN_TTY) s->state = S_ESC; break;
        case '\r': s->col = 0; s->wrap_pending = 0; break;
        case '\n': case 0x0b: case '\f':
            if (c == '\f' && (s->ansi == SCREEN_TTY || !s->form_feed_line)) { screen_clear(s); break; }
            line_feed(s); if (s->newline) s->col = 0; s->wrap_pending = 0; break;
        case '\b': if (s->col > 0) s->col--; s->wrap_pending = 0; break;
        case '\t': { int x = s->col + 1; while (x < SCREEN_COLS - 1 && !s->tabs[x]) x++; s->col = x >= SCREEN_COLS ? SCREEN_COLS - 1 : x; s->wrap_pending = 0; break; }
        case 0x07: s->bells++; break;
        case 0x0e: if (s->ansi == SCREEN_VT100) s->shift = 1; break;
        case 0x0f: s->shift = 0; break;
        case 0x05: break;                                          /* ENQ: no answerback message is configured */
        default:
            if (c >= 0x20 && c < 0x7f) put(s, c);
            else if (c >= 0xa0) put(s, c);
            else if (c >= 0x80) put(s, '?');
            break;
        }
    }
}
static void row_text(const struct screen_cell *cells, char *out)
{
    int n = SCREEN_COLS;
    while (n > 0 && cells[n - 1].ch == ' ') n--;
    for (int x = 0; x < n; x++) out[x] = (char)cells[x].ch;
    out[n] = 0;
}
void screen_row_text(const struct screen *s, int row, char *out) { row_text(s->cells[row], out); }
const struct screen_cell *screen_history_row(const struct screen *s, unsigned back)
{
    if (back >= s->history_count) return NULL;
    return s->history[(s->history_first + s->history_count - 1 - back) % SCREEN_SCROLLBACK];
}
int screen_history_text(const struct screen *s, unsigned back, char *out)
{
    const struct screen_cell *row = screen_history_row(s, back);
    if (!row) return 0;
    row_text(row, out); return 1;
}
unsigned screen_line_count(const struct screen *s) { return s->history_count + SCREEN_ROWS; }
const struct screen_cell *screen_line(const struct screen *s, unsigned line)
{
    if (line >= s->history_count + SCREEN_ROWS) return NULL;
    return line >= s->history_count ? s->cells[line - s->history_count] : screen_history_row(s, s->history_count - 1 - line);
}
unsigned screen_view_line(const struct screen *s, int scroll_back, int row)
{
    int line = (int)s->history_count - scroll_back + row;
    return line < 0 ? 0 : (unsigned)line;
}
void screen_select_clear(struct screen_selection *sel) { sel->active = 0; }
void screen_select_begin(struct screen_selection *sel, unsigned line, unsigned col)
{ sel->active = 0; sel->anchor_line = sel->line = line; sel->anchor_col = sel->col = col; }
void screen_select_extend(struct screen_selection *sel, unsigned line, unsigned col)
{ sel->line = line; sel->col = col; sel->active = line != sel->anchor_line || col != sel->anchor_col; }
void screen_select_all(struct screen_selection *sel, const struct screen *s)
{
    sel->anchor_line = 0; sel->anchor_col = 0; sel->line = screen_line_count(s) - 1; sel->col = SCREEN_COLS - 1; sel->active = 1;
}
static void selection_order(const struct screen_selection *sel, unsigned *l0, unsigned *c0, unsigned *l1, unsigned *c1)
{
    int forward = sel->anchor_line < sel->line || (sel->anchor_line == sel->line && sel->anchor_col <= sel->col);
    *l0 = forward ? sel->anchor_line : sel->line; *c0 = forward ? sel->anchor_col : sel->col;
    *l1 = forward ? sel->line : sel->anchor_line; *c1 = forward ? sel->col : sel->anchor_col;
}
int screen_selected(const struct screen_selection *sel, unsigned line, unsigned col)
{
    if (!sel->active) return 0;
    unsigned l0, c0, l1, c1; selection_order(sel, &l0, &c0, &l1, &c1);
    if (line < l0 || line > l1) return 0;
    if (line == l0 && col < c0) return 0;
    return !(line == l1 && col > c1);
}
size_t screen_selection_text(const struct screen *s, const struct screen_selection *sel, char *out, size_t cap)
{
    if (!sel->active) { if (out && cap) out[0] = 0; return 0; }
    unsigned l0, c0, l1, c1; selection_order(sel, &l0, &c0, &l1, &c1);
    unsigned last = screen_line_count(s) - 1; if (l1 > last) { l1 = last; c1 = SCREEN_COLS - 1; }
    size_t n = 0;
    for (unsigned line = l0; line <= l1; line++) {
        const struct screen_cell *cells = screen_line(s, line); if (!cells) break;
        unsigned from = line == l0 ? c0 : 0, to = line == l1 ? c1 : SCREEN_COLS - 1;
        if (to >= SCREEN_COLS) to = SCREEN_COLS - 1;
        int length = (int)to - (int)from + 1;
        while (length > 0 && cells[from + (unsigned)length - 1].ch == ' ') length--;   /* no trailing blanks */
        for (int i = 0; i < length; i++) { if (out && n + 1 < cap) out[n] = (char)(cells[from + (unsigned)i].ch ? cells[from + (unsigned)i].ch : ' '); n++; }
        if (line != l1) { if (out && n + 2 < cap) { out[n] = '\r'; out[n + 1] = '\n'; } n += 2; }
    }
    if (out && cap > n) out[n] = 0;
    return n;
}
size_t screen_key(const struct screen *s, int key, char out[8])
{
    static const char letters[] = "ABCDPQRS";
    if (key < SCREEN_KEY_UP || key > SCREEN_KEY_PF4 || s->ansi == SCREEN_TTY) return 0;
    char letter = letters[key - 1];
    if (s->ansi == SCREEN_VT52) { out[0] = 0x1b; out[1] = letter; return 2; }
    int application = key >= SCREEN_KEY_PF1 || s->cursor_keys;
    out[0] = 0x1b; out[1] = application ? 'O' : '['; out[2] = letter; return 3;
}
void screen_cell_colors(const struct screen_cell *c, uint32_t ink_default, uint32_t paper_default, uint32_t *ink, uint32_t *paper)
{
    static const uint32_t palette[8] = {0x000000, 0xaa0000, 0x00aa00, 0xaa5500, 0x0000aa, 0xaa00aa, 0x00aaaa, 0xaaaaaa};
    static const uint32_t bright[8] = {0x555555, 0xff5555, 0x55ff55, 0xffff55, 0x5555ff, 0xff55ff, 0x55ffff, 0xffffff};
    unsigned fg = c->color & 15, bg = c->color >> 4;
    uint32_t i = fg < 8 ? (c->attr & SCREEN_BOLD ? bright[fg] : palette[fg]) : ink_default, p = bg < 8 ? palette[bg] : paper_default;
    if (c->attr & SCREEN_REVERSE) { uint32_t t = i; i = p; p = t; }
    *ink = i; *paper = p;
}
