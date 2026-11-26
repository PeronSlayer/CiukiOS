#include <ciuki/kernel.h>
#include <ciuki/kpages.h>
#include <ciuki/boot_buffers.h>
/* fx-ota netlog core: bounded record queue, RFC 5424 formatting, settings,
 * Ethernet/IPv4/UDP framing and the panic path. No lwIP types; the TCP/IP
 * glue is net/lwip/netlog_udp.c. Producers never allocate, wait or log.
 * Sources and decisions: docs/design/ciukios-update.md ("netlog").
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/netlog.h>
#ifdef NETLOG_HOST
#include <pthread.h>
#include <string.h>
static pthread_mutex_t guard = PTHREAD_MUTEX_INITIALIZER;
static uint32_t lock(void) { pthread_mutex_lock(&guard); return 0; }
static void unlock(uint32_t f) { (void)f; pthread_mutex_unlock(&guard); }
uint32_t netlog_host_now;
void netlog_host_set_seq(uint32_t s);
static uint32_t now_ms(void) { return netlog_host_now; }
#else
#include <ciuki/kernel.h>
#include <ciuki/cpu.h>
static uint32_t lock(void) { return irq_save(); }
static void unlock(uint32_t f) { irq_restore(f); }
/* Called with interrupts off (under lock): a torn 64-bit read is impossible. */
static uint32_t now_ms(void) { return (uint32_t)g_ticks; }
#endif

/* ---- queue: variable-length records in a byte ring, never split ----
 * Entry: u32 seq, u32 uptime_ms, u16 length, u8 kind, u8 app_length, app,
 * text; padded to 4 bytes. Data is [head, tail) or, wrapped,
 * [head, wrap) + [0, tail). A full queue drops its oldest entry. */
#define HDR 12u
struct ring { uint8_t *buf; uint32_t cap, head, tail, wrap, count, bytes; bool wrapped; };
static uint8_t early_static[4096] __attribute__((aligned(4)));
static uint8_t *early=early_static;
static unsigned early_capacity=sizeof(early_static);
static struct ring q = { early_static, sizeof(early_static), 0, 0, sizeof(early_static), 0, 0, false };
enum { UNDECIDED, ENABLED, DISABLED };
static volatile uint8_t state;
static volatile bool in_lock; /* the panic path must not walk a half-updated ring */
static struct netlog_config config;
static struct netlog_stats stats;
static uint32_t next_seq = 1;
static struct netlog_route route;
static char boot_id[17];
static char identity[NETLOG_ID_MAX + 1], base[NETLOG_ID_MAX + 1];
static uint32_t boots;
static struct { uint32_t seq, ms; uint16_t length; char text[NETLOG_PANIC_SLOT_BYTES]; } panic_slots[NETLOG_PANIC_SLOTS];
static unsigned panic_count;

static void copy(void *d, const void *s, size_t n) { uint8_t *a = d; const uint8_t *b = s; while (n--) *a++ = *b++; }
static void wr16(uint8_t *p, unsigned v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void wr32(uint8_t *p, uint32_t v) { for (unsigned i = 0; i < 4; i++) p[i] = (uint8_t)(v >> (8 * i)); }
static unsigned rd16(const uint8_t *p) { return p[0] | (unsigned)p[1] << 8; }
static uint32_t rd32(const uint8_t *p) { return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static uint32_t entry_size(unsigned app, unsigned length) { return (HDR + app + length + 3u) & ~3u; }
static uint32_t entry_at(const struct ring *r, uint32_t at) { return entry_size(r->buf[at + 11], rd16(r->buf + at + 8)); }
static uint32_t take_seq(void)
{
    uint32_t s = next_seq;
    next_seq = next_seq >= NETLOG_SEQ_MAX ? 1 : next_seq + 1;
    return s;
}
static void ring_empty(struct ring *r) { r->head = r->tail = r->count = r->bytes = 0; r->wrap = r->cap; r->wrapped = false; }
/* Lock held. */
static void remove_oldest(struct ring *r, bool lost)
{
    if (!r->count) return;
    uint32_t size = entry_at(r, r->head);
    if (lost) { stats.dropped++; stats.dropped_bytes += rd16(r->buf + r->head + 8); }
    r->head += size; r->count--; r->bytes -= size;
    if (!r->count) { ring_empty(r); return; }
    if (r->wrapped && r->head == r->wrap) { r->head = 0; r->wrap = r->cap; r->wrapped = false; }
}
/* Lock held: the offset of `size` free bytes, dropping the oldest entries. */
static uint32_t reserve(struct ring *r, uint32_t size)
{
    for (;;) {
        if (!r->count) ring_empty(r);
        if (!r->wrapped) {
            if (r->cap - r->tail >= size) { uint32_t at = r->tail; r->tail += size; return at; }
            if (r->head >= size) { r->wrap = r->tail; r->wrapped = true; r->tail = size; return 0; }
        } else if (r->head - r->tail >= size) { uint32_t at = r->tail; r->tail += size; return at; }
        remove_oldest(r, true);
    }
}
static void put_entry(struct ring *r, uint32_t seq, uint32_t ms, unsigned kind, const char *app, unsigned app_length,
                      const char *text, unsigned length)
{
    uint32_t size = entry_size(app_length, length);
    uint32_t at = reserve(r, size);
    uint8_t *p = r->buf + at;
    wr32(p, seq); wr32(p + 4, ms); wr16(p + 8, length); p[10] = (uint8_t)kind; p[11] = (uint8_t)app_length;
    copy(p + HDR, app, app_length); copy(p + HDR + app_length, text, length);
    r->count++; r->bytes += size;
}
static void read_entry(const struct ring *r, uint32_t at, struct netlog_record *out)
{
    const uint8_t *p = r->buf + at;
    unsigned app = p[11];
    out->seq = rd32(p); out->uptime_ms = rd32(p + 4); out->length = (uint16_t)rd16(p + 8); out->kind = p[10];
    copy(out->app, p + HDR, app); out->app[app] = 0;
    copy(out->text, p + HDR + app, out->length);
}

/* ---- identity sniffing ---- */
static bool starts(const char *s, size_t n, const char *p)
{
    size_t i = 0;
    for (; p[i]; i++) if (i >= n || s[i] != p[i]) return false;
    return true;
}
static bool value_char(char c)
{ return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '.' || c == '_' || c == '-'; }
/* " key=" anywhere in the line: copies its value (value characters only). */
static bool token(const char *s, size_t n, const char *key, char *out, size_t cap)
{
    size_t k = 0; while (key[k]) k++;
    for (size_t i = 0; i + k <= n; i++) {
        if ((i && s[i - 1] != ' ') || !starts(s + i, n - i, key)) continue;
        size_t o = 0;
        for (size_t j = i + k; j < n && o + 1 < cap && value_char(s[j]); j++) out[o++] = s[j];
        out[o] = 0;
        return o != 0;
    }
    return false;
}
/* Lock held. */
static void sniff(const char *s, size_t n)
{
    if (starts(s, n, "[update] identity=")) {
        char v[NETLOG_ID_MAX + 1];
        if (token(s, n, "identity=", v, sizeof(v))) copy(identity, v, sizeof(v));
        if (token(s, n, "base=", v, sizeof(v))) copy(base, v, sizeof(v));
    } else if (starts(s, n, "[bootstat] bound ")) {
        char v[12]; uint32_t b = 0;
        if (token(s, n, "boot=", v, sizeof(v))) {
            for (unsigned i = 0; v[i] >= '0' && v[i] <= '9' && b < 100000000u; i++) b = b * 10 + (uint32_t)(v[i] - '0');
            boots = b;
        }
    }
}

/* ---- producers ---- */
static void enqueue(unsigned kind, const char *app, const char *text, size_t length, bool kernel_line)
{
    unsigned app_length = 0; while (app[app_length] && app_length < NETLOG_APP_MAX) app_length++;
    uint32_t f = lock();
    if (state == DISABLED) { unlock(f); return; }
    in_lock = true;
    if (kernel_line) sniff(text, length);
    put_entry(&q, take_seq(), now_ms(), kind, app, app_length, text, (unsigned)length);
    stats.captured++;
    in_lock = false;
    unlock(f);
}
/* One record per line; a line above NETLOG_RECORD_MAX continues in the next. */
static void emit_lines(unsigned kind, const char *app, const char *s, size_t n, bool kernel_line)
{
    while (n) {
        size_t line = 0; while (line < n && s[line] != '\n') line++;
        size_t take = line;
        if (take && s[take - 1] == '\r') take--;
        for (const char *p = s; take;) {
            size_t piece = take > NETLOG_RECORD_MAX ? NETLOG_RECORD_MAX : take;
            enqueue(kind, app, p, piece, kernel_line && p == s);
            p += piece; take -= piece;
        }
        size_t used = line < n ? line + 1 : line;
        s += used; n -= used;
    }
}
void netlog_capture(const char *s, size_t n, bool periodic, bool verbose)
{
    if (!s || !n || state == DISABLED) return;
    emit_lines(verbose ? NETLOG_DIAG : periodic ? NETLOG_RING : NETLOG_BOOT, "kernel", s, n, true);
}
void netlog_system_log(const char *name, const void *data, size_t n)
{
    /* M6: POLICY_SECRET contents only to an explicit unicast collector. */
    if (!name || !data || !n || state != ENABLED || config.mode != NETLOG_UNICAST ||
        !(config.flags & NETLOG_CF_SYSTEM_LOGS)) return;
    char app[NETLOG_APP_MAX + 1]; unsigned a = 0;
    for (; name[a] && name[a] != '.' && a < NETLOG_APP_MAX; a++) app[a] = value_char(name[a]) ? name[a] : '_';
    app[a] = 0;
    emit_lines(NETLOG_SYSLOG, a ? app : "syslog", data, n, false);
}
void netlog_panic_record(const char *s, size_t n)
{
    if (!s || state != ENABLED || panic_count >= NETLOG_PANIC_SLOTS) return;
    while (n && (s[n - 1] == '\n' || s[n - 1] == '\r')) n--;
    if (n > NETLOG_PANIC_SLOT_BYTES) n = NETLOG_PANIC_SLOT_BYTES;
    unsigned i = panic_count++;
    copy(panic_slots[i].text, s, n); panic_slots[i].length = (uint16_t)n;
    /* No lock: interrupts are off on the panic path and next_seq may be
     * mid-update only if the panic interrupted take_seq itself. */
    panic_slots[i].seq = take_seq(); panic_slots[i].ms = now_ms();
}

/* ---- configuration ---- */
static bool ipv4(const char *s, size_t n, uint32_t *out, size_t *used)
{
    uint8_t b[4]; size_t i = 0;
    for (unsigned part = 0; part < 4; part++) {
        unsigned v = 0, digits = 0;
        while (i < n && s[i] >= '0' && s[i] <= '9') { if (++digits > 3) return false; v = v * 10 + (unsigned)(s[i++] - '0'); }
        if (!digits || v > 255) return false;
        b[part] = (uint8_t)v;
        if (part < 3) { if (i >= n || s[i] != '.') return false; i++; }
    }
    copy(out, b, 4); *used = i;
    return netlog_lan_address(*out);
}
bool netlog_lan_address(uint32_t address)
{
    uint8_t b[4]; copy(b, &address, 4);
    return b[0] == 10 || (b[0] == 172 && (b[1] & 0xf0) == 16) || (b[0] == 192 && b[1] == 168) ||
           (b[0] == 169 && b[1] == 254);
}
static bool number(const char *s, size_t n, uint32_t max, uint32_t *out)
{
    uint32_t v = 0;
    if (!n || n > 5) return false;
    for (size_t i = 0; i < n; i++) { if (s[i] < '0' || s[i] > '9') return false; v = v * 10 + (uint32_t)(s[i] - '0'); }
    if (!v || v > max) return false;
    *out = v; return true;
}
static bool same(const char *s, size_t n, const char *word)
{ size_t i = 0; for (; word[i]; i++) if (i >= n || s[i] != word[i]) return false; return i == n; }
/* "a.b.c.d[:port]" or "broadcast[:port]". */
static bool collector(const char *s, size_t n, struct netlog_config *c, bool with_port)
{
    size_t used = 0;
    if (n >= 9 && starts(s, n, "broadcast")) { c->mode = NETLOG_BROADCAST; c->address = 0xffffffffu; used = 9; }
    else if (ipv4(s, n, &c->address, &used)) c->mode = NETLOG_UNICAST;
    else return false;
    if (used == n) return true;
    uint32_t port;
    if (!with_port || s[used] != ':' || !number(s + used + 1, n - used - 1, 65535, &port)) return false;
    c->port = (uint16_t)port; return true;
}
int netlog_parse_settings(const char *text, size_t n, struct netlog_config *out)
{
    if (!text || !out || n > NETLOG_SETTINGS_BYTES) return -1;
    struct netlog_config c = { NETLOG_OFF, NETLOG_DEFAULT_PORT, 0, 0 };
    unsigned seen = 0; int enabled = 1; bool target = false;
    for (size_t at = 0; at < n;) {
        size_t end = at; while (end < n && text[end] != '\n') end++;
        size_t a = at, b = end; at = end < n ? end + 1 : end;
        while (a < b && (text[a] == ' ' || text[a] == '\t')) a++;
        while (b > a && (text[b - 1] == ' ' || text[b - 1] == '\t' || text[b - 1] == '\r')) b--;
        if (a == b || text[a] == '#' || text[a] == ';') continue;
        size_t eq = a; while (eq < b && text[eq] != '=') eq++;
        if (eq == b) return -1;
        const char *key = text + a, *value = text + eq + 1; size_t kn = eq - a, vn = b - eq - 1;
        unsigned bit; uint32_t v;
        if (same(key, kn, "enabled")) {
            bit = 1; if (vn != 1 || (value[0] != '0' && value[0] != '1')) return -1;
            enabled = value[0] - '0';
        } else if (same(key, kn, "collector")) {
            bit = 2; if (!collector(value, vn, &c, false)) return -1;
            target = true;
        } else if (same(key, kn, "port")) {
            bit = 4; if (!number(value, vn, 65535, &v)) return -1;
            c.port = (uint16_t)v;
        } else return -1;
        if (seen & bit) return -1;
        seen |= bit;
    }
    if (enabled && !target) return -1;
    if (!enabled) c.mode = NETLOG_OFF;
    *out = c; return 0;
}
int netlog_parse_boot_option(const char *s, size_t n, struct netlog_config *out)
{
    if (!s || !out) return 0;
    int found = 0; bool off = false;
    struct netlog_config c = { NETLOG_OFF, NETLOG_DEFAULT_PORT, 0, 0 };
    /* The loader's token rules: separators are control bytes and space. */
    for (size_t i = 0; i < n && s[i];) {
        while (i < n && s[i] && (unsigned char)s[i] <= 32) i++;
        size_t start = i;
        while (i < n && s[i] && (unsigned char)s[i] > 32) i++;
        if (!starts(s + start, i - start, "netlog=")) continue;
        const char *v = s + start + 7; size_t vn = i - start - 7;
        if (same(v, vn, "0")) { off = true; found = 1; continue; }
        struct netlog_config t = { NETLOG_OFF, NETLOG_DEFAULT_PORT, 0, 0 };
        if (!collector(v, vn, &t, true)) return -1;
        c = t; found = 1;
    }
    if (off) c = (struct netlog_config){ NETLOG_OFF, NETLOG_DEFAULT_PORT, 0, 0 };
    if (found) *out = c;
    return found;
}
int netlog_reserve(void)
{
    if (early!=early_static) return 0;
    uint8_t *storage=kpages_alloc(NETLOG_EARLY_BYTES);
    if (!storage) return -ENOMEM;
    if (q.buf==early_static) {
        uint32_t at=0,from=q.head;
        for (unsigned i=0;i<q.count;i++) {
            uint32_t n=entry_at(&q,from);
            copy(storage+at,q.buf+from,n);at+=n;from+=n;
            if (q.wrapped && from==q.wrap) from=0;
        }
        q.buf=storage;q.cap=NETLOG_EARLY_BYTES;q.head=0;q.tail=at;
        q.wrap=q.cap;q.wrapped=false;
    }
    early=storage;early_capacity=NETLOG_EARLY_BYTES;
    return 0;
}
int netlog_configure(const struct netlog_config *c, void *memory, size_t bytes)
{
    int refused = !c || c->mode == NETLOG_OFF ? NETLOG_ACCEPTED :
        c->mode == NETLOG_BROADCAST && !(c->flags & NETLOG_CF_QEMU) ? NETLOG_REFUSED_BROADCAST :
        c->mode == NETLOG_UNICAST && !netlog_lan_address(c->address) ? NETLOG_REFUSED_ADDRESS : NETLOG_ACCEPTED;
    uint32_t f = lock();
    in_lock = true;
    if (refused || !c || c->mode == NETLOG_OFF || !c->port) {
        state = DISABLED; config = (struct netlog_config){0};
        q.buf = early; q.cap = early_capacity; ring_empty(&q);
    } else {
        config = *c; state = ENABLED;
        if (memory && bytes >= q.cap && bytes <= 0x7fffffffu && !((uintptr_t)memory & 3)) {
            /* Oldest first into the new buffer, which starts unwrapped. */
            uint8_t *to = memory; uint32_t at = 0, from = q.head;
            for (uint32_t i = 0; i < q.count; i++) {
                uint32_t size = entry_at(&q, from);
                copy(to + at, q.buf + from, size); at += size; from += size;
                if (q.wrapped && from == q.wrap) from = 0;
            }
            uint32_t count = q.count;
            q.buf = to; q.cap = (uint32_t)bytes; ring_empty(&q);
            q.count = count; q.bytes = at; q.tail = at;
        }
    }
    in_lock = false;
    unlock(f);
    return refused;
}
bool netlog_config_get(struct netlog_config *out)
{
    uint32_t f = lock(); bool on = state == ENABLED; if (out) *out = config; unlock(f); return on;
}
bool netlog_decided(void) { return state != UNDECIDED; }

/* ---- consumer ---- */
bool netlog_peek(struct netlog_record *out)
{
    uint32_t f = lock();
    bool any = state == ENABLED && q.count;
    if (any) read_entry(&q, q.head, out);
    unlock(f); return any;
}
void netlog_commit(uint32_t seq)
{
    uint32_t f = lock();
    in_lock = true;
    if (q.count && rd32(q.buf + q.head) == seq) remove_oldest(&q, false);
    in_lock = false;
    unlock(f);
}
uint32_t netlog_next_seq(void) { uint32_t f = lock(); uint32_t s = take_seq(); unlock(f); return s; }
void netlog_note_sent(size_t bytes) { uint32_t f = lock(); stats.sent++; stats.bytes_sent += bytes; unlock(f); }
void netlog_note_error(void) { uint32_t f = lock(); stats.errors++; unlock(f); }
void netlog_snapshot(struct netlog_stats *out)
{
    uint32_t f = lock();
    *out = stats; out->queued = q.count; out->queued_bytes = q.bytes; out->capacity = q.cap;
    out->enabled = state == ENABLED; out->decided = state != UNDECIDED; out->route = route.valid;
    unlock(f);
}
void netlog_set_route(const struct netlog_route *r) { uint32_t f = lock(); route = *r; unlock(f); }
void netlog_get_route(struct netlog_route *r) { uint32_t f = lock(); *r = route; unlock(f); }
void netlog_set_boot_id(const char *id)
{
    uint32_t f = lock(); unsigned i = 0;
    for (; id && id[i] && i < 16; i++) boot_id[i] = value_char(id[i]) ? id[i] : '_';
    boot_id[i] = 0; unlock(f);
}
const char *netlog_boot_id(void) { return boot_id[0] ? boot_id : "-"; }
void netlog_identity(char id[NETLOG_ID_MAX + 1], char b[NETLOG_ID_MAX + 1], uint32_t *n)
{
    uint32_t f = lock();
    if (id) copy(id, identity, NETLOG_ID_MAX + 1);
    if (b) copy(b, base, NETLOG_ID_MAX + 1);
    if (n) *n = boots;
    unlock(f);
}

/* ---- RFC 5424 ---- */
struct out { char *p; size_t at, cap; bool full; };
static void put(struct out *o, char c) { if (o->at + 1 < o->cap) o->p[o->at++] = c; else o->full = true; }
static void puts_(struct out *o, const char *s) { while (*s) put(o, *s++); }
static void putu(struct out *o, uint64_t v, unsigned width)
{
    char t[20]; unsigned n = 0;
    do { t[n++] = (char)('0' + v % 10); v /= 10; } while (v);
    while (n < width) t[n++] = '0';
    while (n) put(o, t[--n]);
}
/* PRINTUSASCII (33..126), at most `max`; NILVALUE when empty. */
static void field(struct out *o, const char *s, unsigned max)
{
    unsigned n = 0;
    for (; s && s[n] && n < max; n++) put(o, s[n] > 32 && s[n] < 127 ? s[n] : '_');
    if (!n) put(o, '-');
}
/* RFC 3339 UTC with milliseconds (H. Hinnant's days-to-civil algorithm). */
static void timestamp(struct out *o, int64_t ms)
{
    int64_t seconds = ms / 1000, days = seconds / 86400, rest = seconds % 86400;
    int64_t z = days + 719468, era = (z >= 0 ? z : z - 146096) / 146097;
    unsigned doe = (unsigned)(z - era * 146097);
    unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    int64_t y = (int64_t)yoe + era * 400;
    unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100), mp = (5 * doy + 2) / 153;
    unsigned d = doy - (153 * mp + 2) / 5 + 1, m = mp < 10 ? mp + 3 : mp - 9;
    if (m <= 2) y++;
    putu(o, (uint64_t)y, 4); put(o, '-'); putu(o, m, 2); put(o, '-'); putu(o, d, 2); put(o, 'T');
    putu(o, (uint64_t)(rest / 3600), 2); put(o, ':'); putu(o, (uint64_t)(rest / 60 % 60), 2); put(o, ':');
    putu(o, (uint64_t)(rest % 60), 2); put(o, '.'); putu(o, (uint64_t)(ms % 1000), 3); put(o, 'Z');
}
size_t netlog_format(char *buffer, size_t cap, const struct netlog_origin *origin, const struct netlog_record *r)
{
    static const struct { uint8_t facility, severity; const char *msgid; } kinds[] = {
        [NETLOG_BOOT] = {0, 6, "klog"}, [NETLOG_RING] = {0, 6, "ring"}, [NETLOG_DIAG] = {0, 7, "diag"},
        [NETLOG_SYSLOG] = {3, 6, "syslog"}, [NETLOG_PREVBOOT] = {0, 5, "prevboot"},
        [NETLOG_PANIC] = {0, 0, "panic"}, [NETLOG_HELLO] = {5, 5, "hello"},
    };
    if (!buffer || !cap || !r || r->kind > NETLOG_HELLO) return 0;
    struct out o = { buffer, 0, cap > NETLOG_DATAGRAM_MAX + 1 ? NETLOG_DATAGRAM_MAX + 1 : cap, false };
    put(&o, '<'); putu(&o, kinds[r->kind].facility * 8u + kinds[r->kind].severity, 1); puts_(&o, ">1 ");
    int64_t base_ms = origin ? origin->utc_ms_base : -1;
    if (base_ms > 0 && r->kind != NETLOG_PREVBOOT) timestamp(&o, base_ms + r->uptime_ms); else put(&o, '-');
    put(&o, ' '); field(&o, origin ? origin->hostname : 0, 255);
    put(&o, ' '); field(&o, r->app, 48);
    put(&o, ' '); field(&o, origin ? origin->procid : 0, 128);
    put(&o, ' '); puts_(&o, kinds[r->kind].msgid);
    puts_(&o, " [meta sequenceId=\""); putu(&o, r->seq, 1);
    puts_(&o, "\" sysUpTime=\""); putu(&o, r->uptime_ms / 10u, 1); puts_(&o, "\"]");
    if (r->length) {
        put(&o, ' ');
        /* MSG-ANY octets; control bytes would break the receiver's lines. */
        for (unsigned i = 0; i < r->length; i++) {
            unsigned char c = (unsigned char)r->text[i];
            put(&o, c == '\t' ? ' ' : c < 32 || c == 127 ? '?' : (char)c);
        }
    }
    if (o.full) return 0;
    buffer[o.at] = 0;
    return o.at;
}

/* ---- Ethernet II, IPv4 (RFC 791) and UDP (RFC 768) for the panic path ---- */
static uint32_t sum16(uint32_t sum, const uint8_t *p, size_t n)
{
    for (size_t i = 0; i + 1 < n; i += 2) sum += (uint32_t)p[i] << 8 | p[i + 1];
    if (n & 1) sum += (uint32_t)p[n - 1] << 8;
    return sum;
}
static uint16_t fold(uint32_t sum) { while (sum >> 16) sum = (sum & 0xffff) + (sum >> 16); return (uint16_t)~sum; }
static void be16(uint8_t *p, unsigned v) { p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)v; }
size_t netlog_build_frame(uint8_t *f, size_t cap, const struct netlog_route *r, uint16_t ip_id, const void *payload, size_t n)
{
    size_t total = 14 + 20 + 8 + n;
    if (!f || !r || n > NETLOG_DATAGRAM_MAX || total > cap) return 0;
    copy(f, r->dst_mac, 6); copy(f + 6, r->src_mac, 6); be16(f + 12, 0x0800);
    uint8_t *ip = f + 14, *udp = ip + 20;
    ip[0] = 0x45; ip[1] = 0; be16(ip + 2, (unsigned)(20 + 8 + n)); be16(ip + 4, ip_id);
    be16(ip + 6, 0x4000); ip[8] = 64; ip[9] = 17; ip[10] = ip[11] = 0;
    copy(ip + 12, &r->src_ip, 4); copy(ip + 16, &r->dst_ip, 4);
    be16(ip + 10, fold(sum16(0, ip, 20)));
    be16(udp, r->src_port); be16(udp + 2, r->dst_port); be16(udp + 4, (unsigned)(8 + n)); udp[6] = udp[7] = 0;
    copy(udp + 8, payload, n);
    /* RFC 5426 3.6: senders do not disable UDP checksums. */
    uint8_t pseudo[12]; copy(pseudo, ip + 12, 8); pseudo[8] = 0; pseudo[9] = 17; be16(pseudo + 10, (unsigned)(8 + n));
    uint16_t c = fold(sum16(sum16(0, pseudo, 12), udp, 8 + n));
    be16(udp + 6, c ? c : 0xffff);
    if (total < 60) { for (size_t i = total; i < 60; i++) f[i] = 0; total = 60; }
    return total;
}

/* ---- panic: netconsole-style polled transmit, interrupts off ---- */
#pragma weak netif_emergency_transmit
static void panic_send(const struct netlog_route *r, const struct netlog_origin *o, const struct netlog_record *rec,
                       unsigned *failures)
{
    static char message[NETLOG_DATAGRAM_MAX + 1];
    static uint8_t frame[14 + 20 + 8 + NETLOG_DATAGRAM_MAX];
    static uint16_t ip_id = 0xc000;
    if (*failures >= 3) return;
    size_t n = netlog_format(message, sizeof(message), o, rec);
    size_t bytes = n ? netlog_build_frame(frame, sizeof(frame), r, ip_id++, message, n) : 0;
    if (bytes && !netif_emergency_transmit(r->index, frame, (unsigned)bytes)) { stats.sent++; stats.bytes_sent += n; *failures = 0; }
    else { stats.errors++; ++*failures; }
}
/* fx-hangdiag2: one guard for both polled senders (this flush and
 * netlog_emergency_drain): neither re-enters the queue or the NIC's polled
 * transmit while the other runs (a lockup report inside a panic flush). */
static volatile bool emergency_sending;
void netlog_panic_flush(void)
{
    static struct netlog_record rec;
    if (emergency_sending || state != ENABLED || !netif_emergency_transmit || !route.valid) return;
    emergency_sending = true;
    struct netlog_route r = route;
    struct netlog_origin o = { r.hostname, netlog_boot_id(), r.utc_ms_base };
    unsigned failures = 0;
    /* A producer interrupted inside the queue leaves it inconsistent: then
     * only the panic records go out. */
    if (!in_lock) {
        while (q.count > NETLOG_PANIC_BACKLOG) remove_oldest(&q, true);
        while (q.count && failures < 3) {
            read_entry(&q, q.head, &rec);
            panic_send(&r, &o, &rec, &failures);
            remove_oldest(&q, false);
        }
    }
    for (unsigned i = 0; i < panic_count && i < NETLOG_PANIC_SLOTS; i++) {
        rec.seq = panic_slots[i].seq; rec.uptime_ms = panic_slots[i].ms; rec.kind = NETLOG_PANIC;
        rec.length = panic_slots[i].length; copy(rec.app, "kernel", 7); copy(rec.text, panic_slots[i].text, rec.length);
        panic_send(&r, &o, &rec, &failures);
    }
    panic_count = 0;
    emergency_sending = false;
}
/* fx-hangdiag: a lockup detector's push (core/hangdiag.c). The scheduler is
 * stalled (the TCP/IP core thread cannot run) or interrupts are off for
 * good, so the queue is sent oldest first by the panic path's polled
 * transmit and consumed as netlog_commit would; nothing older is dropped.
 * A record that could not be sent stays queued for the core thread. A
 * producer interrupted inside the ring (in_lock) leaves it untouched. The
 * core thread may send a record it had peeked once more (same sequenceId);
 * the collector sees a duplicate, never a gap. Interrupts off; no wait. */
unsigned netlog_emergency_drain(unsigned max)
{
    static struct netlog_record rec;
    if (emergency_sending || state != ENABLED || !netif_emergency_transmit || !route.valid || in_lock) return 0;
    emergency_sending = true;
    struct netlog_route r = route;
    struct netlog_origin o = { r.hostname, netlog_boot_id(), r.utc_ms_base };
    unsigned failures = 0, sent = 0;
    while (q.count && sent < max) {
        read_entry(&q, q.head, &rec);
        panic_send(&r, &o, &rec, &failures);
        if (failures) break;
        remove_oldest(&q, false);
        sent++;
    }
    emergency_sending = false;
    return sent;
}

#ifdef NETLOG_HOST
void netlog_host_set_seq(uint32_t s) { uint32_t f = lock(); next_seq = s; unlock(f); }
#endif
void netlog_reset(void)
{
    uint32_t f = lock();
    state = UNDECIDED; in_lock = false; config = (struct netlog_config){0};
    stats = (struct netlog_stats){0}; next_seq = 1; route = (struct netlog_route){0};
    boot_id[0] = identity[0] = base[0] = 0; boots = 0; panic_count = 0;
    q.buf = early; q.cap = early_capacity; ring_empty(&q);
    unlock(f);
}
