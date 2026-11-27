/* wab32.dll: LDAP URLs and directory searches for IWABObject::LDAPUrl
 * (NW-9, fx-gap61 round 4). SPDX-License-Identifier: LGPL-2.1-or-later
 *
 * Behaviour: WAB reference, IWABObject::LDAPUrl ("Processes an LDAP URL and
 * displays the results obtained from the URL. If the URL only contains a
 * server name, the WAB launches the Find window with the server name filled
 * in. If the URL contains an LDAP query, the query is processed. If the
 * query has a single result, the WAB shows details about the result; if the
 * query has multiple results, the WAB shows the Find dialog box with
 * multiple search results filled in"; the URL "must begin with ldap://";
 * WABOBJECT_LDAPURL_RETURN_MAILUSER returns the single result as a MailUser
 * and MAPI_E_AMBIGUOUS_RECIPIENT for several; the default bind is
 * anonymous; MAPI_UNICODE: the URL is a WCHAR string). URL syntax RFC 4516
 * (host, port 389, dn, attributes, scope base/one/sub, filter
 * "(objectClass=*)" by default, percent-encoding); filters RFC 4515 (and,
 * or, not, equality, substrings, >=, <=, ~=, presence, \XX escapes);
 * protocol RFC 4511 (LDAPv3 BindRequest with simple anonymous
 * authentication, SearchRequest, SearchResultEntry/Done, UnbindRequest; BER
 * with definite lengths, X.690). The socket API is wsock32's, loaded on use
 * (as comdlg32 for the Open dialog); results become contacts through Mail
 * and News's attribute table (wab_format.c wab_attribute: cn, mail, sn,
 * givenName, telephoneNumber...). LDAP_AUTH_NEGOTIATE (a Kerberos/NTLM
 * bind) is not offered: it fails with MAPI_E_NO_SUPPORT. */
#define WAB_FORMAT_FREESTANDING 1
#include "internal.h"
#include "../../../apps/mail/wab_format.h"
extern HANDLE W32API LoadLibraryA(const char *);
extern void *W32API GetProcAddress(HANDLE, const char *);

static uint32_t slen(const char *s) { uint32_t n = 0; if (s) while (s[n]) n++; return n; }
static int hexv(char c) { return c >= '0' && c <= '9' ? c - '0' : (c | 32) >= 'a' && (c | 32) <= 'f' ? (c | 32) - 'a' + 10 : -1; }
static int fold_is(const char *a, uint32_t n, const char *b) { if (slen(b) != n) return 0; for (uint32_t i = 0; i < n; i++) if ((a[i] | 32) != (b[i] | 32)) return 0; return 1; }

/* ---- the URL (RFC 4516) ---- */
/* Percent-decodes [s, s + n) into out; -1 when malformed or too long. */
static int pct(const char *s, uint32_t n, char *out, uint32_t cap)
{
    uint32_t o = 0;
    for (uint32_t i = 0; i < n; i++) {
        char c = s[i];
        if (c == '%') { if (i + 2 >= n) return -1; int a = hexv(s[i + 1]), b = hexv(s[i + 2]); if (a < 0 || b < 0) return -1; c = (char)(a << 4 | b); i += 2; }
        if (o + 1 >= cap || !c) return -1;
        out[o++] = c;
    }
    out[o] = 0;
    return 0;
}
int wab_ldap_parse(const char *url, struct wab_ldap_url *u)
{
    for (uint32_t i = 0; i < sizeof(*u); i++) ((uint8_t *)u)[i] = 0;
    if (!url || slen(url) < 7 || !fold_is(url, 7, "ldap://")) return -1;
    const char *p = url + 7, *end = p; while (*end && *end != '/') end++;
    const char *colon = p; while (colon < end && *colon != ':') colon++;
    if (pct(p, (uint32_t)(colon - p), u->host, sizeof(u->host)) || !u->host[0]) return -1;
    u->port = 389;
    if (colon < end) {
        uint32_t v = 0; if (colon + 1 == end) return -1;
        for (const char *d = colon + 1; d < end; d++) { if (*d < '0' || *d > '9' || (v = v * 10 + (uint32_t)(*d - '0')) > 65535) return -1; }
        if (!v) return -1;
        u->port = v;
    }
    u->scope = 0;                                            /* base */
    wab_bytes_copy(u->filter, "(objectClass=*)", 16);
    if (!*end || !end[1]) { u->server_only = 1; return 0; }  /* "ldap://server" or "ldap://server/" */
    const char *part[5] = {end + 1, 0, 0, 0, 0}; uint32_t len[5] = {0}; unsigned k = 0;
    for (const char *q = end + 1;; q++) {
        if (!*q || *q == '?') { len[k] = (uint32_t)(q - part[k]); if (!*q || k == 4) break; part[++k] = q + 1; }
    }
    if (pct(part[0], len[0], u->dn, sizeof(u->dn))) return -1;
    if (k >= 1 && pct(part[1], len[1], u->attributes, sizeof(u->attributes))) return -1;
    if (k >= 2 && len[2]) {
        if (fold_is(part[2], len[2], "base")) u->scope = 0;
        else if (fold_is(part[2], len[2], "one")) u->scope = 1;
        else if (fold_is(part[2], len[2], "sub")) u->scope = 2;
        else return -1;
    }
    if (k >= 3 && len[3] && pct(part[3], len[3], u->filter, sizeof(u->filter))) return -1;
    if (k >= 4 && len[4]) {                                  /* a critical extension ("!") that is not supported fails */
        for (const char *x = part[4]; x < part[4] + len[4]; x++) if (*x == '!' && (x == part[4] || x[-1] == ',')) return -1;
    }
    return 0;
}

/* ---- BER (X.690, definite lengths) ---- */
struct ber { uint8_t *p; uint32_t n, cap; int bad; };
static void ber_put(struct ber *b, const void *s, uint32_t n)
{
    if (b->bad || b->n + n > b->cap) { b->bad = 1; return; }
    wab_bytes_copy(b->p + b->n, s, n); b->n += n;
}
static void ber_head(struct ber *b, uint8_t tag, uint32_t len)
{
    uint8_t h[6]; uint32_t k = 0; h[k++] = tag;
    if (len < 128) h[k++] = (uint8_t)len;
    else if (len < 256) { h[k++] = 0x81; h[k++] = (uint8_t)len; }
    else if (len < 65536) { h[k++] = 0x82; h[k++] = (uint8_t)(len >> 8); h[k++] = (uint8_t)len; }
    else { h[k++] = 0x83; h[k++] = (uint8_t)(len >> 16); h[k++] = (uint8_t)(len >> 8); h[k++] = (uint8_t)len; }
    ber_put(b, h, k);
}
static void ber_tlv(struct ber *b, uint8_t tag, const void *v, uint32_t n) { ber_head(b, tag, n); ber_put(b, v, n); }
static void ber_int(struct ber *b, uint8_t tag, uint32_t v)
{
    uint8_t d[5]; uint32_t k = 0;
    if (v >= 0x800000u) d[k++] = (uint8_t)(v >> 24);
    if (v >= 0x8000u) d[k++] = (uint8_t)(v >> 16);
    if (v >= 0x80u) d[k++] = (uint8_t)(v >> 8);
    d[k++] = (uint8_t)v;
    ber_tlv(b, tag, d, k);
}
/* Wraps what was written since start in a constructed tag. */
static void ber_wrap(struct ber *b, uint32_t start, uint8_t tag)
{
    if (b->bad) return;
    uint32_t len = b->n - start, head = len < 128 ? 2 : len < 256 ? 3 : len < 65536 ? 4 : 5;
    if (b->n + head > b->cap) { b->bad = 1; return; }
    for (uint32_t i = b->n; i-- > start;) b->p[i + head] = b->p[i];
    struct ber h = {b->p + start, 0, head, 0};
    ber_head(&h, tag, len);
    b->n += head;
}

/* ---- filters (RFC 4515) into BER (RFC 4511 4.5.1.7) ---- */
static int filter_value(const char *s, uint32_t n, char *out, uint32_t cap, uint32_t *len)
{
    uint32_t o = 0;
    for (uint32_t i = 0; i < n; i++) {
        char c = s[i];
        if (c == '\\') { if (i + 2 >= n) return -1; int a = hexv(s[i + 1]), b = hexv(s[i + 2]); if (a < 0 || b < 0) return -1; c = (char)(a << 4 | b); i += 2; }
        else if (c == '(' || c == ')' || c == '*' || !c) return -1;
        if (o >= cap) return -1;
        out[o++] = c;
    }
    *len = o;
    return 0;
}
static int filter(struct ber *b, const char *s, uint32_t n, unsigned depth)
{
    if (depth > 16 || n < 3 || s[0] != '(' || s[n - 1] != ')') return -1;
    s++; n -= 2;
    uint32_t start = b->n;
    if (s[0] == '&' || s[0] == '|' || s[0] == '!') {
        uint8_t tag = s[0] == '&' ? 0xa0 : s[0] == '|' ? 0xa1 : 0xa2; unsigned parts = 0;
        for (uint32_t i = 1; i < n;) {
            if (s[i] != '(') return -1;
            uint32_t j = i; int level = 0;
            for (; j < n; j++) { if (s[j] == '\\') { j += 2; continue; } if (s[j] == '(') level++; else if (s[j] == ')' && !--level) break; }
            if (j >= n || filter(b, s + i, j - i + 1, depth + 1)) return -1;
            parts++; i = j + 1;
        }
        if (!parts || (tag == 0xa2 && parts != 1)) return -1;
        ber_wrap(b, start, tag);
        return b->bad ? -1 : 0;
    }
    uint32_t op = 0; while (op < n && s[op] != '=' && s[op] != '~' && s[op] != '>' && s[op] != '<') op++;
    if (!op || op >= n) return -1;
    uint8_t kind = 0xa3; uint32_t vstart = op + 1;
    if (s[op] != '=') { if (op + 1 >= n || s[op + 1] != '=') return -1; kind = s[op] == '~' ? 0xa8 : s[op] == '>' ? 0xa5 : 0xa6; vstart = op + 2; }
    for (uint32_t i = 0; i < op; i++) if (!((s[i] >= 'a' && s[i] <= 'z') || (s[i] >= 'A' && s[i] <= 'Z') || (s[i] >= '0' && s[i] <= '9') || s[i] == '-' || s[i] == ';' || s[i] == '.')) return -1;
    const char *v = s + vstart; uint32_t vn = n - vstart;
    char value[256]; uint32_t len;
    if (kind == 0xa3 && vn == 1 && v[0] == '*') { ber_tlv(b, 0x87, s, op); return b->bad ? -1 : 0; }   /* present */
    int star = 0; for (uint32_t i = 0; i < vn; i++) star |= v[i] == '*';
    if (kind == 0xa3 && star) {                                  /* substrings: initial, any..., final */
        ber_tlv(b, 0x04, s, op);
        uint32_t seq = b->n;
        uint32_t i = 0, piece = 0;
        for (;; piece++) {
            uint32_t j = i; while (j < vn && v[j] != '*') j++;
            if (j > i) {
                if (filter_value(v + i, j - i, value, sizeof(value), &len)) return -1;
                ber_tlv(b, !piece ? 0x80 : j == vn ? 0x82 : 0x81, value, len);
            }
            if (j >= vn) break;
            i = j + 1;
        }
        ber_wrap(b, seq, 0x30);
        ber_wrap(b, start, 0xa4);
        return b->bad ? -1 : 0;
    }
    if (filter_value(v, vn, value, sizeof(value), &len)) return -1;
    ber_tlv(b, 0x04, s, op); ber_tlv(b, 0x04, value, len);
    ber_wrap(b, start, kind);
    return b->bad ? -1 : 0;
}

/* ---- wsock32 ---- */
struct sock_api {
    int (W32API *startup)(uint16_t, void *);
    uintptr_t (W32API *socket)(int, int, int);
    int (W32API *connect)(uintptr_t, const void *, int);
    int (W32API *send)(uintptr_t, const char *, int, int);
    int (W32API *recv)(uintptr_t, char *, int, int);
    int (W32API *close)(uintptr_t);
    int (W32API *setopt)(uintptr_t, int, int, const char *, int);
    void *(W32API *byname)(const char *);
    uint32_t (W32API *addr)(const char *);
};
static int sock_load(struct sock_api *a)
{
    HANDLE m = LoadLibraryA("wsock32.dll");
    if (!m) return -1;
    a->startup = (int (W32API *)(uint16_t, void *))GetProcAddress(m, "WSAStartup");
    a->socket = (uintptr_t (W32API *)(int, int, int))GetProcAddress(m, "socket");
    a->connect = (int (W32API *)(uintptr_t, const void *, int))GetProcAddress(m, "connect");
    a->send = (int (W32API *)(uintptr_t, const char *, int, int))GetProcAddress(m, "send");
    a->recv = (int (W32API *)(uintptr_t, char *, int, int))GetProcAddress(m, "recv");
    a->close = (int (W32API *)(uintptr_t))GetProcAddress(m, "closesocket");
    a->setopt = (int (W32API *)(uintptr_t, int, int, const char *, int))GetProcAddress(m, "setsockopt");
    a->byname = (void *(W32API *)(const char *))GetProcAddress(m, "gethostbyname");
    a->addr = (uint32_t (W32API *)(const char *))GetProcAddress(m, "inet_addr");
    return a->startup && a->socket && a->connect && a->send && a->recv && a->close && a->setopt && a->byname && a->addr ? 0 : -1;
}
struct hostent_view { char *name; char **aliases; short type, length; char **list; };   /* winsock hostent */
static HRESULT sock_open(struct sock_api *a, const struct wab_ldap_url *u, uintptr_t *out)
{
    uint8_t wsa[400];
    if (a->startup(0x0101, wsa)) return MAPI_E_NETWORK_ERROR;
    uint32_t ip = a->addr(u->host);
    if (ip == 0xffffffffu) {
        struct hostent_view *h = a->byname(u->host);
        if (!h || h->length != 4 || !h->list || !h->list[0]) return MAPI_E_NETWORK_ERROR;
        wab_bytes_copy(&ip, h->list[0], 4);
    }
    uintptr_t s = a->socket(2 /* AF_INET */, 1 /* SOCK_STREAM */, 6 /* IPPROTO_TCP */);
    if (s == (uintptr_t)-1) return MAPI_E_NETWORK_ERROR;
    uint32_t timeout = 15000;
    a->setopt(s, 0xffff /* SOL_SOCKET */, 0x1006 /* SO_RCVTIMEO */, (const char *)&timeout, 4);
    uint8_t sa[16] = {2, 0, (uint8_t)(u->port >> 8), (uint8_t)u->port};
    wab_bytes_copy(sa + 4, &ip, 4);
    if (a->connect(s, sa, 16)) { a->close(s); return MAPI_E_NETWORK_ERROR; }
    *out = s;
    return S_OK;
}
static int sock_all(struct sock_api *a, uintptr_t s, const uint8_t *p, uint32_t n)
{
    while (n) { int k = a->send(s, (const char *)p, (int)n, 0); if (k <= 0) return -1; p += k; n -= (uint32_t)k; }
    return 0;
}
/* One whole LDAPMessage into buf (grown as needed); its size, 0 at end, -1 on error. */
struct inbox { uint8_t *p; uint32_t n, cap; };
static int read_der_len(const uint8_t *p, uint32_t n, uint32_t *head, uint32_t *len)
{
    if (n < 2) return 0;
    uint32_t l = p[1], h = 2;
    if (l & 0x80) { uint32_t k = l & 0x7f; if (!k || k > 3) return -1; if (n < 2 + k) return 0; l = 0; for (uint32_t i = 0; i < k; i++) l = l << 8 | p[2 + i]; h += k; }
    *head = h; *len = l;
    return 1;
}
static int next_message(struct sock_api *a, uintptr_t s, struct inbox *in, uint32_t *size)
{
    for (;;) {
        uint32_t head, len;
        int r = read_der_len(in->p, in->n, &head, &len);
        if (r < 0 || (in->n && in->p[0] != 0x30)) return -1;
        if (r > 0 && head + len > (1u << 20)) return -1;
        if (r > 0 && in->n >= head + len) { *size = head + len; return 1; }
        if (in->n == in->cap) {
            uint32_t cap = in->cap * 2; uint8_t *p = wab_heap(cap);
            if (!p) return -1;
            wab_bytes_copy(p, in->p, in->n); wab_heap_free(in->p); in->p = p; in->cap = cap;
        }
        int k = a->recv(s, (char *)in->p + in->n, (int)(in->cap - in->n), 0);
        if (k <= 0) return -1;
        in->n += (uint32_t)k;
    }
}
static void consume(struct inbox *in, uint32_t size) { for (uint32_t i = size; i < in->n; i++) in->p[i - size] = in->p[i]; in->n -= size; }
static int der_next(const uint8_t *p, uint32_t n, uint32_t *at, uint8_t *tag, const uint8_t **v, uint32_t *len)
{
    uint32_t head, l;
    if (*at >= n || read_der_len(p + *at, n - *at, &head, &l) != 1 || l > n - *at - head) return -1;
    *tag = p[*at]; *v = p + *at + head; *len = l; *at += head + l;
    return 0;
}

/* ---- the search ---- */
static void entry_contact(const uint8_t *op, uint32_t n, struct wab_contact *w)
{
    for (uint32_t i = 0; i < sizeof(*w); i++) ((uint8_t *)w)[i] = 0;
    uint32_t at = 0; uint8_t tag; const uint8_t *v, *attrs; uint32_t len, alen;
    if (der_next(op, n, &at, &tag, &v, &len) || tag != 0x04 || der_next(op, n, &at, &tag, &attrs, &alen) || tag != 0x30) return;
    char name[64], *value = wab_heap(1024);
    if (!value) return;
    for (uint32_t i = 0; i < alen;) {
        const uint8_t *pa, *type, *set; uint32_t pn, tn, sn, j = 0;
        if (der_next(attrs, alen, &i, &tag, &pa, &pn) || tag != 0x30) break;
        if (der_next(pa, pn, &j, &tag, &type, &tn) || tag != 0x04 || der_next(pa, pn, &j, &tag, &set, &sn) || tag != 0x31) break;
        if (tn >= sizeof(name)) continue;
        wab_bytes_copy(name, type, tn); name[tn] = 0;
        for (char *c = name; *c; c++) if (*c == ';') { *c = 0; break; }     /* attribute options */
        for (uint32_t k = 0; k < sn;) {
            const uint8_t *val; uint32_t vn;
            if (der_next(set, sn, &k, &tag, &val, &vn) || tag != 0x04) break;
            if (vn >= 1024) continue;
            wab_bytes_copy(value, val, vn); value[vn] = 0;
            int ok = 1; for (uint32_t c = 0; c < vn; c++) if (!value[c]) ok = 0;
            if (ok) wab_attribute(w, name, value);
        }
    }
    wab_heap_free(value);
}
HRESULT wab_ldap_search(const struct wab_ldap_url *u, const char *base, int scope, const char *filter_text, struct wab_ldap_hits *hits)
{
    hits->count = 0;
    if (!hits->contact && !(hits->contact = wab_heap(WAB_LDAP_HITS * (uint32_t)sizeof(struct wab_contact)))) return MAPI_E_NOT_ENOUGH_MEMORY;
    struct sock_api a;
    if (sock_load(&a)) return MAPI_E_NO_SUPPORT;
    /* the requests: anonymous bind (id 1), the search (id 2), unbind (id 3) */
    struct ber b = {wab_heap(4096), 0, 4096, 0};
    if (!b.p) return MAPI_E_NOT_ENOUGH_MEMORY;
    uint32_t m = b.n; ber_int(&b, 0x02, 1);
    uint32_t op = b.n; ber_int(&b, 0x02, 3); ber_tlv(&b, 0x04, "", 0); ber_tlv(&b, 0x80, "", 0); ber_wrap(&b, op, 0x60);
    ber_wrap(&b, m, 0x30);
    uint32_t bind_n = b.n;
    m = b.n; ber_int(&b, 0x02, 2);
    op = b.n;
    ber_tlv(&b, 0x04, base, slen(base)); ber_int(&b, 0x0a, (uint32_t)scope); ber_int(&b, 0x0a, 0);
    ber_int(&b, 0x02, WAB_LDAP_HITS); ber_int(&b, 0x02, 30); ber_tlv(&b, 0x01, "\0", 1);
    HRESULT hr = filter(&b, filter_text, slen(filter_text), 0) ? MAPI_E_INVALID_PARAMETER : S_OK;
    uint32_t list = b.n;
    for (const char *p = u->attributes; !hr && *p;) {                /* the URL's attribute list, else every attribute */
        const char *e = p; while (*e && *e != ',') e++;
        if (e > p) ber_tlv(&b, 0x04, p, (uint32_t)(e - p));
        p = *e ? e + 1 : e;
    }
    ber_wrap(&b, list, 0x30); ber_wrap(&b, op, 0x63); ber_wrap(&b, m, 0x30);
    uint32_t search_end = b.n;
    m = b.n; ber_int(&b, 0x02, 3); ber_tlv(&b, 0x42, "", 0); ber_wrap(&b, m, 0x30);
    if (!hr && b.bad) hr = MAPI_E_TOO_BIG;
    uintptr_t s = 0;
    if (!hr) hr = sock_open(&a, u, &s);
    struct inbox in = {wab_heap(8192), 0, 8192};
    if (!hr && !in.p) hr = MAPI_E_NOT_ENOUGH_MEMORY;
    if (!hr && sock_all(&a, s, b.p, bind_n)) hr = MAPI_E_NETWORK_ERROR;
    uint32_t size; int phase = 0;
    while (!hr && phase < 2) {
        if (next_message(&a, s, &in, &size) != 1) { hr = MAPI_E_NETWORK_ERROR; break; }
        uint32_t at = 0; uint8_t tag; const uint8_t *msg, *v, *body; uint32_t mn, vn, bn;
        if (der_next(in.p, size, &at, &tag, &msg, &mn) || tag != 0x30) { hr = MAPI_E_NETWORK_ERROR; break; }
        uint32_t k = 0;
        if (der_next(msg, mn, &k, &tag, &v, &vn) || tag != 0x02 || der_next(msg, mn, &k, &tag, &body, &bn)) { hr = MAPI_E_NETWORK_ERROR; break; }
        uint32_t id = 0; for (uint32_t i = 0; i < vn && i < 4; i++) id = id << 8 | v[i];
        if (!phase) {
            uint32_t r = 0; const uint8_t *code; uint32_t cn;
            if (id != 1 || tag != 0x61 || der_next(body, bn, &r, &tag, &code, &cn) || tag != 0x0a || cn != 1 || code[0]) hr = MAPI_E_NO_ACCESS;   /* bind refused */
            else if (sock_all(&a, s, b.p + bind_n, search_end - bind_n)) hr = MAPI_E_NETWORK_ERROR;
            phase = 1;
        } else if (id == 2 && tag == 0x64) {
            if (hits->count < WAB_LDAP_HITS) entry_contact(body, bn, &hits->contact[hits->count++]);
        } else if (id == 2 && tag == 0x65) {
            uint32_t r = 0; const uint8_t *code; uint32_t cn;
            if (der_next(body, bn, &r, &tag, &code, &cn) || tag != 0x0a || cn != 1) hr = MAPI_E_NETWORK_ERROR;
            else if (code[0] && code[0] != 4 /* sizeLimitExceeded keeps what came */ && code[0] != 32 /* noSuchObject: no entry */) hr = MAPI_E_CALL_FAILED;
            phase = 2;
        }
        consume(&in, size);
    }
    if (s) { if (!hr) (void)sock_all(&a, s, b.p + search_end, b.n - search_end); a.close(s); }
    wab_heap_free(in.p); wab_heap_free(b.p);
    return hr;
}
/* Find People against a directory: each filled field as a substring match, all of them together. */
static void escaped(char *out, uint32_t cap, uint32_t *o, const char *v)
{
    static const char HEX[] = "0123456789abcdef";
    for (; *v && *o + 4 < cap; v++) {
        unsigned char c = (unsigned char)*v;
        if (c == '*' || c == '(' || c == ')' || c == '\\' || c < 32) { out[(*o)++] = '\\'; out[(*o)++] = HEX[c >> 4]; out[(*o)++] = HEX[c & 15]; }
        else out[(*o)++] = (char)c;
    }
}
void wab_ldap_find_filter(const char criteria[5][96], char *out, uint32_t cap)
{
    static const char *const attrs[5][4] = {{"cn", "sn", "givenName", 0}, {"mail", 0}, {"street", "l", "st", "postalCode"},
                                            {"telephoneNumber", "mobile", "homePhone", 0}, {"o", "title", "ou", 0}};
    uint32_t o = 0; unsigned filled = 0;
    for (unsigned i = 0; i < 5; i++) filled += criteria[i][0] != 0;
    if (!filled) { wab_bytes_copy(out, "(objectClass=person)", 21); return; }
    if (filled > 1) { out[o++] = '('; out[o++] = '&'; }
    for (unsigned i = 0; i < 5 && o + 64 < cap; i++) {
        if (!criteria[i][0]) continue;
        unsigned n = 0; while (n < 4 && attrs[i][n]) n++;
        if (n > 1) { out[o++] = '('; out[o++] = '|'; }
        for (unsigned k = 0; k < n && o + 64 < cap; k++) {
            uint32_t a = slen(attrs[i][k]);
            out[o++] = '('; wab_bytes_copy(out + o, attrs[i][k], a); o += a; out[o++] = '='; out[o++] = '*';
            escaped(out, cap - 4, &o, criteria[i]); out[o++] = '*'; out[o++] = ')';
        }
        if (n > 1) out[o++] = ')';
    }
    if (filled > 1) out[o++] = ')';
    out[o] = 0;
}
