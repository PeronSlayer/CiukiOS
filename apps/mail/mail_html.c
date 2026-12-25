/* SPDX-License-Identifier: MIT
 * fx-mail round 2: the hosted NetSurf view of HTML messages (mail_html.h).
 * The desktop side follows sdk/win32/help/help_browser.c (the HTML Help
 * host of the same child protocol): CREATE_WINDOW/RESIZE map the child's
 * surface and are answered with RESULT, DAMAGE/PRESENT repaint, cursor and
 * title requests are acknowledged, clipboard requests are declined. */
#include "mail_html.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

/* ---- the message's resources ---- */
static int unhex(int c) { return c >= '0' && c <= '9' ? c - '0' : (c | 32) >= 'a' && (c | 32) <= 'f' ? (c | 32) - 'a' + 10 : -1; }
/* fx-mail round 4 (lead decision D12): the message is always shown at its own
 * thismessage: URI, never at the address its Content-Location names, so the
 * view never treats it as that site's page; the location only resolves the
 * message's relative references (mail_html_base) to its own parts. */
void mail_html_document(const struct mime_part *parts, int count, int html, unsigned serial, char *out, size_t cap)
{
    (void)parts; (void)count; (void)html;
    snprintf(out, cap, MIME_THISMESSAGE "ciuki-mail-%u", serial);   /* l10n-ignore: internal URI */
}
void mail_html_base(const struct mime_part *parts, int count, int html, char *out, size_t cap)
{
    if (!cap) return;
    out[0] = 0;
    if (html >= 0 && html < count && parts[html].location[0] && strncasecmp(parts[html].location, "cid:", 4))
        snprintf(out, cap, "%s", parts[html].location);
}
int mail_html_resource(const char *message, size_t length, const struct mime_part *parts, int count, const char *document,
                       const char *url, char **data, size_t *bytes, char *mime, size_t cap)
{
    (void)length;
    *data = NULL; *bytes = 0; if (cap) mime[0] = 0;
    int index = -1;
    int html = mime_html_part(parts, count);
    if (!strncasecmp(url, "mid:", 4) || (document && document[0] && mime_same_uri(url, document))) index = html;
    else if (!strncasecmp(url, "cid:", 4)) {                     /* RFC 2392: the URL is the %-encoded Content-ID */
        char id[128]; size_t o = 0;
        for (const char *p = url + 4; *p && *p != '#' && o + 1 < sizeof(id); p++) {
            int hi, lo;
            if (*p == '%' && (hi = unhex(p[1])) >= 0 && (lo = unhex(p[2])) >= 0) { id[o++] = (char)(hi << 4 | lo); p += 2; }
            else id[o++] = *p;
        }
        id[o] = 0;
        for (int i = 0; id[0] && index < 0 && i < count; i++) if (!strcmp(parts[i].cid, id)) index = i;
        for (int i = 0; id[0] && index < 0 && i < count; i++) if (!strcasecmp(parts[i].cid, id)) index = i;
    } else {                                                     /* round 3, RFC 2557 8.2 (8.3: never a cid: location) */
        /* Round 4 (D12): the HTML body is served only at the document URI, never at its own location. */
        for (int i = 0; index < 0 && i < count; i++)
            if (i != html && parts[i].location[0] && !parts[i].inherited && strncasecmp(parts[i].location, "cid:", 4) && !strcmp(parts[i].location, url)) index = i;
        for (int i = 0; index < 0 && i < count; i++)
            if (i != html && parts[i].location[0] && !parts[i].inherited && strncasecmp(parts[i].location, "cid:", 4) && mime_same_uri(parts[i].location, url)) index = i;
    }
    if (index < 0 || index >= count) return -ENOENT;
    const struct mime_part *p = &parts[index];
    int e = mime_decode(message, p, data, bytes); if (e) return e;
    /* mime_decode gives text parts as UTF-8 (charset.c); other parts keep their bytes. */
    int text = !strncmp(p->type, "text/", 5) && !p->attachment;
    snprintf(mime, cap, text ? "%s; charset=utf-8" : "%s", p->type);   /* l10n-ignore: MIME type */
    return 0;
}

/* ---- channel plumbing ---- */
static void close_fds(struct mail_html *h, const struct ciuki_message *m)
{ for (unsigned i = 0; i < m->fd_count && i < CIUKI_MESSAGE_FD_MAX; i++) h->ops->close(m->fds[i]); }
static void flush(struct mail_html *h)
{
    while (h->count && h->channel >= 0) {
        if (h->ops->send(h->channel, &h->outgoing[h->head], 1)) return;   /* EAGAIN keeps it; a dead child is seen by recv */
        close_fds(h, &h->outgoing[h->head]);
        h->head = (h->head + 1) % MAIL_HTML_QUEUE; h->count--;
    }
}
static int queue(struct mail_html *h, const struct ciuki_message *m)
{
    flush(h);
    if (h->count == MAIL_HTML_QUEUE || h->channel < 0) { close_fds(h, m); return -EAGAIN; }
    h->outgoing[(h->head + h->count) % MAIL_HTML_QUEUE] = *m; h->count++;
    flush(h); return 0;
}
static void packet(struct mail_html *h, unsigned op, const void *payload, unsigned bytes, uint32_t request)
{
    struct ciuki_message m;
    desk_v3_message(&m, op, bytes, request, 1, 1);               /* the child's window 1, generation 1 */
    if (bytes) memcpy(m.data + 16, payload, bytes);
    (void)queue(h, &m);
}
static void result(struct mail_html *h, const struct desk_packet *p, int status)
{ uint8_t data[8]; desk_put32(data, p->opcode); desk_put32(data + 4, (uint32_t)status); packet(h, DESK_V3_RESULT, data, 8, p->request); }
static int send_text(struct mail_html *h, unsigned op, const char *text)
{
    size_t total = strlen(text) + 1;
    if (total > CIUKI_HELP_URL_MAX || (total + 235) / 236 > MAIL_HTML_QUEUE - h->count) return -E2BIG;
    uint32_t token = ++h->request; if (!token) token = ++h->request;
    for (size_t offset = 0; offset < total;) {
        struct ciuki_message m; size_t n = total - offset; if (n > 236) n = 236;
        ciuki_help_message(&m, op, token); ciuki_wh_put32(m.data + 12, (uint32_t)total); ciuki_wh_put32(m.data + 16, (uint32_t)offset);
        memcpy(m.data + 20, text + offset, n); m.length += (uint32_t)n;
        int e = queue(h, &m); if (e) return e;
        offset += n;
    }
    return 0;
}
static void drop_surface(struct mail_html *h)
{
    if (h->pixels) h->ops->unmap(h->pixels, h->geometry.allocation_bytes);
    if (h->surface >= 0) h->ops->close(h->surface);
    h->pixels = NULL; h->surface = -1; h->ready = 0;
}

/* ---- lifetime ---- */
int mail_html_running(const struct mail_html *h) { return h->ops && h->pid > 0 && h->channel >= 0; }
/* fx-resize round 2 (review F3): the view follows the preview pane up to the hosted NetSurf's embedded limit
 * (sdk/netsurf/port/help_embed.h CIUKI_HELP_VIEW_MAX, the desktop's surface dimension limit). It was 1024x768, so
 * a Mail window maximised at 1280x1024 left the pane's right part unpainted and resent the size on every layout. */
unsigned mail_html_limit(unsigned n) { return n > CIUKI_SURFACE_DIMENSION_MAX ? CIUKI_SURFACE_DIMENSION_MAX : n; }
int mail_html_start(struct mail_html *h, const struct mail_html_ops *ops, unsigned w, unsigned height)
{
    memset(h, 0, sizeof(*h)); h->channel = h->store = h->surface = -1; h->pid = -1;
    if (!ops || !w || !height) return -EINVAL;
    h->ops = ops; h->width = mail_html_limit(w); h->height = mail_html_limit(height);
    int channels[2] = {-1, -1}, stores[2] = {-1, -1};
    if (ops->pair(channels) || ops->pair(stores)) {
        int e = errno ? -errno : -EIO;
        for (int i = 0; i < 2; i++) { if (channels[i] >= 0) ops->close(channels[i]); if (stores[i] >= 0) ops->close(stores[i]); }
        return e;
    }
    int pid = ops->start(ops->ctx, channels[1], stores[1], h->width, h->height);
    ops->close(channels[1]); ops->close(stores[1]);
    if (pid <= 0) { ops->close(channels[0]); ops->close(stores[0]); return pid < 0 ? pid : -EIO; }
    h->pid = pid; h->channel = channels[0]; h->store = stores[0];
    return 0;
}
void mail_html_stop(struct mail_html *h)
{
    if (!h->ops) return;
    if (h->pid > 0) h->ops->stop(h->ops->ctx, h->pid);
    drop_surface(h);
    while (h->count) { close_fds(h, &h->outgoing[h->head]); h->head = (h->head + 1) % MAIL_HTML_QUEUE; h->count--; }
    if (h->replying) close_fds(h, &h->reply);
    if (h->channel >= 0) h->ops->close(h->channel);
    if (h->store >= 0) h->ops->close(h->store);
    h->pid = -1; h->channel = h->store = -1; h->replying = 0; h->message = NULL; h->parts = NULL; h->clip_open = 0;
}

/* ---- requests from Mail ---- */
/* Round 3: one store-channel text (CIUKI_HELP_PARTS, round 4 CIUKI_HELP_BASE); 0 or -errno (a full channel drops it). */
static int send_store(struct mail_html *h, unsigned op, const char *text)
{
    size_t total = strlen(text) + 1;
    if (total > CIUKI_HELP_URL_MAX) return -E2BIG;
    uint32_t token = ++h->request; if (!token) token = ++h->request;
    for (size_t offset = 0; offset < total;) {
        struct ciuki_message m; size_t n = total - offset; if (n > 236) n = 236;
        ciuki_help_message(&m, op, token); ciuki_wh_put32(m.data + 12, (uint32_t)total); ciuki_wh_put32(m.data + 16, (uint32_t)offset);
        memcpy(m.data + 20, text + offset, n); m.length += (uint32_t)n;
        if (h->ops->send(h->store, &m, 1)) return errno ? -errno : -EIO;
        offset += n;
    }
    return 0;
}
int mail_html_show(struct mail_html *h, const char *message, size_t length, const struct mime_part *parts, int count)
{
    if (!mail_html_running(h)) return -ENOTCONN;
    h->message = message; h->length = length; h->parts = parts; h->part_count = count;
    int html = mime_html_part(parts, count);
    mail_html_document(parts, count, html, ++h->shown, h->document, sizeof(h->document));
    mail_html_base(parts, count, html, h->base, sizeof(h->base));
    /* Round 3: the part URIs reach the child before the NAVIGATE that fetches the document.
     * Round 4 (D12): an empty PARTS starts the list and clears the base; BASE (only when the
     * HTML part has a location) resolves the document's relative references; the document URI
     * (thismessage:) is listed first, the HTML part's own location never, so the message is
     * never fetched as that site's page. */
    int e = send_store(h, CIUKI_HELP_PARTS, "");
    if (!e && h->base[0]) {                                      /* "<document URI> <base>" (help_bridge.h) */
        char text[2 * MIME_LOCATION_MAX + 2];
        int n = snprintf(text, sizeof(text), "%s %s", h->document, h->base);
        if (n > 0 && (size_t)n < sizeof(text)) e = send_store(h, CIUKI_HELP_BASE, text);   /* too long: the document is its own base */
    }
    if (!e) e = send_store(h, CIUKI_HELP_PARTS, h->document);    /* the child then asks with Mail's own spelling */
    if (!e) {
        unsigned listed = 1;
        for (int i = 0; i < count && listed < CIUKI_HELP_PARTS_MAX; i++) {
            const struct mime_part *p = &parts[i];
            if (i == html || !p->location[0] || p->inherited || !strncasecmp(p->location, "cid:", 4)) continue;
            if (send_store(h, CIUKI_HELP_PARTS, p->location)) break;
            listed++;
        }
    }
    return send_text(h, CIUKI_HELP_NAVIGATE, h->document);
}
int mail_html_action(struct mail_html *h, unsigned action)
{
    if (!mail_html_running(h)) return -ENOTCONN;
    struct ciuki_message m; uint32_t token = ++h->request; if (!token) token = ++h->request;
    ciuki_help_message(&m, CIUKI_HELP_ACTION, token); ciuki_wh_put32(m.data + 20, action); m.length = 24;
    return queue(h, &m);
}
int mail_html_resize(struct mail_html *h, unsigned w, unsigned height)
{
    if (!mail_html_running(h) || !w || !height) return -EINVAL;
    /* fx-resize round 2 (review F3): a layout pass that leaves the view's size alone sends nothing. */
    if (mail_html_limit(w) == h->width && mail_html_limit(height) == h->height) return 0;
    h->width = mail_html_limit(w); h->height = mail_html_limit(height);
    uint8_t payload[32] = {0};
    desk_put32(payload, h->width); desk_put32(payload + 4, h->height); desk_put32(payload + 8, 1); desk_put32(payload + 12, ++h->serial);
    packet(h, DESK_CONFIGURE, payload, sizeof(payload), 0); return 0;
}
void mail_html_focus(struct mail_html *h, int focused)
{
    if (!mail_html_running(h)) return;
    uint8_t payload[8]; desk_put32(payload, focused != 0); desk_put32(payload + 4, focused != 0);
    packet(h, DESK_V3_ACTIVATE, payload, sizeof(payload), 0);
}
static void input(struct mail_html *h, unsigned op, unsigned type, unsigned code, unsigned value, unsigned value2)
{
    if (!mail_html_running(h)) return;
    uint8_t payload[40] = {0};                                   /* as help_browser.c: serial, window 1, type, code, values */
    desk_put32(payload, ++h->serial); desk_put32(payload + 8, 1); desk_put32(payload + 12, type);
    desk_put32(payload + 24, code); desk_put32(payload + 28, value); desk_put32(payload + 32, value2);
    packet(h, op, payload, sizeof(payload), 0);
}
void mail_html_pointer(struct mail_html *h, int kind, int button, int x, int y, uint64_t now)
{
    input(h, DESK_MOTION, CIUKI_INPUT_MOTION, 0, (unsigned)x, (unsigned)y);
    if (kind == 1 || kind == 2) input(h, DESK_BUTTON, CIUKI_INPUT_BUTTON, button == 2 ? 2 : 1, kind == 1, 0);
    if (kind == 2 && button == 1) h->click_ms = now ? now : 1;
}
void mail_html_wheel(struct mail_html *h, int detents) { input(h, DESK_MOTION, CIUKI_INPUT_WHEEL, 0, (unsigned)detents, 0); }
void mail_html_key(struct mail_html *h, unsigned scancode, int down) { input(h, DESK_KEY, CIUKI_INPUT_KEY, scancode, down != 0, 0); }

/* ---- the child's requests ---- */
/* UTF-16LE text (CF_UNICODETEXT) up to its terminator as UTF-8; malloc'd or NULL. */
static char *utf16_text(const uint8_t *in, size_t n, size_t *out_length)
{
    char *out = malloc(n / 2 * 3 + 1); size_t o = 0; if (!out) return NULL;
    for (size_t i = 0; i + 1 < n; i += 2) {
        unsigned c = in[i] | (unsigned)in[i + 1] << 8;
        if (!c) break;
        if (c >= 0xd800 && c < 0xdc00 && i + 3 < n) {
            unsigned low = in[i + 2] | (unsigned)in[i + 3] << 8;
            if (low >= 0xdc00 && low < 0xe000) { c = 0x10000 + ((c - 0xd800) << 10) + (low - 0xdc00); i += 2; } else c = 0xfffd;
        } else if (c >= 0xd800 && c < 0xe000) c = 0xfffd;
        if (c < 0x80) out[o++] = (char)c;
        else if (c < 0x800) { out[o++] = (char)(0xc0 | c >> 6); out[o++] = (char)(0x80 | (c & 63)); }
        else if (c < 0x10000) { out[o++] = (char)(0xe0 | c >> 12); out[o++] = (char)(0x80 | ((c >> 6) & 63)); out[o++] = (char)(0x80 | (c & 63)); }
        else { out[o++] = (char)(0xf0 | c >> 18); out[o++] = (char)(0x80 | ((c >> 12) & 63)); out[o++] = (char)(0x80 | ((c >> 6) & 63)); out[o++] = (char)(0x80 | (c & 63)); }
    }
    out[o] = 0; *out_length = o; return out;
}
/* fx-mail round 3: the view's copy (libdeskui's du_system_clipboard_text_set: OPEN, EMPTY, PUT
 * CF_UNICODETEXT, CLOSE) goes to Mail's clipboard, as help_browser.c gives HHCTRL's to USER's.
 * WATCH is answered with no watching; reading the clipboard (QUERY, GET) and other formats stay
 * declined: the message view has nothing to paste into. */
static void clipboard(struct mail_html *h, const struct desk_packet *p, int fd, const struct ciuki_surface_info *source)
{
    struct desk_clip_wire reply = {0}; struct ciuki_message m; const struct desk_clip_wire *r = &p->clip;
    reply.serial = r->serial; reply.op = r->op; reply.kind = DESK_CLIP_REPLY; reply.format = r->format; reply.result = -ENOSYS;
    switch (r->op) {
    case DESK_CLIP_WATCH: reply.result = 0; break;
    case DESK_CLIP_OPEN: if (!h->clip_open) { h->clip_open = 1; reply.result = 0; } else reply.result = -EBUSY; break;
    case DESK_CLIP_CLOSE: if (h->clip_open) { h->clip_open = 0; reply.result = 0; } else reply.result = -EINVAL; break;
    case DESK_CLIP_EMPTY: reply.result = h->clip_open ? 0 : -EINVAL; break;
    case DESK_CLIP_PUT: {
        if (!h->clip_open || r->flags || r->format != DESK_CF_UNICODETEXT || !r->bytes || r->bytes > 2u * DU_CLIPBOARD_MAX + 2u ||
            fd < 0 || source->allocation_bytes < r->bytes) { reply.result = -EINVAL; break; }
        void *map = h->ops->surface_map(fd, 1); size_t n = 0; char *text;
        if (!map || map == (void *)-1) { reply.result = -ENOMEM; break; }
        text = utf16_text(map, r->bytes, &n); h->ops->unmap(map, source->allocation_bytes);
        reply.result = text && n <= DU_CLIPBOARD_MAX && !du_clipboard_set_n(text, n) ? 0 : -EIO;
        free(text); break;
    }
    default: break;
    }
    if (!reply.result && r->op != DESK_CLIP_WATCH) { if (!++h->clip_sequence) ++h->clip_sequence; }
    reply.sequence = h->clip_sequence;
    if (!desk_clip_message(&m, 3, 0, &reply, -1)) (void)queue(h, &m);
}
static void serve(struct mail_html *h)
{
    char *data = NULL, mime[96] = ""; size_t bytes = 0; int status = 1, fd = -1;
    if (h->message && !mail_html_resource(h->message, h->length, h->parts, h->part_count, h->document, h->fetch.text, &data, &bytes, mime, sizeof(mime))) {
        status = 0;
        if (bytes > CIUKI_HELP_BODY_MAX) status = 1;
        else if (bytes) {
            struct ciuki_surface_info info = {.size = sizeof(info)}; void *map = NULL;
            fd = h->ops->surface_create(1024, (uint32_t)((bytes + 4095) / 4096), CIUKI_SURFACE_XRGB8888);
            if (fd < 0 || h->ops->surface_info(fd, &info) || info.allocation_bytes < bytes ||
                !(map = h->ops->surface_map(fd, 3)) || map == (void *)-1) status = 1;
            else { memcpy(map, data, bytes); }
            if (map && map != (void *)-1) h->ops->unmap(map, info.allocation_bytes);
            if (status && fd >= 0) { h->ops->close(fd); fd = -1; }
        }
    }
    free(data);
    ciuki_help_message(&h->reply, CIUKI_HELP_BODY, h->fetch.token);
    ciuki_wh_put32(h->reply.data + 20, (uint32_t)status); ciuki_wh_put32(h->reply.data + 24, status ? 0 : (uint32_t)bytes);
    if (status || !mime[0]) snprintf(mime, sizeof(mime), "application/octet-stream");   /* l10n-ignore: MIME type */
    size_t n = strlen(mime) + 1; memcpy(h->reply.data + 28, mime, n); h->reply.length = (uint32_t)(28 + n);
    if (fd >= 0) { h->reply.fd_count = 1; h->reply.fds[0] = fd; }
    h->replying = 1;
}
unsigned mail_html_pump(struct mail_html *h, uint64_t now)
{
    unsigned events = 0;
    if (!mail_html_running(h)) return 0;
    flush(h);
    for (unsigned turn = 0; turn < 64 && h->count < MAIL_HTML_QUEUE - 2; turn++) {
        struct ciuki_message m; struct desk_packet p; struct ciuki_surface_info geometry = {.size = sizeof(geometry)};
        int got = h->ops->recv(h->channel, &m, 1);
        if (got != 1) { if (!got || (errno != EAGAIN && errno != EINTR)) events |= MAIL_HTML_CLOSED; break; }
        int fd = m.fd_count == 1 ? m.fds[0] : -1;
        if (ciuki_help_valid(&m)) { close_fds(h, &m); continue; }   /* LOCATION: the view has no address bar */
        if (fd >= 0 && h->ops->surface_info(fd, &geometry)) { close_fds(h, &m); continue; }
        /* DAMAGE and SCROLL bring no surface: they name pixels of the one shown. */
        if (!desk_parse(&m, 1, fd >= 0 ? &geometry : h->pixels ? &h->geometry : NULL, &p)) { close_fds(h, &m); continue; }
        if (p.opcode == DESK_CREATE_WINDOW || p.opcode == DESK_V3_RESIZE) {
            void *map = desk_surface_valid(&geometry) ? h->ops->surface_map(fd, 1) : NULL;
            if (map && map != (void *)-1) {
                drop_surface(h); h->pixels = map; h->geometry = geometry; h->surface = fd; h->ready = 1; fd = -1;
                m.fd_count = 0; result(h, &p, 0); events |= MAIL_HTML_DAMAGED;
            } else result(h, &p, -ENOMEM);
        } else if (p.opcode == DESK_DAMAGE || p.opcode == DESK_V3_PRESENT || p.opcode == DESK_SCROLL) {
            events |= MAIL_HTML_DAMAGED; if (p.request) result(h, &p, 0);
        } else if (p.opcode == DESK_SET_CURSOR) {
            h->cursor = p.flags; if (p.request) result(h, &p, 0);
        } else if (p.opcode == DESK_V3_CLIPBOARD) clipboard(h, &p, fd, &geometry);
        else if (p.opcode == DESK_CLOSE) { if (p.request) result(h, &p, 0); events |= MAIL_HTML_CLOSED; }
        else if (p.request) result(h, &p, p.opcode == DESK_SET_TITLE ? 0 : -ENOSYS);
        close_fds(h, &m);
    }
    if (h->replying && !h->ops->send(h->store, &h->reply, 1)) { close_fds(h, &h->reply); h->replying = 0; }
    for (unsigned turn = 0; !h->replying && turn < 32; turn++) {
        struct ciuki_message m;
        int got = h->ops->recv(h->store, &m, 1);
        if (got != 1) { if (!got || (errno != EAGAIN && errno != EINTR)) events |= MAIL_HTML_CLOSED; break; }
        unsigned op = ciuki_help_valid(&m) ? ciuki_wh_u32(m.data + 4) : 0;
        struct mail_html_text *t = op == CIUKI_HELP_FETCH ? &h->fetch : op == CIUKI_HELP_BLOCKED ? &h->blocked : op == CIUKI_HELP_OPEN ? &h->open : NULL;
        int done = t ? ciuki_help_fragment(&m, op, &t->token, &t->expected, &t->used, t->text) : -1;
        close_fds(h, &m);
        if (done != 1) continue;
        if (op == CIUKI_HELP_FETCH) { serve(h); if (!h->ops->send(h->store, &h->reply, 1)) { close_fds(h, &h->reply); h->replying = 0; } }
        else if (op == CIUKI_HELP_BLOCKED) events |= MAIL_HTML_BLOCKED;
        else if (h->click_ms && now >= h->click_ms && now - h->click_ms <= MAIL_HTML_CLICK_MS) {   /* only a link the user just clicked */
            snprintf(h->open_url, sizeof(h->open_url), "%s", h->open.text); h->click_ms = 0; events |= MAIL_HTML_OPEN;
        }
    }
    if (events & MAIL_HTML_CLOSED) mail_html_stop(h);
    return events;
}
void mail_html_paint(const struct mail_html *h, struct du_canvas *c, struct du_rect box)
{
    if (!h->pixels || !h->ready) return;
    const struct ciuki_surface_info *g = &h->geometry;
    int x0 = box.x > c->clip.x ? box.x : c->clip.x, y0 = box.y > c->clip.y ? box.y : c->clip.y;
    int x1 = box.x + box.w, y1 = box.y + box.h;
    if (x1 > c->clip.x + c->clip.w) x1 = c->clip.x + c->clip.w;
    if (y1 > c->clip.y + c->clip.h) y1 = c->clip.y + c->clip.h;
    if (x1 > box.x + (int)g->width) x1 = box.x + (int)g->width;
    if (y1 > box.y + (int)g->height) y1 = box.y + (int)g->height;
    if (x1 > c->width) x1 = c->width;
    if (y1 > c->height) y1 = c->height;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    for (int y = y0; y < y1; y++) {
        const uint32_t *row = (const uint32_t *)((const uint8_t *)h->pixels + (size_t)(y - box.y) * g->stride);
        memcpy(c->pixels + (size_t)y * (size_t)c->width + x0, row + (x0 - box.x), (size_t)(x1 - x0) * 4);
    }
}
