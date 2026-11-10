/* Phone Dialer model (Windows 98 Phone Dialer, RK ch. 21 "Using Phone
 * Dialer"): eight speed-dial buttons, the list of recently dialed numbers,
 * the call log, and the conversion of the typed number into a canonical
 * address, so that Dialing Properties (location, outside line, calling
 * card) decides what is actually dialed.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include "dialer_model.h"
#include "../../sdk/win32/tapi32/core.h"

void dialer_defaults(struct dialer_book *b) { tc_fill(b, 0, sizeof(*b)); }
int dialer_valid_number(const char *s)
{
    unsigned digits = 0, n = 0;
    if (!s) return 0;
    for (const char *p = s; *p; p++, n++) {
        char c = *p;
        if (c >= '0' && c <= '9') { digits++; continue; }
        if (c == '+' && p == s) continue;
        if (c == ' ' || c == '-' || c == '(' || c == ')' || c == '.' || c == '*' || c == '#' || c == ',' || c == '/') continue;
        return 0;
    }
    return digits && digits <= 40 && n < DIALER_NUMBER;
}
static int printable(const char *s) { for (; *s; s++) if ((unsigned char)*s < 32) return 0; return 1; }
int dialer_set_speed(struct dialer_book *b, unsigned slot, const char *name, const char *number)
{
    if (slot >= DIALER_SPEED) return TC_EINVAL;
    if (!number || !number[0]) { b->speed[slot].name[0] = b->speed[slot].number[0] = 0; return 0; }
    if (!dialer_valid_number(number) || !name || tc_len(name) >= DIALER_NAME || !printable(name)) return TC_EINVAL;
    tc_copy(b->speed[slot].name, DIALER_NAME, name[0] ? name : number);
    tc_copy(b->speed[slot].number, DIALER_NUMBER, number);
    return 0;
}
void dialer_add_recent(struct dialer_book *b, const char *number)
{
    if (!dialer_valid_number(number)) return;
    unsigned at = b->recents;
    for (unsigned i = 0; i < b->recents; i++) if (tc_equal_nocase(b->recent[i], number)) at = i;
    if (at == b->recents && b->recents < DIALER_RECENT) b->recents++;
    if (at == b->recents) at = b->recents - 1;   /* full: the oldest drops */
    for (unsigned i = at; i > 0; i--) tc_copy(b->recent[i], DIALER_NUMBER, b->recent[i - 1]);
    tc_copy(b->recent[0], DIALER_NUMBER, number);
}
void dialer_log(struct dialer_book *b, const struct dialer_call *c)
{
    if (b->logs == DIALER_LOG) { tc_move(&b->log[0], &b->log[1], (DIALER_LOG - 1) * sizeof(b->log[0])); b->logs--; }
    b->log[b->logs++] = *c;
}
void dialer_log_clear(struct dialer_book *b) { tc_fill(b->log, 0, sizeof(b->log)); b->logs = 0; }
static void two(char *out, unsigned cap, unsigned v) { char d[4] = {(char)('0' + v / 10 % 10), (char)('0' + v % 10), 0}; tc_append(out, cap, d); }
void dialer_log_line(const struct dialer_call *c, char *out, unsigned cap)
{
    char n[12];
    tc_copy(out, cap, c->incoming ? "Incoming" : "Outgoing");  /* l10n-ignore: PE-side model (no intl runtime); keys and log words stay English */
    tc_append(out, cap, "\t");
    tc_append(out, cap, c->name[0] ? c->name : c->number);
    if (c->name[0]) { tc_append(out, cap, " ("); tc_append(out, cap, c->number); tc_append(out, cap, ")"); }
    tc_append(out, cap, "\t");
    two(out, cap, c->month); tc_append(out, cap, "/"); two(out, cap, c->day); tc_append(out, cap, "/");
    tc_utoa(n, sizeof(n), c->year); tc_append(out, cap, n); tc_append(out, cap, " ");
    two(out, cap, c->hour); tc_append(out, cap, ":"); two(out, cap, c->minute);
    tc_append(out, cap, "\t");
    if (!c->completed) tc_append(out, cap, "Not connected");  /* l10n-ignore: PE-side model (no intl runtime); keys and log words stay English */
    else if (!c->seconds) tc_append(out, cap, "Connected");  /* l10n-ignore: PE-side model (no intl runtime); keys and log words stay English */
    else {
        tc_utoa(n, sizeof(n), c->seconds / 60); tc_append(out, cap, n); tc_append(out, cap, " min ");
        tc_utoa(n, sizeof(n), c->seconds % 60); tc_append(out, cap, n); tc_append(out, cap, " sec");
    }
}
const char *dialer_key_letters(char key)
{
    switch (key) {
    case '2': return "ABC"; case '3': return "DEF"; case '4': return "GHI"; case '5': return "JKL";
    case '6': return "MNO"; case '7': return "PQRS"; case '8': return "TUV"; case '9': return "WXYZ";
    default: return "";
    }
}
int dialer_canonical(uint32_t country_code, const char *area, const char *typed, char *out, unsigned cap)
{
    /* a heap-free settings view holding only the current location */
    static struct tc_settings view;
    struct tc_settings *s = &view;
    const struct tc_country *k = tc_country_by_code(country_code);
    tc_defaults(s, k ? k->id : 1);
    tc_copy(s->location[0].area, sizeof(s->location[0].area), area ? area : "");
    if (!dialer_valid_number(typed)) return TC_EADDRESS;
    return tc_canonical(s, typed, out, cap);
}

/* ---- storage ---- */
static void name_of(char *out, unsigned cap, const char *prefix, unsigned i)
{ char n[8]; tc_utoa(n, sizeof(n), i); tc_copy(out, cap, prefix); tc_append(out, cap, n); }
static int field(const char *s, unsigned index, char *out, unsigned cap)
{
    unsigned i = 0;
    for (const char *p = s;; p++) {
        if (*p == '|' || !*p) {
            if (i == index) {
                unsigned n = 0;
                for (const char *q = s; q < p && n + 1 < cap; q++) out[n++] = *q;
                out[n] = 0; return 1;
            }
            if (!*p) return 0;
            i++; s = p + 1;
        }
    }
}
int dialer_load(const struct dialer_store *st, struct dialer_book *b)
{
    char key[32], value[256], a[64], c[64];
    dialer_defaults(b);
    for (unsigned i = 0; i < DIALER_SPEED; i++) {
        name_of(key, sizeof(key), "Name", i + 1);  /* l10n-ignore: PE-side model (no intl runtime); keys and log words stay English */
        if (st->get(st->ctx, key, a, sizeof(a))) a[0] = 0;
        name_of(key, sizeof(key), "Number", i + 1);  /* l10n-ignore: PE-side model (no intl runtime); keys and log words stay English */
        if (st->get(st->ctx, key, c, sizeof(c))) c[0] = 0;
        if (c[0] && dialer_set_speed(b, i, a, c)) b->speed[i].name[0] = b->speed[i].number[0] = 0;
    }
    for (unsigned i = 0; i < DIALER_RECENT; i++) {
        name_of(key, sizeof(key), "Last dialed ", i + 1);  /* l10n-ignore: PE-side model (no intl runtime); keys and log words stay English */
        if (st->get(st->ctx, key, c, sizeof(c)) || !dialer_valid_number(c)) break;
        tc_copy(b->recent[b->recents++], DIALER_NUMBER, c);
    }
    for (unsigned i = 0; i < DIALER_LOG; i++) {
        name_of(key, sizeof(key), "Call ", i + 1);  /* l10n-ignore: PE-side model (no intl runtime); keys and log words stay English */
        if (st->get(st->ctx, key, value, sizeof(value))) break;
        struct dialer_call k; tc_fill(&k, 0, sizeof(k));
        char f[8][64]; int ok = 1;
        for (unsigned j = 0; j < 8 && ok; j++) ok = field(value, j, f[j], sizeof(f[j]));
        uint32_t y = 0, mo = 0, d = 0, h = 0, mi = 0, se = 0, sec = 0;
        if (!ok || !dialer_valid_number(f[1]) || tc_len(f[2]) >= DIALER_NAME) continue;
        char date[16]; tc_copy(date, sizeof(date), f[3]);
        /* YYYYMMDD and HHMMSS */
        if (tc_len(date) != 8 || tc_len(f[4]) != 6) continue;
        char part[8];
        tc_copy(part, 5, date); tc_atou(part, &y); tc_copy(part, 3, date + 4); tc_atou(part, &mo); tc_copy(part, 3, date + 6); tc_atou(part, &d);
        tc_copy(part, 3, f[4]); tc_atou(part, &h); tc_copy(part, 3, f[4] + 2); tc_atou(part, &mi); tc_copy(part, 3, f[4] + 4); tc_atou(part, &se);
        if (tc_atou(f[5], &sec)) continue;
        k.incoming = f[0][0] == 'I'; tc_copy(k.number, DIALER_NUMBER, f[1]); tc_copy(k.name, DIALER_NAME, f[2]);
        k.year = (uint16_t)y; k.month = (uint16_t)mo; k.day = (uint16_t)d; k.hour = (uint16_t)h; k.minute = (uint16_t)mi; k.second = (uint16_t)se;
        k.seconds = sec; k.completed = f[6][0] == '1';
        b->log[b->logs++] = k;
    }
    if (!st->get(st->ctx, "Line", value, sizeof(value))) tc_atou(value, &b->line);  /* l10n-ignore: PE-side model (no intl runtime); keys and log words stay English */
    return 0;
}
static void digits(char *out, unsigned cap, uint32_t v, unsigned width)
{
    char t[12]; tc_utoa(t, sizeof(t), v);
    for (unsigned n = tc_len(t); n < width; n++) tc_append(out, cap, "0");
    tc_append(out, cap, t);
}
int dialer_save(const struct dialer_store *st, const struct dialer_book *b)
{
    char key[32], value[256];
    int e = 0;
    for (unsigned i = 0; i < DIALER_SPEED && !e; i++) {
        name_of(key, sizeof(key), "Name", i + 1); e = st->set(st->ctx, key, b->speed[i].name);  /* l10n-ignore: PE-side model (no intl runtime); keys and log words stay English */
        name_of(key, sizeof(key), "Number", i + 1); if (!e) e = st->set(st->ctx, key, b->speed[i].number);  /* l10n-ignore: PE-side model (no intl runtime); keys and log words stay English */
    }
    for (unsigned i = 0; i < DIALER_RECENT && !e; i++) {
        name_of(key, sizeof(key), "Last dialed ", i + 1);  /* l10n-ignore: PE-side model (no intl runtime); keys and log words stay English */
        if (i < b->recents) e = st->set(st->ctx, key, b->recent[i]); else st->remove(st->ctx, key);
    }
    for (unsigned i = 0; i < DIALER_LOG && !e; i++) {
        name_of(key, sizeof(key), "Call ", i + 1);  /* l10n-ignore: PE-side model (no intl runtime); keys and log words stay English */
        if (i >= b->logs) { st->remove(st->ctx, key); continue; }
        const struct dialer_call *c = &b->log[i];
        tc_copy(value, sizeof(value), c->incoming ? "I|" : "O|");
        tc_append(value, sizeof(value), c->number); tc_append(value, sizeof(value), "|");
        for (const char *p = c->name; *p; p++) { char ch[2] = {*p == '|' ? '/' : *p, 0}; tc_append(value, sizeof(value), ch); }
        tc_append(value, sizeof(value), "|");
        digits(value, sizeof(value), c->year, 4); digits(value, sizeof(value), c->month, 2); digits(value, sizeof(value), c->day, 2);
        tc_append(value, sizeof(value), "|");
        digits(value, sizeof(value), c->hour, 2); digits(value, sizeof(value), c->minute, 2); digits(value, sizeof(value), c->second, 2);
        tc_append(value, sizeof(value), "|"); digits(value, sizeof(value), c->seconds, 1);
        tc_append(value, sizeof(value), c->completed ? "|1|" : "|0|");
        e = st->set(st->ctx, key, value);
    }
    if (!e) { tc_utoa(value, sizeof(value), b->line); e = st->set(st->ctx, "Line", value); }  /* l10n-ignore: PE-side model (no intl runtime); keys and log words stay English */
    return e;
}
