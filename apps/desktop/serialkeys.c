/* SPDX-License-Identifier: MIT
 * fx-bc-acc1 AC-6: the SerialKeys GIDEI receiver (serialkeys.h; docs/design/accessibility.md, "SerialKeys").
 *
 * Grammar (GIDEI Draft 2.0, Trace R&D Center 1994; Microsoft KB 260739):
 *   character mode   a printable byte types its key on the 101-key keyboard;
 *   <esc>            starts a sequence; a new <esc> restarts it;
 *   <esc>name.       the implied form: types the named key;
 *   <esc>,cmd,a,b.   the command form; the text is folded to lower case and spaces are ignored;
 *   NUL              status check (the interface answers XON); three NULs reset to 300 baud.
 * Keyboard commands: combine, hold, lock, rel. Mouse: click, dblclick, moulock, mourel, move, goto, anchor
 * (mouanchor), mougo, moustop, moureset. Interface: baudrate. */
#include "serialkeys.h"
#include <string.h>

#define SHIFT_CODE 0x2a

static const struct { const char *name; int code; } names[] = {
    {"esc", 0x01}, {"escape", 0x01}, {"minus", 0x0c}, {"hyphen", 0x0c}, {"equal", 0x0d}, {"backspace", 0x0e},
    {"bspace", 0x0e}, {"tab", 0x0f}, {"lbracket", 0x1a}, {"lbrace", 0x1a}, {"rbracket", 0x1b}, {"rbrace", 0x1b},
    {"enter", 0x1c}, {"return", 0x1c}, {"ret", 0x1c}, {"ctrl", 0x1d}, {"control", 0x1d}, {"lctrl", 0x1d},
    {"lcontrol", 0x1d}, {"semicolon", 0x27}, {"apostrophe", 0x28}, {"grave", 0x29}, {"tilde", 0x29},
    {"shift", 0x2a}, {"lshift", 0x2a}, {"shiftleft", 0x2a}, {"backslash", 0x2b}, {"bslash", 0x2b},
    {"comma", 0x33}, {"period", 0x34}, {"slash", 0x35}, {"rshift", 0x36}, {"shiftright", 0x36},
    {"kpstar", 0x37}, {"kp*", 0x37}, {"kptimes", 0x37}, {"alt", 0x38}, {"lalt", 0x38}, {"space", 0x39},
    {"capslock", 0x3a}, {"capslk", 0x3a}, {"numlock", 0x45}, {"numlk", 0x45}, {"scrolllock", 0x46}, {"scroll", 0x46},
    {"kp7", 0x47}, {"kphome", 0x47}, {"kp8", 0x48}, {"kpup", 0x48}, {"kp9", 0x49}, {"kppgup", 0x49},
    {"kpminus", 0x4a}, {"kp-", 0x4a}, {"kp4", 0x4b}, {"kpleft", 0x4b}, {"kp5", 0x4c}, {"kp6", 0x4d},
    {"kpright", 0x4d}, {"kpplus", 0x4e}, {"kp+", 0x4e}, {"kp1", 0x4f}, {"kpend", 0x4f}, {"kp2", 0x50},
    {"kpdn", 0x50}, {"kpdown", 0x50}, {"kp3", 0x51}, {"kppgdn", 0x51}, {"kp0", 0x52}, {"kpins", 0x52},
    {"kpinsert", 0x52}, {"kpdp", 0x53}, {"kpperiod", 0x53}, {"kpdel", 0x53}, {"sysreq", 0x54},
    {"f11", 0x57}, {"f12", 0x58}, {"kpenter", 0x11c}, {"rctrl", 0x11d}, {"rcontrol", 0x11d},
    {"kpslash", 0x135}, {"kp/", 0x135}, {"kpdivide", 0x135}, {"printscreen", 0x137}, {"prtscr", 0x137},
    {"print", 0x137}, {"ralt", 0x138}, {"altgr", 0x138}, {"break", 0x146}, {"home", 0x147}, {"up", 0x148},
    {"pageup", 0x149}, {"pgup", 0x149}, {"left", 0x14b}, {"right", 0x14d}, {"end", 0x14f}, {"down", 0x150},
    {"dn", 0x150}, {"pagedown", 0x151}, {"pgdn", 0x151}, {"insert", 0x152}, {"ins", 0x152}, {"delete", 0x153},
    {"del", 0x153},
    /* CiukiOS: the Windows and application keys of the 104-key keyboard (GIDEI predates them; "menu" is its name). */
    {"lwin", 0x15b}, {"rwin", 0x15c}, {"win", 0x15b}, {"menu", 0x15d}, {"apps", 0x15d},
    {"pause", 0x200},
};
/* US 101-key rows: unshifted and shifted characters of scan codes 0x02..0x35. */
static const char row_plain[] = "\0\0" "1234567890-=\0\0" "qwertyuiop[]\0\0" "asdfghjkl;'`\0\\" "zxcvbnm,./";   /* l10n-ignore: key rows */
static const char row_shift[] = "\0\0" "!@#$%^&*()_+\0\0" "QWERTYUIOP{}\0\0" "ASDFGHJKL:\"~\0|" "ZXCVBNM<>?";   /* l10n-ignore: key rows */

int sk_key_code(const char *name)
{
    if (!name || !*name) return -1;
    for (unsigned i = 0; i < sizeof(names) / sizeof(names[0]); i++) if (!strcmp(names[i].name, name)) return names[i].code;
    if (name[0] == 'f' && name[1] >= '1' && name[1] <= '9') {          /* f1..f10 */
        int n = name[1] - '0';
        if (!name[2] && n >= 1) return 0x3a + n;
        if (name[1] == '1' && name[2] == '0' && !name[3]) return 0x44;
        return -1;
    }
    if (!name[1]) {                                                       /* a single letter, digit or symbol */
        int shift; int code = sk_char_code((uint8_t)name[0], &shift);
        return code >= 0 && !shift ? code : -1;
    }
    return -1;
}
int sk_char_code(uint8_t c, int *shift)
{
    *shift = 0;
    if (c == ' ') return 0x39;
    if (c == '\t') return 0x0f;
    if (c == '\b') return 0x0e;
    if (c == '\r' || c == '\n') return 0x1c;
    if (c < 33 || c > 126) return -1;
    for (unsigned i = 0; i < sizeof(row_plain) - 1; i++) {
        if (row_plain[i] && row_plain[i] == (char)c) return (int)i;
        if (row_shift[i] && row_shift[i] == (char)c) { *shift = 1; return (int)i; }
    }
    return -1;
}

static void emit(struct sk_out *o, int type, int code, int value, int x, int y)
{
    if (o->count < SK_OUT_EVENTS) o->ev[o->count++] = (struct sk_event){type, code, value, x, y};
}
static int contains(const int *list, unsigned n, int code)
{
    for (unsigned i = 0; i < n; i++) if (list[i] == code) return 1;
    return 0;
}
static int pressed(const struct serialkeys *s, int code)
{ return contains(s->held, s->held_count, code) || contains(s->locked, s->locked_count, code); }
/* hold: the held keys go up after the next key typed. */
static void release_held(struct serialkeys *s, struct sk_out *o)
{
    while (s->held_count) {
        int code = s->held[--s->held_count];
        if (!contains(s->locked, s->locked_count, code)) emit(o, SK_EV_KEY, code, 0, 0, 0);
    }
}
static void type_key(struct serialkeys *s, int code, int shift, struct sk_out *o)
{
    int add_shift = shift && !pressed(s, 0x2a) && !pressed(s, 0x36);
    if (add_shift) emit(o, SK_EV_KEY, SHIFT_CODE, 1, 0, 0);
    emit(o, SK_EV_KEY, code, 1, 0, 0);
    emit(o, SK_EV_KEY, code, 0, 0, 0);
    if (add_shift) emit(o, SK_EV_KEY, SHIFT_CODE, 0, 0, 0);
    release_held(s, o);
}

void sk_init(struct serialkeys *s) { memset(s, 0, sizeof(*s)); }

void sk_release_all(struct serialkeys *s, struct sk_out *o)
{
    release_held(s, o);
    while (s->locked_count) emit(o, SK_EV_KEY, s->locked[--s->locked_count], 0, 0, 0);
    for (int b = 1; b <= 5; b++) if (s->buttons_locked & (1u << b)) emit(o, SK_EV_BUTTON, b, 0, 0, 0);
    s->buttons_locked = 0;
    s->go_speed = 0;
    s->escape = 0; s->len = 0;
}

/* ---- sequences ---- */
#define FIELDS 8
static int number(const char *t, int *out)
{
    int sign = 1; long n = 0;
    if (*t == '+') t++;
    else if (*t == '-') { sign = -1; t++; }
    if (!*t) return 0;
    for (; *t; t++) { if (*t < '0' || *t > '9') return 0; n = n * 10 + (*t - '0'); if (n > 32767) return 0; }
    *out = (int)(sign * n); return 1;
}
static int button(const char *t)
{
    if (!strcmp(t, "left")) return 1;
    if (!strcmp(t, "right")) return 2;
    if (!strncmp(t, "but", 3) && t[3] >= '1' && t[3] <= '5' && !t[4]) return t[3] - '0';
    return -1;
}
static int anchor_slot(const char *t) { return t[0] >= 'a' && t[0] <= 'z' && !t[1] ? t[0] - 'a' : -1; }
/* Validates up to five key names; 0 when one is unknown. */
static int key_list(char **f, unsigned n, int *codes)
{
    if (!n || n > SK_KEYS_MAX) return 0;
    for (unsigned i = 0; i < n; i++) if ((codes[i] = sk_key_code(f[i])) < 0) return 0;
    return 1;
}
static int execute(struct serialkeys *s, char *text, int px, int py, uint64_t now, struct sk_out *o)
{
    char *f[FIELDS]; unsigned n = 0;
    if (text[0] != ',') {                         /* implied press: <esc>name. */
        int code = sk_key_code(text);
        if (code < 0) return 0;
        type_key(s, code, 0, o); return 1;
    }
    for (char *p = text + 1;;) {
        if (n == FIELDS) return 0;
        f[n++] = p;
        char *comma = strchr(p, ',');
        if (!comma) break;
        *comma = 0; p = comma + 1;
    }
    const char *cmd = f[0]; char **arg = f + 1; unsigned args = n - 1;
    for (unsigned i = 0; i < args; i++) if (!*arg[i]) return 0;
    int codes[SK_KEYS_MAX];
    if (!strcmp(cmd, "combine")) {
        if (!key_list(arg, args, codes)) return 0;
        for (unsigned i = 0; i < args; i++) if (!pressed(s, codes[i])) emit(o, SK_EV_KEY, codes[i], 1, 0, 0);
        for (unsigned i = args; i-- > 0;) if (!pressed(s, codes[i])) emit(o, SK_EV_KEY, codes[i], 0, 0, 0);
        release_held(s, o);
        return 1;
    }
    if (!strcmp(cmd, "hold") || !strcmp(cmd, "lock")) {
        if (!key_list(arg, args, codes)) return 0;
        int lock = cmd[0] == 'l';
        for (unsigned i = 0; i < args; i++) {
            if (!pressed(s, codes[i])) emit(o, SK_EV_KEY, codes[i], 1, 0, 0);
            if (lock && !contains(s->locked, s->locked_count, codes[i]) && s->locked_count < SK_KEYS_MAX * 2) s->locked[s->locked_count++] = codes[i];
            if (!lock && !contains(s->held, s->held_count, codes[i]) && s->held_count < SK_KEYS_MAX) s->held[s->held_count++] = codes[i];
        }
        return 1;
    }
    if (!strcmp(cmd, "rel")) {
        if (!args) { release_held(s, o); while (s->locked_count) emit(o, SK_EV_KEY, s->locked[--s->locked_count], 0, 0, 0); return 1; }
        if (!key_list(arg, args, codes)) return 0;
        for (unsigned i = 0; i < args; i++) {
            int was = 0;
            for (unsigned k = 0; k < s->locked_count; k++) if (s->locked[k] == codes[i]) { s->locked[k] = s->locked[--s->locked_count]; was = 1; break; }
            for (unsigned k = 0; k < s->held_count; k++) if (s->held[k] == codes[i]) { s->held[k] = s->held[--s->held_count]; was = 1; break; }
            if (was) emit(o, SK_EV_KEY, codes[i], 0, 0, 0);
        }
        return 1;
    }
    if (!strcmp(cmd, "click") || !strcmp(cmd, "dblclick")) {
        if (args > 1) return 0;
        int b = args ? button(arg[0]) : 1;
        if (b < 0) return 0;
        for (int k = cmd[0] == 'd' ? 2 : 1; k > 0; k--) { emit(o, SK_EV_BUTTON, b, 1, 0, 0); emit(o, SK_EV_BUTTON, b, 0, 0, 0); }
        s->buttons_locked &= ~(1u << b);
        return 1;
    }
    if (!strcmp(cmd, "moulock") || !strcmp(cmd, "mourel")) {
        int lock = cmd[3] == 'l', list[5]; unsigned count = 0;
        if (args > 5) return 0;
        for (unsigned i = 0; i < args; i++) if ((list[count++] = button(arg[i])) < 0) return 0;
        if (!args) {
            if (lock) list[count++] = 1;
            else for (int b = 1; b <= 5; b++) if (s->buttons_locked & (1u << b)) list[count++] = b;
        }
        for (unsigned i = 0; i < count; i++) {
            unsigned bit = 1u << list[i];
            if (lock && !(s->buttons_locked & bit)) { s->buttons_locked |= bit; emit(o, SK_EV_BUTTON, list[i], 1, 0, 0); }
            if (!lock && (s->buttons_locked & bit)) { s->buttons_locked &= ~bit; emit(o, SK_EV_BUTTON, list[i], 0, 0, 0); }
        }
        return 1;
    }
    if (!strcmp(cmd, "move")) {
        int dx, dy;
        if (args != 2 || !number(arg[0], &dx) || !number(arg[1], &dy)) return 0;
        emit(o, SK_EV_MOVE, 0, 0, dx, dy); return 1;
    }
    if (!strcmp(cmd, "goto")) {
        int x, y, slot;
        if (args == 2 && number(arg[0], &x) && number(arg[1], &y) && x >= 0 && y >= 0) { emit(o, SK_EV_GOTO, 0, 0, x, y); return 1; }
        if (args == 1 && (slot = anchor_slot(arg[0])) >= 0 && (s->anchor_set & (1u << slot))) {
            emit(o, SK_EV_GOTO, 0, 0, s->anchor_x[slot], s->anchor_y[slot]); return 1;
        }
        return 0;
    }
    if (!strcmp(cmd, "anchor") || !strcmp(cmd, "mouanchor")) {
        int slot = SK_ANCHORS - 1;
        if (args > 1 || (args && (slot = anchor_slot(arg[0])) < 0)) return 0;
        if (!args && (s->anchor_set & (1u << slot))) {    /* KB 260739: the second mouanchor returns to the anchor */
            emit(o, SK_EV_GOTO, 0, 0, s->anchor_x[slot], s->anchor_y[slot]);
            s->anchor_set &= ~(1u << slot); return 1;
        }
        s->anchor_x[slot] = px; s->anchor_y[slot] = py; s->anchor_set |= 1u << slot;
        return 1;
    }
    if (!strcmp(cmd, "mougo")) {
        static const struct { const char *name; int dx, dy; } dirs[] = {
            {"up", 0, -1}, {"down", 0, 1}, {"dn", 0, 1}, {"left", -1, 0}, {"right", 1, 0}, {"upleft", -1, -1},
            {"leftup", -1, -1}, {"upright", 1, -1}, {"rightup", 1, -1}, {"downleft", -1, 1}, {"leftdown", -1, 1},
            {"downright", 1, 1}, {"rightdown", 1, 1}};
        int speed = 5;
        if (args < 1 || args > 2 || (args == 2 && (!number(arg[1], &speed) || speed < 1 || speed > 10))) return 0;
        for (unsigned i = 0; i < sizeof(dirs) / sizeof(dirs[0]); i++) if (!strcmp(dirs[i].name, arg[0])) {
            s->go_dx = dirs[i].dx; s->go_dy = dirs[i].dy; s->go_speed = (unsigned)speed;
            s->go_last_ns = now; s->go_rem_x = s->go_rem_y = 0;
            return 1;
        }
        return 0;
    }
    if (!strcmp(cmd, "moustop")) { if (args) return 0; s->go_speed = 0; return 1; }
    if (!strcmp(cmd, "moureset")) { if (args) return 0; s->go_speed = 0; emit(o, SK_EV_GOTO, 0, 0, 0, 0); return 1; }
    if (!strcmp(cmd, "baudrate")) {
        int rate;
        if (args != 1 || !number(arg[0], &rate) || rate <= 0 || !sk_baud_valid((uint32_t)rate)) return 0;
        emit(o, SK_EV_BAUD, rate, 0, 0, 0); return 1;
    }
    return 0;
}

void sk_byte(struct serialkeys *s, uint8_t byte, int px, int py, uint64_t now_ns, struct sk_out *o)
{
    if (!byte) {
        s->escape = 0; s->len = 0;
        if (++s->nuls >= 3) {
            sk_release_all(s, o); s->nuls = 0; s->last_cr = 0;
            emit(o, SK_EV_RESET, 0, 0, 0, 0); emit(o, SK_EV_BAUD, SK_BAUD_DEFAULT, 0, 0, 0);
        } else emit(o, SK_EV_STATUS, 0, 0, 0, 0);
        return;
    }
    s->nuls = 0;
    if (byte == 27) { s->escape = 1; s->len = 0; return; }   /* a new escape discards a partial sequence */
    if (s->escape) {
        if (byte == '.') {
            s->seq[s->len] = 0; s->escape = 0;
            if (!s->len || !execute(s, s->seq, px, py, now_ns, o)) emit(o, SK_EV_ERROR, 0, 0, 0, 0);
            s->len = 0; return;
        }
        if (byte == ' ') return;
        if (byte < 32 || byte > 126 || s->len + 1 >= SK_SEQUENCE_MAX) {
            s->escape = 0; s->len = 0; emit(o, SK_EV_ERROR, 0, 0, 0, 0); return;
        }
        s->seq[s->len++] = (char)(byte >= 'A' && byte <= 'Z' ? byte + 32 : byte);
        return;
    }
    int cr = byte == '\r';
    if (byte == '\n' && s->last_cr) { s->last_cr = 0; return; }   /* CR LF is one Enter */
    s->last_cr = cr;
    int shift, code = sk_char_code(byte, &shift);
    if (code >= 0) type_key(s, code, shift, o);
}

/* mougo: speed 1..10 is 20 pixels per second per step (a CiukiOS choice: GIDEI gives the range, not the unit). */
void sk_tick(struct serialkeys *s, uint64_t now_ns, struct sk_out *o)
{
    if (!s->go_speed || now_ns <= s->go_last_ns) return;
    uint64_t dt = now_ns - s->go_last_ns;
    if (dt > 1000000000ull) dt = 1000000000ull;
    int64_t px = (int64_t)(dt / 1000000ull) * (int64_t)s->go_speed * 20;   /* pixel-milliseconds */
    s->go_rem_x += (int)(px * s->go_dx); s->go_rem_y += (int)(px * s->go_dy);
    int dx = s->go_rem_x / 1000, dy = s->go_rem_y / 1000;
    s->go_rem_x -= dx * 1000; s->go_rem_y -= dy * 1000;
    s->go_last_ns = now_ns - dt % 1000000ull;
    if (dx || dy) emit(o, SK_EV_MOVE, 0, 0, dx, dy);
}
uint64_t sk_wake_ns(const struct serialkeys *s, uint64_t now_ns)
{ return s->go_speed ? now_ns + 20000000ull : 0; }
