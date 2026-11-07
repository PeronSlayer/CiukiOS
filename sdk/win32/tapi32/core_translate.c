/* Telephony core: canonical address parsing and dialing-rule translation
 * (lineTranslateAddress), and the Phone Dialer's typed-number conversion.
 *
 * Canonical format (Microsoft TAPI "Canonical Address"):
 *   +CountryCode Space [(AreaCode) Space] SubscriberNumber [|Subaddress] [^Name] [CRLF ...]
 * Only the first address is translated. A non-canonical address is a
 * dialable string and is returned unchanged. Rules: E country code, F area
 * code, G subscriber number, H calling card number; other characters are
 * dialed literally.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include "core.h"

static int is_digit(char c) { return c >= '0' && c <= '9'; }
static int formatting(char c) { return c == ' ' || c == '-' || c == '.' || c == '(' || c == ')' || c == '/' || c == '\t'; }
static int dial_char(char c)
{
    if (is_digit(c)) return 1;
    switch (c) {
    case '*': case '#': case ',': case '!': case '@': case '$': case '?':
    case 'A': case 'B': case 'C': case 'D': case 'a': case 'b': case 'c': case 'd':
    case 'W': case 'w': case 'P': case 'p': case 'T': case 't': return 1;
    default: return 0;
    }
}
static void push(char *out, unsigned cap, unsigned *n, char c, int *overflow)
{
    if (*n + 1 < cap) out[(*n)++] = c; else *overflow = 1;
    out[*n < cap ? *n : cap - 1] = 0;
}
static void push_s(char *out, unsigned cap, unsigned *n, const char *s, int *overflow)
{ while (s && *s) push(out, cap, n, *s++, overflow); }

struct canonical { char country[8], area[TC_SHORT], subscriber[TC_ADDRESS], tail[TC_ADDRESS]; uint32_t code; };
/* tail is the "|subaddress^name" part of the first address, kept verbatim. */
static int parse_canonical(const char *in, struct canonical *c)
{
    tc_fill(c, 0, sizeof(*c));
    if (!in || in[0] != '+') return 0;
    const char *p = in + 1;
    unsigned n = 0;
    while (*p == ' ') p++;
    while (is_digit(*p) && n + 1 < sizeof(c->country)) c->country[n++] = *p++;
    c->country[n] = 0;
    if (!n) return TC_EADDRESS;
    if (*p && *p != ' ' && *p != '(' && !is_digit(*p)) return TC_EADDRESS;
    if (is_digit(*p) || (*p == 0 && n > 3)) {
        /* No separator: E.164 country codes are a prefix code. */
        unsigned keep = 0;
        for (unsigned k = 1; k <= 3 && k <= n && !keep; k++) {
            char d[4]; tc_copy(d, k + 1, c->country); uint32_t v;
            if (!tc_atou(d, &v) && tc_country_by_code(v)) keep = k;
        }
        if (!keep) return TC_EADDRESS;
        p -= n - keep; c->country[keep] = 0;
    }
    if (tc_atou(c->country, &c->code)) return TC_EADDRESS;
    while (*p == ' ') p++;
    if (*p == '(') {
        p++; n = 0;
        while (*p == ' ') p++;
        while (is_digit(*p) && n + 1 < sizeof(c->area)) c->area[n++] = *p++;
        c->area[n] = 0;
        while (*p == ' ') p++;
        if (*p != ')') return TC_EADDRESS;
        p++;
    }
    n = 0;
    for (; *p && *p != '|' && *p != '^' && *p != '\r' && *p != '\n'; p++) {
        if (formatting(*p)) continue;
        if (!dial_char(*p) || n + 1 >= sizeof(c->subscriber)) return TC_EADDRESS;
        c->subscriber[n++] = *p;
    }
    c->subscriber[n] = 0;
    if (!n) return TC_EADDRESS;
    n = 0;
    for (; *p && *p != '\r' && *p != '\n' && n + 1 < sizeof(c->tail); p++) c->tail[n++] = *p;
    c->tail[n] = 0;
    return 1;
}
static int in_list(const char *list, const char *value, unsigned length)
{
    /* comma separated digit strings; an entry matches the value's prefix */
    while (*list) {
        const char *e = list; while (*e && *e != ',') e++;
        unsigned n = (unsigned)(e - list);
        if (n && n <= length) {
            unsigned i = 0; while (i < n && list[i] == value[i]) i++;
            if (i == n) return 1;
        }
        list = *e ? e + 1 : e;
    }
    return 0;
}
enum { LOCAL, LONG_DISTANCE, INTERNATIONAL };
int tc_translate(const struct tc_settings *s, const char *address, uint32_t card_override, uint32_t options, struct tc_translation *t)
{
    tc_fill(t, 0, sizeof(*t));
    if (!address) return TC_EADDRESS;
    const struct tc_location *loc = tc_current(s);
    if (!loc) return TC_ELOCATION;
    const struct tc_country *lc = tc_country_by_id(loc->country_id);
    if (!lc) return TC_ECOUNTRY;
    t->current_country = lc->code;
    struct canonical c;
    int canonical = parse_canonical(address, &c);
    if (canonical < 0) return canonical;
    int overflow = 0;
    if (!canonical) {
        unsigned n = 0, d = 0;
        for (const char *p = address; *p && *p != '\r' && *p != '\n'; p++) {
            if ((unsigned char)*p < 32) return TC_EADDRESS;
            push(t->dialable, sizeof(t->dialable), &n, *p, &overflow);
            push(t->displayable, sizeof(t->displayable), &d, *p, &overflow);
        }
        t->dest_country = 0;
        return overflow ? TC_ERANGE : 0;
    }
    t->results = TC_RES_CANONICAL;
    t->dest_country = c.code;
    const struct tc_country *dc = tc_country_by_code(c.code);
    (void)dc;
    int kind; const char *rule;
    unsigned sublen = tc_len(c.subscriber);
    int no_prefix_area = 0;
    if (c.code != lc->code) kind = INTERNATIONAL;
    else if (options & TC_OPT_FORCELD) kind = LONG_DISTANCE;
    else if (options & TC_OPT_FORCELOCAL) kind = LOCAL;
    else if (!c.area[0] || tc_equal_nocase(c.area, loc->area)) {
        kind = LOCAL;
        if (loc->toll_prefixes[0]) {
            if (in_list(loc->toll_prefixes, c.subscriber, sublen)) { kind = LONG_DISTANCE; t->results |= TC_RES_INTOLLLIST; }
            else t->results |= TC_RES_NOTINTOLLLIST;
        }
        if (!c.area[0] && loc->area[0] && kind == LOCAL && c.code == lc->code) {
            /* "+CC number" without an area code in an area-code plan:
             * a national number; the trunk prefix makes it dialable. */
            kind = LONG_DISTANCE;
        }
    } else if (loc->no_ld_areas[0] && in_list(loc->no_ld_areas, c.area, tc_len(c.area))) {
        kind = LOCAL; no_prefix_area = 1;
    } else kind = LONG_DISTANCE;
    rule = kind == INTERNATIONAL ? lc->intl : kind == LONG_DISTANCE ? lc->ld : lc->same;
    if (kind == LOCAL && (no_prefix_area || (loc->flags & TC_LOC_ALWAYS_AREA))) rule = "FG";
    t->results |= kind == INTERNATIONAL ? TC_RES_INTERNATIONAL : kind == LONG_DISTANCE ? TC_RES_LONGDISTANCE : TC_RES_LOCAL;
    const struct tc_card *card = 0;
    if (options & TC_OPT_CARDOVERRIDE) {
        if (card_override) {
            card = tc_card_by_id((struct tc_settings *)s, card_override);
            if (!card) return TC_ECARD;
        }
    } else if ((loc->flags & TC_LOC_USE_CARD) && loc->card_id) card = tc_card_by_id((struct tc_settings *)s, loc->card_id);
    if (card) {
        const char *r = kind == INTERNATIONAL ? card->intl : kind == LONG_DISTANCE ? card->ld : card->local;
        if (r[0]) rule = r;
    }
    unsigned n = 0, d = 0;
    char lead = (loc->flags & TC_LOC_PULSE) ? 'P' : 'T';
    push(t->dialable, sizeof(t->dialable), &n, lead, &overflow);
    if ((loc->flags & TC_LOC_CANCEL_WAITING) || (options & TC_OPT_CANCELCALLWAITING)) {
        push_s(t->dialable, sizeof(t->dialable), &n, loc->cancel_waiting, &overflow);
        push_s(t->displayable, sizeof(t->displayable), &d, loc->cancel_waiting, &overflow);
    }
    const char *access = kind == LOCAL ? loc->local_access : loc->ld_access;
    push_s(t->dialable, sizeof(t->dialable), &n, access, &overflow);
    push_s(t->displayable, sizeof(t->displayable), &d, access, &overflow);
    for (const char *r = rule; *r; r++) {
        char x = *r;
        if (x == ' ') continue;
        if (x >= 'a' && x <= 'z' && x != 'a' && x != 'b' && x != 'c' && x != 'd') x = (char)(x - 32);
        switch (x) {
        case 'E': push_s(t->dialable, sizeof(t->dialable), &n, c.country, &overflow); push_s(t->displayable, sizeof(t->displayable), &d, c.country, &overflow); break;
        case 'F': push_s(t->dialable, sizeof(t->dialable), &n, c.area, &overflow); push_s(t->displayable, sizeof(t->displayable), &d, c.area, &overflow); break;
        case 'G': push_s(t->dialable, sizeof(t->dialable), &n, c.subscriber, &overflow); push_s(t->displayable, sizeof(t->displayable), &d, c.subscriber, &overflow); break;
        case 'H':
            if (!card) return TC_ECARD;
            push_s(t->dialable, sizeof(t->dialable), &n, card->number, &overflow);
            /* the card number is never displayed */
            push(t->displayable, sizeof(t->displayable), &d, '[', &overflow);
            push_s(t->displayable, sizeof(t->displayable), &d, card->name, &overflow);
            push(t->displayable, sizeof(t->displayable), &d, ']', &overflow);
            break;
        default:
            if (!dial_char(x)) return TC_EINVAL;
            if (x == '$') t->results |= TC_RES_DIALBILLING;
            if (x == '@') t->results |= TC_RES_DIALQUIET;
            if (x == 'W') t->results |= TC_RES_DIALDIALTONE;
            if (x == '?') t->results |= TC_RES_DIALPROMPT;
            push(t->dialable, sizeof(t->dialable), &n, x, &overflow);
            push(t->displayable, sizeof(t->displayable), &d, x, &overflow);
        }
    }
    for (const char *p = c.subscriber; *p; p++) {
        if (*p == '$') t->results |= TC_RES_DIALBILLING;
        if (*p == '@') t->results |= TC_RES_DIALQUIET;
        if (*p == 'W' || *p == 'w') t->results |= TC_RES_DIALDIALTONE;
        if (*p == '?') t->results |= TC_RES_DIALPROMPT;
    }
    push_s(t->dialable, sizeof(t->dialable), &n, c.tail, &overflow);
    return overflow ? TC_ERANGE : 0;
}

int tc_dial_digits(const char *address, char *out, unsigned cap)
{
    unsigned n = 0; int overflow = 0;
    if (!cap) return TC_EINVAL;
    out[0] = 0;
    for (const char *p = address; p && *p && *p != '|' && *p != '^' && *p != '\r' && *p != '\n'; p++) {
        char c = *p;
        if (formatting(c)) continue;
        if (!dial_char(c)) return TC_EADDRESS;   /* never forward modem command characters */
        if (c >= 'a' && c <= 'z') c = (char)(c - 32);
        push(out, cap, &n, c, &overflow);
    }
    if (!n) return TC_EADDRESS;
    return overflow ? TC_ERANGE : 0;
}

static int starts(const char *s, const char *p) { while (*p) if (*s++ != *p++) return 0; return 1; }
int tc_canonical(const struct tc_settings *s, const char *typed, char *out, unsigned cap)
{
    char digits[TC_ADDRESS]; unsigned n = 0; int overflow = 0, symbols = 0;
    const struct tc_location *loc = tc_current(s);
    if (!typed || !cap) return TC_EINVAL;
    out[0] = 0;
    while (*typed == ' ') typed++;
    if (!*typed) return TC_EADDRESS;
    if (typed[0] == '+') {
        struct canonical c;
        int k = parse_canonical(typed, &c);
        if (k < 0) return k;
        tc_copy(out, cap, typed);
        return tc_len(typed) < cap ? 0 : TC_ERANGE;
    }
    for (const char *p = typed; *p; p++) {
        if (formatting(*p)) continue;
        if (!dial_char(*p)) return TC_EADDRESS;
        if (!is_digit(*p)) symbols = 1;
        if (n + 1 >= sizeof(digits)) return TC_ERANGE;
        digits[n++] = *p;
    }
    digits[n] = 0;
    const struct tc_country *lc = loc ? tc_country_by_id(loc->country_id) : 0;
    if (!lc || symbols || n < 3) { tc_copy(out, cap, digits); return tc_len(digits) < cap ? 0 : TC_ERANGE; }
    char code[8]; tc_utoa(code, sizeof(code), lc->code);
    const char *rest = digits;
    unsigned o = 0;
    if (starts(digits, lc->international) && n > tc_len(lc->international) + 1) {
        rest = digits + tc_len(lc->international);
        unsigned keep = 0;
        for (unsigned k = 1; k <= 3 && !keep; k++) {
            char d[4]; tc_copy(d, k + 1, rest); uint32_t v;
            if (tc_len(d) == k && !tc_atou(d, &v) && tc_country_by_code(v)) keep = k;
        }
        if (!keep) { tc_copy(out, cap, digits); return 0; }
        push(out, cap, &o, '+', &overflow);
        for (unsigned k = 0; k < keep; k++) push(out, cap, &o, rest[k], &overflow);
        push(out, cap, &o, ' ', &overflow);
        push_s(out, cap, &o, rest + keep, &overflow);
        return overflow ? TC_ERANGE : 0;
    }
    push(out, cap, &o, '+', &overflow); push_s(out, cap, &o, code, &overflow); push(out, cap, &o, ' ', &overflow);
    if (lc->code == 1) {
        /* North American Numbering Plan: 1 + 10 digits, 10 digits or 7 */
        if (n == 11 && digits[0] == '1') { rest = digits + 1; n = 10; }
        if (n == 10) {
            push(out, cap, &o, '(', &overflow); for (unsigned k = 0; k < 3; k++) push(out, cap, &o, rest[k], &overflow);
            push_s(out, cap, &o, ") ", &overflow); push_s(out, cap, &o, rest + 3, &overflow);
        } else if (n == 7 && loc->area[0]) {
            push(out, cap, &o, '(', &overflow); push_s(out, cap, &o, loc->area, &overflow);
            push_s(out, cap, &o, ") ", &overflow); push_s(out, cap, &o, rest, &overflow);
        } else { tc_copy(out, cap, digits); return 0; }
        return overflow ? TC_ERANGE : 0;
    }
    if (lc->trunk[0] && starts(digits, lc->trunk)) {
        rest = digits + tc_len(lc->trunk);
        unsigned al = tc_len(loc->area);
        if (al && starts(rest, loc->area) && tc_len(rest) > al) {
            push(out, cap, &o, '(', &overflow); push_s(out, cap, &o, loc->area, &overflow);
            push_s(out, cap, &o, ") ", &overflow); push_s(out, cap, &o, rest + al, &overflow);
        } else push_s(out, cap, &o, rest, &overflow);   /* another area: national number */
    } else if (!lc->trunk[0] || !loc->area[0]) {
        push_s(out, cap, &o, digits, &overflow);        /* closed numbering plan */
    } else {
        push(out, cap, &o, '(', &overflow); push_s(out, cap, &o, loc->area, &overflow);
        push_s(out, cap, &o, ") ", &overflow); push_s(out, cap, &o, digits, &overflow);
    }
    return overflow ? TC_ERANGE : 0;
}
