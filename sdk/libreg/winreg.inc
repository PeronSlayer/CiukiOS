/* SPDX-License-Identifier: MIT
 * Windows registry interchange (XF-5). See winreg.h.
 *
 * Text grammar: Microsoft KB310516 "How to add, modify, or delete registry
 * subkeys and values by using a .reg file" and the Windows 98 Resource Kit
 * REGEDIT chapter (RK-reg, wrkc31_2.htm); behaviour cross-checked against
 * Wine 10.0 programs/regedit/regproc.c (escapes, hex(N), line continuation,
 * [-key] and "name"=- deletions, UTF-16LE with BOM).
 * CREG: libyal libcreg "Windows 9x Registry File (CREG) format" (RGKN key
 * hierarchy, RGDB data blocks, key name and value entries). */
/* Included by registry.c (WINREG_API static); not a separate translation unit. */

static int fail(int e) { errno = e; return -1; }  /* same as reg_fail */

/* ---- bytes ---------------------------------------------------------------- */
struct bytes { uint8_t *p; size_t n, cap; int error; };
static void put(struct bytes *b, const void *s, size_t n)
{
    if (b->error) return;
    if (n > WINREG_FILE_MAX - b->n) { b->error = E2BIG; return; }
    if (b->n + n + 1 > b->cap) {
        size_t cap = b->cap ? b->cap : 256; while (cap < b->n + n + 1) cap *= 2;
        uint8_t *q = realloc(b->p, cap); if (!q) { b->error = ENOMEM; return; } b->p = q; b->cap = cap;
    }
    if (n) memcpy(b->p + b->n, s, n);
    b->n += n; b->p[b->n] = 0;
}
static void puts_(struct bytes *b, const char *s) { put(b, s, strlen(s)); }
static void put16(struct bytes *b, unsigned v) { uint8_t t[2] = {(uint8_t)v, (uint8_t)(v >> 8)}; put(b, t, 2); }
static void put32(struct bytes *b, uint32_t v) { put16(b, v & 0xffff); put16(b, v >> 16); }
static unsigned le16(const uint8_t *p) { return p[0] | (unsigned)p[1] << 8; }
static uint32_t le32(const uint8_t *p) { return le16(p) | (uint32_t)le16(p + 2) << 16; }

/* ---- character sets ----------------------------------------------------------- */
static const uint16_t cp1252[32] = {0x20ac,0x81,0x201a,0x192,0x201e,0x2026,0x2020,0x2021,0x2c6,0x2030,0x160,0x2039,0x152,0x8d,0x17d,0x8f,
    0x90,0x2018,0x2019,0x201c,0x201d,0x2022,0x2013,0x2014,0x2dc,0x2122,0x161,0x203a,0x153,0x9d,0x17e,0x178};
static void utf8_put(struct bytes *b, uint32_t c)
{
    uint8_t t[4]; size_t n;
    if (c < 0x80) { t[0] = (uint8_t)c; n = 1; }
    else if (c < 0x800) { t[0] = 0xc0 | c >> 6; t[1] = 0x80 | (c & 63); n = 2; }
    else if (c < 0x10000) { t[0] = 0xe0 | c >> 12; t[1] = 0x80 | (c >> 6 & 63); t[2] = 0x80 | (c & 63); n = 3; }
    else { t[0] = 0xf0 | c >> 18; t[1] = 0x80 | (c >> 12 & 63); t[2] = 0x80 | (c >> 6 & 63); t[3] = 0x80 | (c & 63); n = 4; }
    put(b, t, n);
}
WINREG_API char *winreg_ansi_to_utf8(const uint8_t *s, size_t n)
{
    struct bytes b = {0};
    for (size_t i = 0; i < n; i++) utf8_put(&b, s[i] >= 0x80 && s[i] < 0xa0 ? cp1252[s[i] - 0x80] : s[i]);
    if (b.error) { free(b.p); errno = b.error; return NULL; }
    if (!b.p) put(&b, "", 0);
    return (char *)b.p;
}
WINREG_API char *winreg_utf16_to_utf8(const uint8_t *s, size_t bytes)
{
    if (bytes & 1) { errno = EINVAL; return NULL; }
    struct bytes b = {0};
    for (size_t i = 0; i < bytes; i += 2) {
        uint32_t c = le16(s + i);
        if (c >= 0xd800 && c < 0xdc00) {
            if (i + 4 > bytes) { free(b.p); errno = EINVAL; return NULL; }
            uint32_t d = le16(s + i + 2);
            if (d < 0xdc00 || d > 0xdfff) { free(b.p); errno = EINVAL; return NULL; }
            c = 0x10000 + ((c - 0xd800) << 10) + (d - 0xdc00); i += 2;
        } else if (c >= 0xdc00 && c <= 0xdfff) { free(b.p); errno = EINVAL; return NULL; }
        utf8_put(&b, c);
    }
    if (b.error) { free(b.p); errno = b.error; return NULL; }
    if (!b.p) put(&b, "", 0);
    return (char *)b.p;
}
static uint32_t utf8_next(const uint8_t **sp)
{
    const uint8_t *s = *sp; uint32_t c = *s++; unsigned n = 0;
    if (c >= 0xf0) { c &= 7; n = 3; } else if (c >= 0xe0) { c &= 15; n = 2; } else if (c >= 0xc0) { c &= 31; n = 1; }
    while (n-- && (*s & 0xc0) == 0x80) c = c << 6 | (*s++ & 63);
    *sp = s; return c;
}
/* UTF-8 to Windows-1252, '?' where the character does not exist there. */
static void ansi_put(struct bytes *b, const char *text)
{
    for (const uint8_t *s = (const uint8_t *)text; *s;) {
        uint32_t c = utf8_next(&s); uint8_t out = '?';
        if (c < 0x80 || (c >= 0xa0 && c < 0x100)) out = (uint8_t)c;
        else for (unsigned i = 0; i < 32; i++) if (cp1252[i] == c && c != i + 0x80) out = (uint8_t)(i + 0x80);
        put(b, &out, 1);
    }
}
static void utf16_put(struct bytes *b, const char *text)
{
    for (const uint8_t *s = (const uint8_t *)text; *s;) {
        uint32_t c = utf8_next(&s);
        if (c >= 0x10000) { c -= 0x10000; put16(b, 0xd800 + (c >> 10)); put16(b, 0xdc00 + (c & 0x3ff)); }
        else put16(b, c);
    }
}

/* ---- text parser ------------------------------------------------------------------- */
WINREG_API int winreg_text_kind(const uint8_t *s, size_t n)
{
    static const char v5[] = "Windows Registry Editor Version 5.00";
    if (n >= 2 && s[0] == 0xff && s[1] == 0xfe) return 5;
    if (n >= 3 && s[0] == 0xef && s[1] == 0xbb && s[2] == 0xbf) { s += 3; n -= 3; }
    if (n >= 8 && !memcmp(s, "REGEDIT4", 8)) return 4;
    if (n >= sizeof(v5) - 1 && !memcmp(s, v5, sizeof(v5) - 1)) return 5;
    return 0;
}
static int hexval(int c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}
static char *skip(char *s) { while (*s == ' ' || *s == '\t') s++; return s; }
static void trim_right(char *s)
{
    size_t n = strlen(s); while (n && (s[n - 1] == ' ' || s[n - 1] == '\t' || s[n - 1] == '\r')) s[--n] = 0;
}
/* Quoted string at *sp (on the opening quote): \\ and \" are escapes, any
 * other backslash is literal, as REGEDIT reads them. */
static char *quoted(char **sp)
{
    char *s = *sp + 1, *out = malloc(strlen(s) + 1), *o = out; if (!out) return NULL;
    for (;; s++) {
        if (!*s) { free(out); errno = EINVAL; return NULL; }
        if (*s == '"') break;
        if (*s == '\\' && (s[1] == '\\' || s[1] == '"')) s++;
        *o++ = *s;
    }
    *o = 0; *sp = s + 1; return out;
}
struct parse { winreg_sink sink; void *ctx; int version; char *key; unsigned keys; };
static int emit_value(struct parse *p, const char *name, uint32_t type, const void *data, size_t n)
{
    struct winreg_event e = {WINREG_VALUE, p->key, name, type, data, n};
    return p->sink(p->ctx, &e);
}
static int hex_value(struct parse *p, const char *name, char *s)
{
    /* s is "hex:" or "hex(N):" */
    uint32_t type = WR_TYPE_BINARY; s += 3;
    if (*s == '(') {
        s++; uint32_t t = 0; unsigned digits = 0;
        for (; hexval(*s) >= 0; s++) { if (++digits > 8) return fail(EINVAL); t = t << 4 | (uint32_t)hexval(*s); }
        if (!digits || *s++ != ')') return fail(EINVAL);
        type = t;
    }
    if (*s++ != ':') return fail(EINVAL);
    uint8_t *data = malloc(strlen(s) / 2 + 2); size_t n = 0; if (!data) return -1;
    for (s = skip(s); *s;) {
        int a = hexval(*s), b = -1;
        if (a < 0) goto bad;
        if (hexval(s[1]) >= 0) { b = hexval(s[1]); s += 2; } else s++;
        if (n >= WINREG_VALUE_MAX) { free(data); return fail(E2BIG); }
        data[n++] = (uint8_t)(b < 0 ? a : a << 4 | b);
        s = skip(s);
        if (*s == ',') s = skip(s + 1); else if (*s && *s != ';') goto bad;
        if (*s == ';') break;
    }
    int result;
    if (type == WR_TYPE_SZ) {
        /* REG_SZ spelled as hex: decode its characters, drop terminators. */
        while (n >= (p->version == 5 ? 2u : 1u) && (p->version == 5 ? !data[n - 1] && !data[n - 2] : !data[n - 1]))
            n -= p->version == 5 ? 2 : 1;
        char *text = p->version == 5 ? winreg_utf16_to_utf8(data, n) : winreg_ansi_to_utf8(data, n);
        if (!text) { free(data); return -1; }
        result = emit_value(p, name, WR_TYPE_SZ, text, strlen(text) + 1); free(text);
    } else result = emit_value(p, name, type, data, n);
    free(data); return result;
bad: free(data); return fail(EINVAL);
}
static int do_line(struct parse *p, char *line)
{
    char *s = skip(line); trim_right(s);
    if (!*s || *s == ';' || *s == '#') return 0;
    if (*s == '[') {
        size_t n = strlen(s); if (n < 3 || s[n - 1] != ']') return fail(EINVAL);
        s[n - 1] = 0; s++; int del = *s == '-'; if (del) s++;
        if (!*s || strchr(s, '[') || strchr(s, ']')) return fail(EINVAL);
        for (char *c = s; *c; c++) if ((c == s || c[-1] == '\\') && (c[0] == '\\' || !c[0])) return fail(EINVAL);
        if (s[strlen(s) - 1] == '\\') return fail(EINVAL);
        if (p->keys >= WINREG_KEYS_MAX) return fail(E2BIG);
        char *k = strdup(s); if (!k) return -1;
        free(p->key); p->key = del ? NULL : k; p->keys++;
        struct winreg_event e = {del ? WINREG_DELETE_KEY : WINREG_KEY, k, "", 0, NULL, 0};
        int r = p->sink(p->ctx, &e); if (del) free(k); return r;
    }
    if (!p->key) return fail(EINVAL);
    char *name; int heap = 0;
    if (*s == '@') { name = ""; s++; }
    else if (*s == '"') { name = quoted(&s); if (!name) return -1; heap = 1; }
    else return fail(EINVAL);
    s = skip(s);
    int r;
    if (*s++ != '=') { r = fail(EINVAL); goto done; }
    s = skip(s);
    if (*s == '-' && !*skip(s + 1)) {
        struct winreg_event e = {WINREG_DELETE_VALUE, p->key, name, 0, NULL, 0}; r = p->sink(p->ctx, &e);
    } else if (*s == '"') {
        char *text = quoted(&s);
        if (!text) { r = -1; goto done; }
        s = skip(s);
        if (*s && *s != ';') { free(text); r = fail(EINVAL); goto done; }
        r = emit_value(p, name, WR_TYPE_SZ, text, strlen(text) + 1); free(text);
    } else if (!strncmp(s, "dword:", 6)) {
        s = skip(s + 6); uint32_t v = 0; unsigned digits = 0;
        for (; hexval(*s) >= 0; s++) { if (++digits > 8) { r = fail(EINVAL); goto done; } v = v << 4 | (uint32_t)hexval(*s); }
        s = skip(s);
        if (!digits || (*s && *s != ';')) { r = fail(EINVAL); goto done; }
        uint8_t le[4] = {(uint8_t)v, (uint8_t)(v >> 8), (uint8_t)(v >> 16), (uint8_t)(v >> 24)};
        r = emit_value(p, name, WR_TYPE_DWORD, le, 4);
    } else if (!strncmp(s, "hex", 3) && (s[3] == ':' || s[3] == '(')) r = hex_value(p, name, s);
    else r = fail(EINVAL);
done: if (heap) free(name); return r;
}
WINREG_API int winreg_text_parse(const uint8_t *bytes, size_t n, winreg_sink sink, void *ctx)
{
    int kind = winreg_text_kind(bytes, n);
    if (!kind) return fail(EINVAL);
    if (n > WINREG_FILE_MAX) return fail(E2BIG);
    char *text;
    if (n >= 2 && bytes[0] == 0xff && bytes[1] == 0xfe) text = winreg_utf16_to_utf8(bytes + 2, (n - 2) & ~(size_t)1);
    else {
        if (n >= 3 && bytes[0] == 0xef && bytes[1] == 0xbb && bytes[2] == 0xbf) { bytes += 3; n -= 3; }
        if (memchr(bytes, 0, n)) return fail(EINVAL);
        text = kind == 4 ? winreg_ansi_to_utf8(bytes, n) : strndup((const char *)bytes, n);
    }
    if (!text) return -1;
    struct parse p = {sink, ctx, kind, NULL, 0};
    int result = 0, header = 0;
    char *line = text;
    while (line && !result) {
        char *next = strchr(line, '\n'); if (next) *next++ = 0;
        if (!header) {
            char *h = skip(line); trim_right(h);
            if (strcmp(h, kind == 4 ? "REGEDIT4" : "Windows Registry Editor Version 5.00")) { result = fail(EINVAL); break; }
            header = 1; line = next; continue;
        }
        /* A hex value ending in a backslash continues on the next line. */
        char *eq = NULL, *c = skip(line);
        if (*c == '@') eq = skip(c + 1);
        else if (*c == '"') {
            for (c++; *c && *c != '"'; c++) if (*c == '\\' && c[1]) c++;
            if (*c == '"') eq = skip(c + 1);
        }
        if (eq && *eq != '=') eq = NULL;
        trim_right(line);
        if (eq && !strncmp(skip(eq + 1), "hex", 3)) {
            size_t cap = strlen(line) + 1; char *joined = malloc(cap); if (!joined) { result = -1; break; }
            strcpy(joined, line);
            for (;;) {
                size_t m = strlen(joined);
                if (!m || joined[m - 1] != '\\') break;
                joined[m - 1] = 0;
                if (!next) { free(joined); result = fail(EINVAL); goto out; }
                char *more = next; next = strchr(more, '\n'); if (next) *next++ = 0;
                trim_right(more); more = skip(more);
                if (strlen(joined) + strlen(more) + 1 > WINREG_FILE_MAX) { free(joined); result = fail(E2BIG); goto out; }
                char *grown = realloc(joined, strlen(joined) + strlen(more) + 1); if (!grown) { free(joined); result = -1; goto out; }
                joined = grown; strcat(joined, more);
            }
            result = do_line(&p, joined); free(joined);
        } else result = do_line(&p, line);
        line = next;
    }
out: free(p.key); free(text); return result;
}

/* ---- CREG parser ------------------------------------------------------------------------ */
WINREG_API int creg_signature(const uint8_t *b, size_t n) { return n >= 32 && !memcmp(b, "CREG", 4); }
struct creg { const uint8_t *b; size_t n; const uint8_t *rgkn; size_t rgkn_size, entries; const uint8_t *block[1024]; size_t block_size[1024]; unsigned blocks; winreg_sink sink; void *ctx; unsigned seen; };
/* The key name entry with this index inside RGDB block `block`. */
static const uint8_t *creg_entry(struct creg *c, unsigned block, unsigned index, size_t *size)
{
    if (block >= c->blocks) return NULL;
    const uint8_t *d = c->block[block]; size_t n = c->block_size[block];
    for (size_t at = 32; at + 20 <= n;) {
        size_t sz = le32(d + at);
        if (sz < 20 || sz > n - at) return NULL;
        if (le16(d + at + 4) == index) { *size = sz; return d + at; }
        at += sz;
    }
    return NULL;
}
static int creg_node(struct creg *c, size_t off, char *path, size_t plen, unsigned depth, int root)
{
    if (depth > WINREG_DEPTH_MAX || ++c->seen > WINREG_KEYS_MAX) return fail(depth > WINREG_DEPTH_MAX ? EINVAL : E2BIG);
    if (off < c->entries || off > c->rgkn_size || c->rgkn_size - off < 28 || (off - c->entries) % 28) return fail(EINVAL);
    const uint8_t *k = c->rgkn + off;
    unsigned index = le16(k + 24), block = le16(k + 26);
    size_t esz; const uint8_t *e = creg_entry(c, block, index, &esz);
    if (!e) return fail(EINVAL);
    size_t nl = le16(e + 12), nv = le16(e + 14);
    if (esz < 20 || nl > esz - 20) return fail(EINVAL);
    size_t child_len = plen;
    if (!root) {
        char *name = winreg_ansi_to_utf8(e + 20, nl); if (!name) return -1;
        size_t m = strlen(name);
        if (!m || strchr(name, '\\') || plen + m + 2 > REG_PATH_BYTES_MAX) { free(name); return fail(EINVAL); }
        if (plen) path[plen++] = '\\';
        memcpy(path + plen, name, m + 1); free(name); child_len = plen + m;
    }
    path[child_len] = 0;
    struct winreg_event ke = {WINREG_KEY, path, "", 0, NULL, 0};
    if (c->sink(c->ctx, &ke)) return -1;
    size_t at = 20 + nl;
    for (size_t v = 0; v < nv; v++) {
        if (esz - at < 12) return fail(EINVAL);
        uint32_t type = le32(e + at); size_t vn = le16(e + at + 8), dn = le16(e + at + 10);
        if (vn + dn > esz - at - 12) return fail(EINVAL);
        char *vname = winreg_ansi_to_utf8(e + at + 12, vn); if (!vname) return -1;
        const uint8_t *data = e + at + 12 + vn; int r;
        if (type == WR_TYPE_SZ) {
            size_t len = dn; while (len && !data[len - 1]) len--;      /* terminator is optional */
            char *text = winreg_ansi_to_utf8(data, len);
            if (!text) { free(vname); return -1; }
            struct winreg_event ve = {WINREG_VALUE, path, vname, type, text, strlen(text) + 1};
            r = c->sink(c->ctx, &ve); free(text);
        } else if (type == WR_TYPE_DWORD && dn != 4) { free(vname); return fail(EINVAL); }
        else { struct winreg_event ve = {WINREG_VALUE, path, vname, type, data, dn}; r = c->sink(c->ctx, &ve); }
        free(vname); if (r) return -1;
        at += 12 + vn + dn;
    }
    size_t child = le32(k + 16);
    for (unsigned guard = 0; child != 0xffffffffu; guard++) {
        if (guard > WINREG_KEYS_MAX) return fail(EINVAL);
        if (creg_node(c, child, path, child_len, depth + 1, 0)) return -1;
        if (child < c->entries || child > c->rgkn_size || c->rgkn_size - child < 28) return fail(EINVAL);
        child = le32(c->rgkn + child + 20);
    }
    path[plen] = 0; return 0;
}
WINREG_API int creg_parse(const uint8_t *b, size_t n, winreg_sink sink, void *ctx)
{
    if (!creg_signature(b, n)) return fail(EINVAL);
    if (n > WINREG_FILE_MAX) return fail(E2BIG);
    struct creg *c = calloc(1, sizeof(*c)); if (!c) return -1;
    c->b = b; c->n = n; c->sink = sink; c->ctx = ctx;
    int result = fail(EINVAL);
    if (le16(b + 6) != 1 || n < 64 || memcmp(b + 32, "RGKN", 4)) goto done;
    c->rgkn = b + 32; c->rgkn_size = le32(c->rgkn + 4);
    if (c->rgkn_size < 32 || c->rgkn_size > n - 32) goto done;
    c->entries = le32(c->rgkn + 8);
    if (c->entries < 32 || c->entries > c->rgkn_size) goto done;
    size_t at = le32(b + 8); unsigned count = le16(b + 16);
    if (at < 32 + c->rgkn_size || at > n || count > 1024) goto done;
    for (unsigned i = 0; i < count; i++) {
        if (n - at < 32 || memcmp(b + at, "RGDB", 4)) goto done;
        size_t sz = le32(b + at + 4);
        if (sz < 32 || sz > n - at) goto done;
        c->block[i] = b + at; c->block_size[i] = sz; at += sz; c->blocks++;
    }
    char *path = malloc(REG_PATH_BYTES_MAX + 1); if (!path) { result = -1; goto done; }
    path[0] = 0;
    result = c->rgkn_size - c->entries >= 28 ? creg_node(c, c->entries, path, 0, 0, 1) : fail(EINVAL);
    free(path);
done: free(c); return result;
}

/* ---- text writer -------------------------------------------------------------------------- */
struct tw { struct bytes b; int version; };
static int tw_emit(void *out, const struct winreg_event *e)
{
    struct tw *w = out; struct bytes *b = &w->b;
    if (e->op == WINREG_KEY) { puts_(b, "\r\n["); puts_(b, e->key); puts_(b, "]\r\n"); return b->error ? fail(b->error) : 0; }
    if (e->op != WINREG_VALUE) return fail(EINVAL);
    if (*e->name) {
        puts_(b, "\"");
        for (const char *s = e->name; *s; s++) { if (*s == '\\' || *s == '"') puts_(b, "\\"); put(b, s, 1); }
        puts_(b, "\"=");
    } else puts_(b, "@=");
    char number[40];
    int control = 0;
    if (e->type == WR_TYPE_SZ) for (const char *s = e->data; *s; s++) if ((unsigned char)*s < 0x20) control = 1;
    if (e->type == WR_TYPE_SZ && !control) {
        puts_(b, "\"");
        for (const char *s = e->data; *s; s++) { if (*s == '\\' || *s == '"') puts_(b, "\\"); put(b, s, 1); }
        puts_(b, "\"\r\n");
    } else if (e->type == WR_TYPE_DWORD && e->size == 4) {
        const uint8_t *d = e->data; snprintf(number, sizeof(number), "dword:%08x\r\n", (unsigned)le32(d)); puts_(b, number);
    } else {
        const uint8_t *data = e->data; size_t n = e->size; struct bytes wide = {0};
        uint32_t type = e->type;
        if (e->type == WR_TYPE_SZ) {    /* a string with control characters travels as hex(1) */
            if (w->version == 5) { utf16_put(&wide, e->data); put16(&wide, 0); } else { ansi_put(&wide, e->data); put(&wide, "\0", 1); }
            if (wide.error) { free(wide.p); return fail(wide.error); }
            data = wide.p; n = wide.n;
        }
        if (type == WR_TYPE_BINARY) puts_(b, "hex:"); else { snprintf(number, sizeof(number), "hex(%x):", (unsigned)type); puts_(b, number); }
        size_t col = strlen(type == WR_TYPE_BINARY ? "hex:" : number) + (*e->name ? strlen(e->name) + 3 : 2);
        for (size_t i = 0; i < n; i++) {
            if (col > 74) { puts_(b, "\\\r\n  "); col = 2; }
            snprintf(number, sizeof(number), "%02x%s", data[i], i + 1 < n ? "," : ""); puts_(b, number); col += 3;
        }
        puts_(b, "\r\n"); free(wide.p);
    }
    return b->error ? fail(b->error) : 0;
}
WINREG_API uint8_t *winreg_text_write(int version, winreg_walk walk, void *ctx, size_t *size)
{
    if (version != 4 && version != 5) { errno = EINVAL; return NULL; }
    struct tw w = {{0}, version};
    puts_(&w.b, version == 4 ? "REGEDIT4\r\n" : "Windows Registry Editor Version 5.00\r\n");
    if (walk(ctx, tw_emit, &w) || w.b.error) { int e = w.b.error ? w.b.error : errno; free(w.b.p); errno = e; return NULL; }
    struct bytes out = {0};
    if (version == 5) { put16(&out, 0xfeff); utf16_put(&out, (const char *)w.b.p); }
    else ansi_put(&out, (const char *)w.b.p);
    free(w.b.p);
    if (out.error) { free(out.p); errno = out.error; return NULL; }
    *size = out.n; return out.p;
}

/* ---- CREG writer --------------------------------------------------------------------------- */
struct cvalue { char *name; uint32_t type; uint8_t *data; size_t size; struct cvalue *next; };
struct cnode { char *name; int parent, child, next; struct cvalue *values, **tail; unsigned block, index; };
struct cw { struct cnode *n; unsigned count, cap; };
static int cw_find(struct cw *w, int parent, const char *name, size_t len)
{
    for (int i = w->n[parent].child; i >= 0; i = w->n[i].next)
        if (strlen(w->n[i].name) == len && !strncmp(w->n[i].name, name, len)) return i;
    return -1;
}
static int cw_add(struct cw *w, int parent, const char *name, size_t len)
{
    if (w->count >= WINREG_KEYS_MAX) return fail(E2BIG);
    if (w->count == w->cap) {
        unsigned cap = w->cap ? w->cap * 2 : 64; struct cnode *p = realloc(w->n, cap * sizeof(*p)); if (!p) return -1;
        w->n = p; w->cap = cap;
    }
    struct cnode *n = &w->n[w->count]; memset(n, 0, sizeof(*n));
    n->name = strndup(name, len); if (!n->name) return -1;
    n->parent = parent; n->child = n->next = -1; n->tail = &n->values;
    if (parent >= 0) {   /* append as the last sibling */
        int *link = &w->n[parent].child; while (*link >= 0) link = &w->n[*link].next; *link = (int)w->count;
    }
    return (int)w->count++;
}
static int cw_path(struct cw *w, const char *path)
{
    int at = 0;
    while (*path) {
        const char *end = strchr(path, '\\'); size_t len = end ? (size_t)(end - path) : strlen(path);
        if (!len) return fail(EINVAL);
        int c = cw_find(w, at, path, len);
        if (c < 0) { c = cw_add(w, at, path, len); if (c < 0) return -1; }
        at = c; path += len; if (*path) path++;
    }
    return at;
}
static int cw_emit(void *out, const struct winreg_event *e)
{
    struct cw *w = out;
    int at = cw_path(w, e->key); if (at < 0) return -1;
    if (e->op == WINREG_KEY) return 0;
    int raw = e->op == WINREG_VALUE_RAW;
    if (e->op != WINREG_VALUE && !raw) return fail(EINVAL);
    if (!raw && e->type != WR_TYPE_SZ && e->type != WR_TYPE_BINARY && e->type != WR_TYPE_DWORD) return fail(ENOTSUP);
    struct bytes name = {0}, data = {0};
    ansi_put(&name, e->name);
    if (!raw && e->type == WR_TYPE_SZ) { ansi_put(&data, e->data); put(&data, "\0", 1); }
    else put(&data, e->data, e->size);
    if (name.error || data.error || (name.n > 0xffff) || data.n > 0xffff) {
        int err = name.error ? name.error : data.error ? data.error : E2BIG; free(name.p); free(data.p); return fail(err);
    }
    struct cvalue *v = calloc(1, sizeof(*v));
    if (!v) { free(name.p); free(data.p); return -1; }
    v->name = (char *)name.p ? (char *)name.p : strdup(""); v->type = e->type; v->data = data.p; v->size = data.n;
    if (!v->name) { free(data.p); free(v); return -1; }
    *w->n[at].tail = v; w->n[at].tail = &v->next; return 0;
}
static uint32_t entry_size(const struct cnode *n)
{
    size_t sz = 20 + strlen(n->name);   /* names are stored ANSI: ASCII length is bytes below; see below */
    for (struct cvalue *v = n->values; v; v = v->next) sz += 12 + strlen(v->name) + v->size;
    return (uint32_t)sz;
}
static uint32_t name_hash(const char *s)
{
    uint32_t h = 0; for (; *s; s++) { unsigned c = (unsigned char)*s; if (c < 0x80) h += (c >= 'a' && c <= 'z') ? c - 32 : c; } return h;
}
WINREG_API uint8_t *creg_write(winreg_walk walk, void *ctx, size_t *size)
{
    struct cw w = {0}; uint8_t *result = NULL; struct bytes out = {0};
    int err = 0;
    if (cw_add(&w, -1, "", 0) < 0) { err = errno; goto done; }
    if (walk(ctx, cw_emit, &w)) { err = errno; goto done; }
    /* Key names in the hierarchy are ANSI too: convert to stored form first. */
    for (unsigned i = 1; i < w.count; i++) {
        struct bytes a = {0}; ansi_put(&a, w.n[i].name);
        if (a.error || !a.p || a.n > 0xffff) { free(a.p); err = a.error ? a.error : EINVAL; goto done; }
        free(w.n[i].name); w.n[i].name = (char *)a.p;
    }
    /* Assign RGDB blocks (64 KiB limit per block) and per-block indexes. */
    unsigned blocks = 0, in_block = 0; size_t used = 32; size_t *block_bytes = calloc(w.count + 1, sizeof(size_t));
    if (!block_bytes) { err = errno; goto done; }
    for (unsigned i = 0; i < w.count; i++) {
        size_t sz = (entry_size(&w.n[i]) + 7u) & ~7u;
        if (sz > 0xff00 || sz < 20) { free(block_bytes); err = E2BIG; goto done; }
        if (used + sz > 0xffe0 || (i && in_block >= 0xfffe)) { block_bytes[blocks++] = used; used = 32; in_block = 0; }
        w.n[i].block = blocks; w.n[i].index = in_block++; used += sz;
    }
    block_bytes[blocks++] = used;
    if (blocks > 1024) { free(block_bytes); err = E2BIG; goto done; }
    size_t rgkn = 32 + 28 * (size_t)w.count;
    /* File header. */
    put(&out, "CREG", 4); put16(&out, 0); put16(&out, 1); put32(&out, (uint32_t)(32 + rgkn)); put32(&out, 0);
    put16(&out, blocks); put16(&out, 0); put16(&out, 0); put16(&out, 1); put32(&out, 0); put32(&out, 0);
    /* RGKN. */
    put(&out, "RGKN", 4); put32(&out, (uint32_t)rgkn); put32(&out, 32); put32(&out, 0); put32(&out, 0); put32(&out, 0); put32(&out, 0); put32(&out, 0);
    for (unsigned i = 0; i < w.count; i++) {
        struct cnode *n = &w.n[i];
        put32(&out, 0); put32(&out, i ? name_hash(n->name) : 0); put32(&out, 0xffffffffu);
        put32(&out, n->parent >= 0 ? 32u + 28u * (unsigned)n->parent : 0xffffffffu);
        put32(&out, n->child >= 0 ? 32u + 28u * (unsigned)n->child : 0xffffffffu);
        put32(&out, n->next >= 0 ? 32u + 28u * (unsigned)n->next : 0xffffffffu);
        put16(&out, n->index); put16(&out, n->block);
    }
    /* RGDB blocks. */
    unsigned at = 0;
    for (unsigned b = 0; b < blocks; b++) {
        put(&out, "RGDB", 4); put32(&out, (uint32_t)block_bytes[b]); put32(&out, 0); put16(&out, 8); put16(&out, b);
        put32(&out, (uint32_t)(block_bytes[b] - 32)); put16(&out, 0); put16(&out, 0); put32(&out, 0); put32(&out, 0);
        for (; at < w.count && w.n[at].block == b; at++) {
            struct cnode *n = &w.n[at]; uint32_t used_size = entry_size(n), sz = (used_size + 7u) & ~7u;
            unsigned nv = 0; for (struct cvalue *v = n->values; v; v = v->next) nv++;
            if (nv > 0xffff) { free(block_bytes); err = E2BIG; goto done; }
            put32(&out, sz); put16(&out, n->index); put16(&out, 0); put32(&out, used_size); put16(&out, (unsigned)strlen(n->name));
            put16(&out, nv); put32(&out, 0); put(&out, n->name, strlen(n->name));
            for (struct cvalue *v = n->values; v; v = v->next) {
                put32(&out, v->type); put32(&out, 0); put16(&out, (unsigned)strlen(v->name)); put16(&out, (unsigned)v->size);
                put(&out, v->name, strlen(v->name)); put(&out, v->data, v->size);
            }
            for (uint32_t pad = used_size; pad < sz; pad++) put(&out, "\0", 1);
        }
    }
    free(block_bytes);
    if (out.error) { err = out.error; goto done; }
    result = out.p; *size = out.n; out.p = NULL;
done:
    free(out.p);
    for (unsigned i = 0; i < w.count; i++) {
        free(w.n[i].name);
        while (w.n[i].values) { struct cvalue *v = w.n[i].values; w.n[i].values = v->next; free(v->name); free(v->data); free(v); }
    }
    free(w.n);
    if (!result) errno = err ? err : EINVAL;
    return result;
}
