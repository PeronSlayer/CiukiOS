/* fx-resize: Mail and News (apps/mail, Outlook Express on Windows 98) at its minimum (MAIL_MIN_W x MAIL_MIN_H, a
 * resizable window since fx-resize), default (MAIL_W x MAIL_H) and maximised sizes: one mail account, three messages
 * in the Inbox, the first shown in the preview. Outlook Express keeps the folder pane's width and the message list's
 * height on WM_SIZE (its splitters stay where they are) and gives the new space to the list's width and the preview;
 * the status bar spans the bottom with the size grip. SPDX-License-Identifier: MIT */
#include "../../../apps/mail/mail.h"
#include "resize_audit.h"
#include <assert.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

static struct du_ui ui; static struct mail_app app;
static const char *const messages[] = {
    "From: Ann Devon <ann@x.test>\r\nTo: Owner <owner@x.test>\r\nSubject: Holiday photos\r\n"
    "Date: Wed, 09 Dec 2026 14:02:11 +0100\r\nMessage-ID: <1@x.test>\r\nContent-Type: text/plain; charset=utf-8\r\n\r\n"
    "Here are the photos from the lake. The weather held for the whole week and Ciuki swam every morning.\r\n"
    "See you on Saturday,\r\nAnn\r\n",
    "From: Ciuki Club <news@club.test>\r\nTo: owner@x.test\r\nSubject: December meeting: retro computing night\r\n"
    "Date: Tue, 08 Dec 2026 09:30:00 +0100\r\nMessage-ID: <2@club.test>\r\nContent-Type: text/plain; charset=utf-8\r\n\r\n"
    "Bring your Pentium III and a floppy of your favourite DOS game.\r\n",
    "From: Marco Rossi <marco@x.test>\r\nTo: owner@x.test\r\nSubject: Re: fattura n. 118 – città di Bologna\r\n"
    "Date: Mon, 07 Dec 2026 18:45:00 +0100\r\nMessage-ID: <3@x.test>\r\nContent-Type: text/plain; charset=utf-8\r\n\r\n"
    "Grazie, ricevuta.\r\n"};
/* fx-resize round 2 (review F3): a hosted NetSurf view that never runs. Its channel end records what Mail sends;
 * the surface it "answered" is set by the test. */
static unsigned configures; static unsigned sent_w, sent_h;
static int fake_start(void *ctx, int channel, int store, unsigned w, unsigned h)
{ (void)ctx; (void)channel; (void)store; sent_w = w; sent_h = h; return 4242; }
static void fake_stop(void *ctx, int pid) { (void)ctx; (void)pid; }
static int fake_pair(int fds[2]) { return socketpair(AF_UNIX, SOCK_SEQPACKET, 0, fds); }
static int fake_send(int fd, const struct ciuki_message *m, uint32_t flags)
{
    (void)fd; (void)flags;
    if (m->data[1] == DESK_CONFIGURE) { configures++; sent_w = desk_get32(m->data + 16); sent_h = desk_get32(m->data + 20); }
    return 0;
}
static int fake_recv(int fd, struct ciuki_message *m, uint32_t flags) { (void)fd; (void)m; (void)flags; errno = EAGAIN; return -1; }
static int fake_unmap(void *p, size_t n) { (void)p; (void)n; return 0; }
static const struct mail_html_ops fake_ops = {fake_start, fake_stop, fake_pair, fake_send, fake_recv, NULL, NULL, NULL, fake_unmap, close, NULL};
static struct mail_html view;
#define VIEW_W 1024   /* what the view answered before the window was maximised: the parent's 1024 px cap */
#define VIEW_H 400
static uint32_t view_pixels[VIEW_W * VIEW_H];
/* At every size: the view was asked for the whole HTML pane, once; a layout pass at the same size asks nothing; the
 * part of the pane the view's (older, narrower) surface does not cover is the view's background. */
static int view_check(struct du_ui *u, const char *size, void *ctx)
{
    struct mail_app *a = ctx; int failures = 0;
    struct du_rect box = du_get(u, MV_HTML)->box;
    if (sent_w != (unsigned)box.w || sent_h != (unsigned)box.h) {
        fprintf(stderr, "resize-audit mail-html %s: view asked for %ux%u, pane %dx%d\n", size, sent_w, sent_h, box.w, box.h);
        failures++;
    }
    unsigned before = configures;
    du_resize(u, u->canvas.pixels, u->canvas.width, u->canvas.height);
    if (configures != before) {
        fprintf(stderr, "resize-audit mail-html %s: %u size request(s) on an unchanged layout\n", size, configures - before);
        failures++;
    }
    du_render(u);
    if (box.w > VIEW_W) {
        uint32_t want = DU_WINDOW & 0xffffff;
        for (int y = box.y; y < box.y + box.h && y < box.y + VIEW_H; y += 7)
            for (int x = box.x + VIEW_W; x < box.x + box.w; x += 5)
                if ((u->canvas.pixels[(size_t)y * (size_t)u->canvas.width + (size_t)x] & 0xffffff) != want) {
                    fprintf(stderr, "resize-audit mail-html %s: pixel %d,%d right of the view is not its background\n", size, x, y);
                    return failures + 1;
                }
    }
    (void)a; return failures;
}
int main(int argc, char **argv)
{
    const char *tmp = getenv("TMPDIR");
    char root[600], book[600];
    snprintf(root, sizeof(root), "%s/Mail", tmp ? tmp : "."); snprintf(book, sizeof(book), "%s/Book", tmp ? tmp : ".");
    assert(!mkdir(book, 0700));
    struct mail_store s; assert(!store_open(&s, root));
    struct mail_account acc = {.id = "mail1", .name = "Ciuki Mail", .kind = MAIL_ACCOUNT_MAIL, .server = "pop.test", .port = 110,
                               .smtp = "smtp.test", .smtp_port = 25, .user = "owner", .display = "Owner", .email = "owner@x.test"};
    assert(!store_accounts_save(&s, &acc, 1));
    for (unsigned k = 0; k < sizeof(messages) / sizeof(messages[0]); k++) {
        char file[24]; assert(!store_add(&s, "Inbox", messages[k], strlen(messages[k]), k ? MAIL_FLAG_READ : 0, file));
    }
    uint32_t *pixels = calloc(MAIL_W * MAIL_H, 4); assert(pixels);
    du_init(&ui, pixels, MAIL_W, MAIL_H);
    assert(!mail_open(&app, root, book));
    mail_attach(&app, &ui);
    mail_select_node(&app, 1);
    assert(app.list_count == 3);
    mail_event(&ui, &(struct du_event){.type = DU_EV_SELECT, .id = MV_LIST, .index = 0}, &app);
    assert(app.message);
    struct ra_case c = { .name = "mail-inbox", .default_w = MAIL_W, .default_h = MAIL_H, .min_w = MAIL_MIN_W, .min_h = MAIL_MIN_H,
                         .folder = argc > 1 ? argv[1] : NULL };
    /* The toolbar's last button (Addresses) ends near the right edge only because the default window is as wide as
     * the seven buttons; a Windows 98 toolbar keeps its buttons packed at the left as the window grows. */
    ra_skip(&c, MV_B_ADDRESSES);
    int failures = ra_run(&c, &ui, &pixels);
    /* fx-resize round 2 (review F3): an HTML message's view in a window maximised on a 1280x1024 display (client
     * 1274x941: the work area {0, 24, 1280, 968} less the sizing border and caption). The preview pane is wider
     * than 1024 px. */
    struct du_rect hv = du_get(&ui, MV_HTML)->box;
    assert(!mail_html_start(&view, &fake_ops, (unsigned)hv.w, (unsigned)hv.h) && mail_html_running(&view));
    for (size_t k = 0; k < sizeof(view_pixels) / 4; k++) view_pixels[k] = 0xff00ff;
    view.pixels = view_pixels; view.ready = 1;
    view.geometry = (struct ciuki_surface_info){.size = sizeof(view.geometry), .width = VIEW_W, .height = VIEW_H,
                                                .stride = VIEW_W * 4, .format = CIUKI_SURFACE_XRGB8888};
    app.html = &view; app.html_shown = 1;
    du_get(&ui, MV_PREVIEW)->hidden = 1; du_get(&ui, MV_HTML)->hidden = 0;   /* as html_widgets shows the view */
    struct ra_case big = { .name = "mail-html-1280", .default_w = MAIL_W, .default_h = MAIL_H, .min_w = MAIL_MIN_W,
                           .min_h = MAIL_MIN_H, .max_w = 1274, .max_h = 941, .folder = argc > 1 ? argv[1] : NULL,
                           .check = view_check, .ctx = &app };
    ra_skip(&big, MV_B_ADDRESSES);
    failures += ra_run(&big, &ui, &pixels);
    view.pixels = NULL; view.ready = 0;
    mail_html_stop(&view); app.html = NULL;   /* the view is static: mail_detach must not free it */
    mail_detach(&app);
    du_release(&ui);
    free(pixels);
    return failures ? 1 : 0;
}
