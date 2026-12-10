/* SPDX-License-Identifier: MIT
 * fx-mail round 2: HTML messages of Mail and News through NetSurf, the
 * browser already in the tree, as Outlook Express renders mail with the
 * Internet Explorer engine. Mail starts one hosted NetSurf child (the
 * HTML Help hosted-view protocol of sdk/win32/help/help_bridge.h, plus
 * --mail-view: no JavaScript, no remote or local fetches, sdk/netsurf/port
 * help_embed.h) and acts as its desktop: it maps the child's window
 * surface into the preview pane, forwards pointer, wheel and navigation
 * keys, and serves its store requests from the message being shown: mid:
 * is the HTML body (converted to UTF-8 by charset.c), cid: a part by
 * Content-ID (RFC 2392, inline images of multipart/related, RFC 2387).
 * The child reports blocked remote content (Mail shows Outlook Express 6
 * SP2's information bar; a click allows it for that message) and followed
 * links, which Mail opens only right after a click in the pane, so a
 * <meta> refresh or a form never opens anything by itself. The operating
 * system calls go through mail_html_ops so host tests can drive a scripted
 * child over socket pairs.
 * fx-mail round 3: Content-Location references (RFC 2557): relative references
 * resolve as RFC 2557 section 5 says, and Mail lists every part location to
 * the child (CIUKI_HELP_PARTS) so those URIs come from the message. Round 4
 * (D12): the body is always shown at thismessage:/ciuki-mail-N; its resolved
 * Content-Location (else the enclosing base) is sent as CIUKI_HELP_BASE and
 * only resolves its references, never becomes its address. Copy and
 * Select All (ACTION 8 and 9) and Print (ACTION 6, the browser's print
 * dialog in the view); the child's clipboard requests are served with Mail's
 * own clipboard (text only). */
#ifndef CIUKI_MAIL_HTML_H
#define CIUKI_MAIL_HTML_H
#include <stddef.h>
#include <stdint.h>
#include <ciuki/abi.h>
#include "mime.h"
#include "../libdeskui/deskui.h"
#include "../../sdk/win32/help/help_bridge.h"
struct mail_html_ops {
    /* Starts the view with its two channel ends (made inheritable by the
     * callee as descriptors 3 and 4) at width x height; a pid > 0 or -errno. */
    int (*start)(void *ctx, int channel, int store, unsigned width, unsigned height);
    void (*stop)(void *ctx, int pid);                    /* terminates and reaps the child */
    int (*pair)(int fds[2]);
    int (*send)(int fd, const struct ciuki_message *, uint32_t flags);   /* 0, or -1 with errno (EAGAIN: full) */
    int (*recv)(int fd, struct ciuki_message *, uint32_t flags);         /* 1, 0 at end, -1 with errno */
    int (*surface_create)(uint32_t width, uint32_t height, uint32_t format);
    int (*surface_info)(int fd, struct ciuki_surface_info *);
    void *(*surface_map)(int fd, int prot);              /* NULL or MAP_FAILED on failure */
    int (*unmap)(void *, size_t);
    int (*close)(int fd);
    void *ctx;
};
enum { MAIL_HTML_DAMAGED = 1, MAIL_HTML_BLOCKED = 2, MAIL_HTML_OPEN = 4, MAIL_HTML_CLOSED = 8 };
#define MAIL_HTML_QUEUE 32
#define MAIL_HTML_CLICK_MS 1500u                         /* a link opens only this soon after a click in the pane */
struct mail_html_text { uint32_t token, expected; size_t used; char text[CIUKI_HELP_URL_MAX]; };
#define MAIL_HTML_IDLE_MS 60000u                         /* decision D9: the child stops after a minute without an HTML message */
struct mail_html {
    const struct mail_html_ops *ops;
    int pid, channel, store, surface, ready;
    void *pixels; struct ciuki_surface_info geometry;
    unsigned width, height, cursor; uint32_t serial, request, shown;
    struct mail_html_text fetch, blocked, open;
    struct ciuki_message reply; int replying;
    struct ciuki_message outgoing[MAIL_HTML_QUEUE]; unsigned head, count;
    uint64_t click_ms;
    char open_url[CIUKI_HELP_URL_MAX];                    /* MAIL_HTML_OPEN: the link to open */
    const char *message; size_t length; const struct mime_part *parts; int part_count;
    char document[MIME_LOCATION_MAX];                    /* round 3: the URI the HTML body is shown at */
    char base[MIME_LOCATION_MAX];                        /* round 4: its RFC 2557 base (CIUKI_HELP_BASE), "" for none */
    int clip_open; uint32_t clip_sequence;               /* round 3: the child's clipboard session */
};
/* fx-mail round 3: the document URI of HTML part `html`; serial makes thismessage: URIs unique.
 * Round 4 (lead decision D12): always thismessage:/ciuki-mail-N; the part's Content-Location
 * (its own or the enclosing base, RFC 2557 section 5) is only the base of its relative
 * references (mail_html_base, "" when it has none or a cid: one), sent as CIUKI_HELP_BASE. */
void mail_html_document(const struct mime_part *parts, int count, int html, unsigned serial, char *out, size_t capacity);
void mail_html_base(const struct mime_part *parts, int count, int html, char *out, size_t capacity);
/* The body served for a view URL of a message: the document URI (or mid:)
 * its HTML part as UTF-8 ("text/html; charset=utf-8"), cid:<id> the part
 * with that Content-ID (percent-decoded, RFC 2392), any other URI the part
 * whose Content-Location names it (RFC 2557 section 8.2), with its own type.
 * 0, -ENOENT or -errno; *data is malloc'd. document may be NULL. */
int mail_html_resource(const char *message, size_t length, const struct mime_part *parts, int count, const char *document,
                       const char *url, char **data, size_t *bytes, char *mime, size_t mime_capacity);
int mail_html_start(struct mail_html *, const struct mail_html_ops *, unsigned width, unsigned height);
void mail_html_stop(struct mail_html *);
int mail_html_running(const struct mail_html *);
/* Shows a message (the buffers stay owned by the caller until the next show or stop). */
int mail_html_show(struct mail_html *, const char *message, size_t length, const struct mime_part *, int count);
int mail_html_action(struct mail_html *, unsigned action);   /* CIUKI_HELP_ACTION_SHOW_BLOCKED, ... */
int mail_html_resize(struct mail_html *, unsigned width, unsigned height);   /* fx-resize round 2: no-op if unchanged */
unsigned mail_html_limit(unsigned);   /* fx-resize round 2: a view dimension clamped to the helper's limit */
void mail_html_focus(struct mail_html *, int focused);
/* kind 0 motion, 1 press, 2 release (button 1 left, 2 right); x, y inside the pane. */
void mail_html_pointer(struct mail_html *, int kind, int button, int x, int y, uint64_t now_ms);
void mail_html_wheel(struct mail_html *, int detents);   /* positive scrolls up */
void mail_html_key(struct mail_html *, unsigned scancode, int down);   /* PC set 1, 0x100 extended */
/* Serves the child; returns MAIL_HTML_* events (OPEN: open_url holds a clicked link). */
unsigned mail_html_pump(struct mail_html *, uint64_t now_ms);
/* Copies the child's pixels into box of the canvas (clipped). */
void mail_html_paint(const struct mail_html *, struct du_canvas *, struct du_rect box);
#endif
