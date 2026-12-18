/* net7 (NW-9): the Mail and News window through the real toolkit: folder
 * tree, password prompt, Send and Receive on the worker against scripted
 * POP3/SMTP peers, preview with attachments, Reply with quoting, Check
 * Names against the Address Book, attachments, Outbox to Sent Items, the
 * Address Book panel, contact and account dialogs and the Newsgroups panel.
 * SPDX-License-Identifier: MIT */
#include "../../../apps/mail/mail.h"
#include "../../../apps/mail/secure.h"
#include "../../../apps/mail/attachment_open.h"
#include "../../../apps/mail/mail_print.h"   /* fx-mail round 4 (D13) */
#include "acc_test.h"
#include <dirent.h>
#include <errno.h>
#include <pthread.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

static uint32_t pixels[MAIL_W * MAIL_H];
static struct du_ui ui; static struct mail_app app;
static const char *renders;
static char sent[16384]; static size_t sent_used;
struct peer { int fd, kind; };
/* fx-mail round 2: the IMAP peer's command log and the number of IDLE commands that report new mail. */
static pthread_mutex_t imap_lock = PTHREAD_MUTEX_INITIALIZER; static char imap_log[8192]; static int idle_notify;
static void imap_note(const char *s) { pthread_mutex_lock(&imap_lock); size_t n = strlen(imap_log); snprintf(imap_log + n, sizeof(imap_log) - n, "%s\n", s); pthread_mutex_unlock(&imap_lock); }
static int imap_logged(const char *s) { pthread_mutex_lock(&imap_lock); int r = strstr(imap_log, s) != NULL; pthread_mutex_unlock(&imap_lock); return r; }
static int line_in(int fd, char *out, size_t cap)
{ size_t n = 0; for (;;) { char c; if (recv(fd, &c, 1, 0) <= 0) return -1; if (c == '\n') { if (n && out[n - 1] == '\r') n--; out[n] = 0; return 0; } if (n + 1 < cap) out[n++] = c; } }
static void out(int fd, const char *s) { assert(send(fd, s, strlen(s), MSG_NOSIGNAL) == (ssize_t)strlen(s)); }
/* fx-mail round 2: the IMAP peer, like a real server, tolerates a client that disconnects (View > Stop during IDLE). */
static void imap_out(int fd, const char *s) { (void)!send(fd, s, strlen(s), MSG_NOSIGNAL); }
static const char message[] = "From: Ann Devon <ann@x.test>\r\nTo: Owner <owner@x.test>\r\nCc: bob@x.test\r\nSubject: Holiday photos\r\n"
    "Date: Tue, 10 Nov 2026 09:15:00 +0100\r\nMessage-ID: <m1@x.test>\r\nMIME-Version: 1.0\r\nContent-Type: multipart/mixed; boundary=b1\r\n\r\n"
    "--b1\r\nContent-Type: text/plain; charset=utf-8\r\n\r\nHello!\r\nHere are the photos from the lake.\r\n--b1\r\n"
    "Content-Type: image/png; name=\"lake.png\"\r\nContent-Transfer-Encoding: base64\r\n\r\niVBORw0KGgo=\r\n--b1--\r\n";
static void *peer_main(void *arg)
{
    struct peer *p = arg; char line[1024];
    if (p->kind == 110) {
        out(p->fd, "+OK ready\r\n");
        while (!line_in(p->fd, line, sizeof(line))) {
            if (!strncmp(line, "USER", 4) || !strncmp(line, "PASS", 4) || !strncmp(line, "DELE", 4)) out(p->fd, "+OK\r\n");
            else if (!strcmp(line, "UIDL")) out(p->fd, "+OK\r\n1 one\r\n2 two\r\n.\r\n");
            else if (!strcmp(line, "RETR 1")) { out(p->fd, "+OK\r\n"); out(p->fd, message); out(p->fd, ".\r\n"); }
            else if (!strcmp(line, "RETR 2")) out(p->fd, "+OK\r\nFrom: Bob <bob@x.test>\r\nSubject: Lunch?\r\nDate: Mon, 9 Nov 2026 12:00:00 +0100\r\n\r\nPizza at one.\r\n.\r\n");
            else if (!strcmp(line, "QUIT")) { out(p->fd, "+OK\r\n"); break; }
            else out(p->fd, "-ERR unknown command\r\n");          /* fx-mail round 2: CAPA (RFC 2449) on a server without it */
        }
    } else if (p->kind == 143) {                                   /* fx-mail round 2: IMAP4rev1 with IDLE (RFC 2177) */
        imap_out(p->fd, "* OK IMAP4rev1 ready\r\n");
        while (!line_in(p->fd, line, sizeof(line))) {
            const char *sp = strchr(line, ' '); if (!sp) continue;
            char tag[16], reply[64]; snprintf(tag, sizeof(tag), "%.*s", (int)(sp - line), line); const char *cmd = sp + 1;
            imap_note(cmd);
            if (!strcmp(cmd, "CAPABILITY")) imap_out(p->fd, "* CAPABILITY IMAP4rev1 IDLE\r\n");
            else if (!strncmp(cmd, "LIST ", 5)) imap_out(p->fd, "* LIST () \"/\" INBOX\r\n");
            else if (!strncmp(cmd, "SELECT ", 7) || !strncmp(cmd, "EXAMINE ", 8)) imap_out(p->fd, "* 0 EXISTS\r\n* OK [UIDVALIDITY 7] UIDs valid\r\n");
            else if (!strcmp(cmd, "IDLE")) {
                imap_out(p->fd, "+ idling\r\n");
                if (__atomic_load_n(&idle_notify, __ATOMIC_SEQ_CST) > 0) { __atomic_sub_fetch(&idle_notify, 1, __ATOMIC_SEQ_CST); imap_out(p->fd, "* 1 EXISTS\r\n"); }
                if (line_in(p->fd, line, sizeof(line))) break;
                imap_note(line);
            } else if (!strcmp(cmd, "LOGOUT")) imap_out(p->fd, "* BYE\r\n");
            snprintf(reply, sizeof(reply), "%s OK done\r\n", tag); imap_out(p->fd, reply);
            if (!strcmp(cmd, "LOGOUT")) break;
        }
    } else if (p->kind == 119) {
        out(p->fd, "200 news ready\r\n");
        while (!line_in(p->fd, line, sizeof(line))) {
            if (!strncmp(line, "GROUP ", 6)) out(p->fd, "211 1 7 7 alt.test\r\n");
            else if (!strncmp(line, "XOVER", 5)) out(p->fd, "224 ok\r\n7\tWelcome to alt.test\tModerator <mod@x.test>\tSun, 8 Nov 2026 10:00:00 +0000\t<w7@x>\t\t120\t4\r\n.\r\n");
            else if (!strcmp(line, "QUIT")) { out(p->fd, "205 bye\r\n"); break; }
            else out(p->fd, "500 what\r\n");
        }
    } else {
        out(p->fd, "220 ready\r\n");
        while (!line_in(p->fd, line, sizeof(line))) {
            if (!strncmp(line, "EHLO", 4)) out(p->fd, "250 smtp.test\r\n");
            else if (!strncmp(line, "MAIL", 4) || !strncmp(line, "RCPT", 4)) { out(p->fd, "250 ok\r\n"); size_t k = strlen(line); memcpy(sent + sent_used, line, k); sent_used += k; sent[sent_used++] = '\n'; }
            else if (!strcmp(line, "DATA")) { out(p->fd, "354 go\r\n"); while (!line_in(p->fd, line, sizeof(line)) && strcmp(line, ".")) { size_t k = strlen(line); if (sent_used + k + 2 < sizeof(sent)) { memcpy(sent + sent_used, line, k); sent_used += k; sent[sent_used++] = '\n'; } } out(p->fd, "250 queued\r\n"); }
            else if (!strcmp(line, "QUIT")) { out(p->fd, "221 bye\r\n"); break; }
        }
    }
    close(p->fd); free(p); return NULL;
}
static pthread_t threads[256]; static unsigned thread_count;

/* ---- fx-mail round 2: a scripted NetSurf child for the HTML view (mail_html.h), over SEQPACKET socket
 * pairs with descriptor passing, memfd surfaces and their geometry kept here by inode. ---- */
static struct { ino_t ino; struct ciuki_surface_info info; } surfaces[16]; static unsigned surface_count; static pthread_mutex_t surface_lock = PTHREAD_MUTEX_INITIALIZER;
static int fake_pair(int fds[2]) { return socketpair(AF_UNIX, SOCK_SEQPACKET, 0, fds); }
static int fake_send(int fd, const struct ciuki_message *m, uint32_t flags)
{
    struct iovec v = {(void *)m, sizeof(*m)}; char control[CMSG_SPACE(4 * sizeof(int))];
    struct msghdr h = {.msg_iov = &v, .msg_iovlen = 1};
    if (m->fd_count) {
        memset(control, 0, sizeof(control)); h.msg_control = control; h.msg_controllen = CMSG_SPACE(m->fd_count * sizeof(int));
        struct cmsghdr *c = CMSG_FIRSTHDR(&h); c->cmsg_level = SOL_SOCKET; c->cmsg_type = SCM_RIGHTS; c->cmsg_len = CMSG_LEN(m->fd_count * sizeof(int));
        memcpy(CMSG_DATA(c), m->fds, m->fd_count * sizeof(int));
    }
    return sendmsg(fd, &h, MSG_NOSIGNAL | (flags & 1 ? MSG_DONTWAIT : 0)) == (ssize_t)sizeof(*m) ? 0 : -1;
}
static int fake_recv(int fd, struct ciuki_message *m, uint32_t flags)
{
    struct iovec v = {m, sizeof(*m)}; char control[CMSG_SPACE(4 * sizeof(int))];
    struct msghdr h = {.msg_iov = &v, .msg_iovlen = 1, .msg_control = control, .msg_controllen = sizeof(control)};
    ssize_t n = recvmsg(fd, &h, flags & 1 ? MSG_DONTWAIT : 0);
    if (n <= 0) return n == 0 ? 0 : -1;
    unsigned count = 0;
    for (struct cmsghdr *c = CMSG_FIRSTHDR(&h); c; c = CMSG_NXTHDR(&h, c))
        if (c->cmsg_type == SCM_RIGHTS) { size_t k = (c->cmsg_len - CMSG_LEN(0)) / sizeof(int); memcpy(m->fds + count, CMSG_DATA(c), k * sizeof(int)); count += (unsigned)k; }
    assert(count == m->fd_count); return 1;
}
static const char *scratch_dir;
static int fake_surface(uint32_t w, uint32_t h, uint32_t format)
{
    char path[700]; snprintf(path, sizeof(path), "%s/surface-XXXXXX", scratch_dir);   /* an unlinked file stands for a surface */
    uint32_t bytes = (w * h * 4 + 4095u) & ~4095u;                      /* page-rounded, as desk_surface_valid wants */
    int fd = mkstemp(path); assert(fd >= 0 && !unlink(path) && !ftruncate(fd, (off_t)bytes));
    struct stat st; assert(!fstat(fd, &st));
    pthread_mutex_lock(&surface_lock); assert(surface_count < 16);
    surfaces[surface_count].ino = st.st_ino; surfaces[surface_count++].info = (struct ciuki_surface_info){sizeof(struct ciuki_surface_info), w, h, w * 4, format, bytes};
    pthread_mutex_unlock(&surface_lock); return fd;
}
static int fake_info(int fd, struct ciuki_surface_info *info)
{
    struct stat st; if (fstat(fd, &st)) return -1;
    pthread_mutex_lock(&surface_lock); int r = -1;
    for (unsigned i = 0; i < surface_count; i++) if (surfaces[i].ino == st.st_ino) { *info = surfaces[i].info; r = 0; }
    pthread_mutex_unlock(&surface_lock); return r;
}
static void *fake_map(int fd, int prot)
{ struct ciuki_surface_info i; if (fake_info(fd, &i)) return NULL; return mmap(NULL, i.allocation_bytes, prot == 1 ? PROT_READ : PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0); }
static int fake_unmap(void *p, size_t n) { return munmap(p, n); }
static int child_channel = -1, child_store = -1, child_click, child_click_mailto; static volatile int child_exit;
static pthread_t child_thread; static int child_state;          /* 1 window, 2 html served, 3 cid served, 4 action seen, 5 unclicked sent, 6 link sent, 7 mailto sent */
static char child_html[1024]; static unsigned child_motions, child_buttons, child_configures;
/* fx-mail round 3: the part URIs Mail listed (CIUKI_HELP_PARTS, "|" after each), the last ACTION, a copy
 * requested (the child then sends libdeskui's clipboard sequence) and the clipboard replies with result 0. */
static char child_parts[512]; static int child_last_action = -1, child_copy, child_clip_ok;
static int child_repaints;   /* fx-triwin32: RESULT 0 for a DAMAGE and a SCROLL, which carry no surface */
static void child_text(int fd, unsigned op, uint32_t token, const char *text)
{
    struct ciuki_message m; size_t n = strlen(text) + 1; assert(n <= 236);
    ciuki_help_message(&m, op, token); ciuki_wh_put32(m.data + 12, (uint32_t)n); ciuki_wh_put32(m.data + 16, 0); memcpy(m.data + 20, text, n); m.length += (uint32_t)n;
    assert(!fake_send(fd, &m, 0));
}
static size_t child_fetch(const char *url, char *out, size_t cap, char *mime)
{
    static uint32_t token; child_text(child_store, CIUKI_HELP_FETCH, ++token, url);
    struct ciuki_message m;
    for (;;) {                                                         /* round 3: the PARTS list precedes the bodies */
        while (fake_recv(child_store, &m, 0) != 1) {}
        unsigned op = ciuki_help_valid(&m) ? ciuki_wh_u32(m.data + 4) : 0;
        if (op != CIUKI_HELP_PARTS && op != CIUKI_HELP_BASE) break;   /* round 4: BASE among them (D12) */
        size_t n = strlen(child_parts); assert(ciuki_wh_u32(m.data + 16) == 0);   /* one fragment each here */
        snprintf(child_parts + n, sizeof(child_parts) - n, op == CIUKI_HELP_BASE ? "base=%s|" : "%s|", (const char *)m.data + 20);
    }
    assert(ciuki_help_valid(&m) && ciuki_wh_u32(m.data + 4) == CIUKI_HELP_BODY && ciuki_wh_u32(m.data + 8) == token && !ciuki_wh_u32(m.data + 20));
    size_t n = ciuki_wh_u32(m.data + 24); snprintf(mime, 96, "%s", (const char *)m.data + 28);
    assert(m.fd_count == 1 && n < cap); struct ciuki_surface_info i; assert(!fake_info(m.fds[0], &i) && i.allocation_bytes >= n);
    void *map = fake_map(m.fds[0], 1); assert(map && map != MAP_FAILED); memcpy(out, map, n); out[n] = 0; munmap(map, i.allocation_bytes); close(m.fds[0]);
    return n;
}
static void *child_main(void *arg)
{
    (void)arg; const unsigned w = 200, h = 120;
    int surface = fake_surface(w, h, CIUKI_SURFACE_XRGB8888); uint32_t *px = fake_map(surface, 3); assert(px && px != MAP_FAILED);
    for (unsigned y = 0; y < h; y++) for (unsigned x = 0; x < w; x++)          /* a page: white, a blue heading band, a red picture */
        px[y * w + x] = y < 24 ? 0x00336699 : (x >= 12 && x < 44 && y >= 36 && y < 68) ? 0x00cc2222 : 0x00ffffff;
    struct ciuki_message m; uint8_t b[64] = {0}; static const char title[] = "NetSurf";
    desk_put32(b, DESK_V3_OVERLAPPED); desk_put32(b + 20, w); desk_put32(b + 24, h); desk_put32(b + 28, 1); desk_put32(b + 32, sizeof(title) - 1); memcpy(b + 36, title, sizeof(title) - 1);
    desk_v3_message(&m, DESK_CREATE_WINDOW, 36 + sizeof(title) - 1, 7, 1, 1); memcpy(m.data + 16, b, 36 + sizeof(title) - 1); m.fd_count = 1; m.fds[0] = surface;
    assert(!fake_send(child_channel, &m, 0)); close(surface); munmap(px, (w * h * 4 + 4095u) & ~4095u);
    char url[256] = "", body[4096], mime[96]; int navigated = 0, result = 0;
    while (!child_exit) {
        int got = fake_recv(child_channel, &m, 1);
        if (got == 0) break;
        if (got == 1) {
            struct desk_packet p;
            if (ciuki_help_valid(&m) && ciuki_wh_u32(m.data + 4) == CIUKI_HELP_NAVIGATE) { snprintf(url, sizeof(url), "%s", (const char *)m.data + 20); navigated = 1; }
            else if (ciuki_help_valid(&m) && ciuki_wh_u32(m.data + 4) == CIUKI_HELP_ACTION && ciuki_wh_u32(m.data + 20) == CIUKI_HELP_ACTION_SHOW_BLOCKED) child_state = 4;
            else if (ciuki_help_valid(&m) && ciuki_wh_u32(m.data + 4) == CIUKI_HELP_ACTION) {   /* round 3: print, copy, select all */
                __atomic_store_n(&child_last_action, (int)ciuki_wh_u32(m.data + 20), __ATOMIC_SEQ_CST);
                if (ciuki_wh_u32(m.data + 20) == CIUKI_HELP_ACTION_COPY) child_copy = 1;
            } else if (desk_parse(&m, 0, NULL, &p)) {
                if (p.opcode == DESK_V3_CLIPBOARD_EVENT && p.clip.kind == DESK_CLIP_REPLY && !p.clip.result) __atomic_add_fetch(&child_clip_ok, 1, __ATOMIC_SEQ_CST);
                if (p.opcode == DESK_V3_RESULT && p.request == 7) {
                    result = 1; uint8_t r[DESK_SCROLL_BYTES] = {0};
                    desk_put32(r + 8, w); desk_put32(r + 12, 24); desk_v3_message(&m, DESK_DAMAGE, 16, 8, 1, 1);
                    memcpy(m.data + 16, r, 16); assert(!fake_send(child_channel, &m, 0));
                    desk_put32(r + 20, (uint32_t)-8); desk_v3_message(&m, DESK_SCROLL, sizeof(r), 9, 1, 1);
                    memcpy(m.data + 16, r, sizeof(r)); assert(!fake_send(child_channel, &m, 0));
                    m.fd_count = 0;
                } else if (p.opcode == DESK_V3_RESULT && (p.request == 8 || p.request == 9) && !p.result)
                    __atomic_add_fetch(&child_repaints, 1, __ATOMIC_SEQ_CST);
                if (p.opcode == DESK_MOTION) child_motions++;
                if (p.opcode == DESK_BUTTON) child_buttons++;
                if (p.opcode == DESK_CONFIGURE) child_configures++;
            }
            for (unsigned i = 0; i < m.fd_count; i++) close(m.fds[i]);
            continue;
        }
        if (result && child_state < 1) child_state = 1;
        if (child_copy) {                                              /* round 3: du_system_clipboard_text_set's sequence */
            static const unsigned ops[4] = {DESK_CLIP_OPEN, DESK_CLIP_EMPTY, DESK_CLIP_PUT, DESK_CLIP_CLOSE};
            static const uint8_t text[] = {'C', 0, 'a', 0, 'f', 0, 'f', 0, 0xe8, 0, ' ', 0, 0x3d, 0xd8, 0x15, 0xdc, 0, 0};   /* "Caffè 🐕" UTF-16LE */
            child_copy = 0;
            for (unsigned i = 0; i < 4; i++) {
                struct desk_clip_wire w = {.serial = 100 + i, .op = ops[i]}; int fd = -1;
                if (ops[i] == DESK_CLIP_PUT) {
                    uint32_t cw, ch; desk_clip_dims(sizeof(text), &cw, &ch); fd = fake_surface(cw, ch, CIUKI_SURFACE_XRGB8888);
                    void *map = fake_map(fd, 3); assert(map && map != MAP_FAILED); memcpy(map, text, sizeof(text)); munmap(map, (cw * ch * 4 + 4095u) & ~4095u);
                    w.format = DESK_CF_UNICODETEXT; w.bytes = sizeof(text);
                }
                assert(!desk_clip_message(&m, 3, 1, &w, fd)); assert(!fake_send(child_channel, &m, 0));
                if (fd >= 0) close(fd);
            }
        }
        if (navigated && child_state == 1) {
            assert(!strncmp(url, "thismessage:/ciuki-mail-", 24));         /* round 3: the document URI (RFC 2557 section 5) */
            child_fetch(url, body, sizeof(body), mime); assert(!strcmp(mime, "text/html; charset=utf-8"));
            snprintf(child_html, sizeof(child_html), "%s", body); child_state = 2;
            size_t n = child_fetch("cid:logo%40x.test", body, sizeof(body), mime); assert(!strcmp(mime, "image/png") && n == 8 && !memcmp(body, "\x89PNG", 4));
            child_state = 3; child_text(child_store, CIUKI_HELP_BLOCKED, 1, "http://tracker.test/pixel.gif");
        }
        if (child_state == 4) { child_text(child_store, CIUKI_HELP_OPEN, 2, "https://example.test/unclicked"); child_state = 5; }
        if (child_state == 5 && __atomic_load_n(&child_click, __ATOMIC_SEQ_CST)) { child_text(child_store, CIUKI_HELP_OPEN, 3, "https://example.test/news?id=1"); child_state = 6; }
        if (child_state == 6 && __atomic_load_n(&child_click_mailto, __ATOMIC_SEQ_CST)) { child_text(child_store, CIUKI_HELP_OPEN, 4, "mailto:ann@x.test?subject=Re%3A%20Hi"); child_state = 7; }
        struct timespec d = {0, 2000000}; nanosleep(&d, NULL);
    }
    return NULL;
}
static int fake_start(void *ctx, int channel, int store, unsigned w, unsigned h)
{ (void)ctx; (void)w; (void)h; child_channel = dup(channel); child_store = dup(store); child_exit = 0; assert(!pthread_create(&child_thread, NULL, child_main, NULL)); return 4242; }
static void fake_stop(void *ctx, int pid) { (void)ctx; assert(pid == 4242); child_exit = 1; pthread_join(child_thread, NULL); close(child_channel); close(child_store); }
static const struct mail_html_ops fake_ops = {fake_start, fake_stop, fake_pair, fake_send, fake_recv, fake_surface, fake_info, fake_map, fake_unmap, close, NULL};
static char opened_url[256];
static int fake_open_url(void *host, const char *url) { (void)host; snprintf(opened_url, sizeof(opened_url), "%s", url); return 0; }
/* fx-mail round 4 (D13): the plain-text printout handed to the host (libprint's cp_ui_text in Mail). */
static char printed_title[200], *printed_text; static size_t printed_bytes; static int printed_calls;
static void fake_print(void *host, const char *title, const char *text, size_t bytes)
{
    (void)host; printed_calls++; snprintf(printed_title, sizeof(printed_title), "%s", title);
    free(printed_text); printed_text = malloc(bytes + 1); assert(printed_text); memcpy(printed_text, text, bytes); printed_text[bytes] = 0; printed_bytes = bytes;
}
static int test_connect(void *ctx, const char *host, unsigned port, int *fd)
{
    (void)ctx; assert(!strcmp(host, port == 110 ? "pop.test" : port == 119 ? "news.test" : port == 143 ? "imap.test" : "smtp.test"));
    int sv[2]; assert(!socketpair(AF_UNIX, SOCK_STREAM, 0, sv));
    struct peer *p = malloc(sizeof(*p)); p->fd = sv[1]; p->kind = (int)port;
    assert(thread_count < 256 && !pthread_create(&threads[thread_count++], NULL, peer_main, p));
    *fd = sv[0]; return 0;
}
static void wait_job(void)
{
    for (int i = 0; i < 500 && app.job.started; i++) { struct timespec d = {0, 10000000}; nanosleep(&d, NULL); mail_tick(&app); }
    assert(!app.job.started);
}
static char open_request[200]; static int open_result;
static int fake_open(void *host, const char *path) { (void)host; snprintf(open_request, sizeof(open_request), "%s", path); return open_result; }
static void ev(int type, int id, int index) { mail_event(&ui, &(struct du_event){.type = type, .id = id, .index = index}, &app); }
static void press_dialog(unsigned button) { struct du_rect b = du_dialog_button(&ui, button); at_click(&ui, b.x + b.w / 2, b.y + b.h / 2); }
/* fx-f9update round 3 (review r2 Low 2 and Low 3): a whole received message parsed by mime.c, the round-1 name
 * \..\..\Startup\x.txt in the four spellings a sender can use (plain, quoted-string, RFC 2047 encoded-word, RFC 2231
 * filename*), names with characters Windows forbids and trailing dots or spaces. Save Attachments writes every part
 * inside the chosen folder under its cleaned name, numbered when the folder has it, and no name stops the others. */
static const char received_names[] = "From: a@x.test\r\nTo: b@x.test\r\nSubject: names\r\nMIME-Version: 1.0\r\n"
    "Content-Type: multipart/mixed; boundary=\"B\"\r\n\r\n--B\r\nContent-Type: text/plain\r\n\r\nbody\r\n"
    "--B\r\nContent-Type: application/octet-stream\r\nContent-Disposition: attachment; filename=\\..\\..\\Startup\\x.txt\r\n\r\none\r\n"
    "--B\r\nContent-Type: application/octet-stream\r\nContent-Disposition: attachment; filename=\"\\\\..\\\\..\\\\Startup\\\\x.txt\"\r\n\r\ntwo\r\n"
    "--B\r\nContent-Type: application/octet-stream\r\nContent-Disposition: attachment; filename=\"=?UTF-8?B?XC4uXC4uXFN0YXJ0dXBceC50eHQ=?=\"\r\n\r\nthree\r\n"
    "--B\r\nContent-Type: application/octet-stream\r\nContent-Disposition: attachment; filename*=UTF-8''%5C..%5C..%5CStartup%5Cx.txt\r\n\r\nfour\r\n"
    "--B\r\nContent-Type: application/pdf\r\nContent-Disposition: attachment; filename=\"Meeting 10:30.pdf\"\r\n\r\nfive\r\n"
    "--B\r\nContent-Type: application/pdf\r\nContent-Disposition: attachment; filename=\"Minutes 11:00.pdf\"\r\n\r\nsix\r\n"
    "--B\r\nContent-Type: application/pdf\r\nContent-Disposition: attachment; filename=\"invoice.pdf \"\r\n\r\nseven\r\n"
    "--B\r\nContent-Type: application/octet-stream\r\nContent-Disposition: attachment; filename=\"...\"\r\n\r\neight\r\n"
    /* fx-f9update round 4 (review r3 Low 1 and 2): a name with an emoji (U+1F389, four bytes, RFC 2231) ahead of
     * an ordinary one, a reserved device name, and a name with U+FFFF: the kernel refuses the first and the last
     * with EILSEQ, so each becomes '_' and no later attachment is lost. */
    "--B\r\nContent-Type: image/jpeg\r\nContent-Disposition: attachment; filename*=UTF-8''Festa%20%F0%9F%8E%89.jpg\r\n\r\nnine\r\n"
    "--B\r\nContent-Type: application/pdf\r\nContent-Disposition: attachment; filename=\"Agenda.pdf\"\r\n\r\nten\r\n"
    "--B\r\nContent-Type: text/plain\r\nContent-Disposition: attachment; filename=\"con.txt\"\r\n\r\neleven\r\n"
    "--B\r\nContent-Type: text/plain\r\nContent-Disposition: attachment; filename*=UTF-8''a%EF%BF%BF.txt\r\n\r\ntwelve\r\n--B--\r\n";
static unsigned folder_entries(const char *folder)
{
    DIR *d = opendir(folder); assert(d); unsigned n = 0;
    for (struct dirent *e; (e = readdir(d));) if (strcmp(e->d_name, ".") && strcmp(e->d_name, "..")) n++;
    closedir(d); return n;
}
static void saved_file(const char *folder, const char *name, const char *bytes)
{
    char path[700], got[32] = ""; snprintf(path, sizeof(path), "%s/%s", folder, name);
    FILE *f = fopen(path, "rb"); if (!f) { fprintf(stderr, "missing %s\n", path); assert(f); }
    size_t n = fread(got, 1, sizeof(got) - 1, f); fclose(f); got[n] = 0;
    assert(!strcmp(got, bytes));
}
static void save_received_names(const char *scratch)
{
    char *keep_message = app.message; size_t keep_length = app.message_length; int keep_count = app.part_count;
    struct mime_part *keep_parts = malloc(sizeof(app.parts)); assert(keep_parts); memcpy(keep_parts, app.parts, sizeof(app.parts));
    app.message = malloc(sizeof(received_names)); assert(app.message); memcpy(app.message, received_names, sizeof(received_names));
    app.message_length = sizeof(received_names) - 1;
    app.part_count = mime_parts(app.message, app.message_length, app.parts, MIME_PARTS);
    assert(app.part_count == 13);
    for (int i = 1; i <= 4; i++) assert(app.parts[i].attachment && !strcmp(app.parts[i].name, "\\..\\..\\Startup\\x.txt"));
    assert(!strcmp(app.parts[5].name, "Meeting 10:30.pdf") && !strcmp(app.parts[7].name, "invoice.pdf ") && !strcmp(app.parts[8].name, "...")
           && !strcmp(app.parts[9].name, "Festa \360\237\216\211.jpg") && !strcmp(app.parts[11].name, "con.txt") && !strcmp(app.parts[12].name, "a\357\277\277.txt"));
    char folder[700]; snprintf(folder, sizeof(folder), "%s/received-names", scratch); assert(!mkdir(folder, 0700));
    unsigned scratch_before = folder_entries(scratch);
    static const char *const first[][2] = {{"_.._.._Startup_x.txt", "one"}, {"_.._.._Startup_x (2).txt", "two"}, {"_.._.._Startup_x (3).txt", "three"},
        {"_.._.._Startup_x (4).txt", "four"}, {"Meeting 10_30.pdf", "five"}, {"Minutes 11_00.pdf", "six"}, {"invoice.pdf", "seven"}, {"attachment.bin", "eight"},
        {"Festa _.jpg", "nine"}, {"Agenda.pdf", "ten"}, {"_con.txt", "eleven"}, {"a_.txt", "twelve"}};
    static const char *const second[][2] = {{"_.._.._Startup_x (5).txt", "one"}, {"_.._.._Startup_x (8).txt", "four"}, {"Meeting 10_30 (2).pdf", "five"},
        {"Minutes 11_00 (2).pdf", "six"}, {"invoice (2).pdf", "seven"}, {"attachment (2).bin", "eight"},
        {"Festa _ (2).jpg", "nine"}, {"Agenda (2).pdf", "ten"}, {"_con (2).txt", "eleven"}, {"a_ (2).txt", "twelve"}};
    for (int round = 0; round < 2; round++) {
        ui.dialog.kind = 0;
        mail_event(&ui, &(struct du_event){.type = DU_EV_DIALOG, .id = MD_SAVE_ATTACH, .index = 0, .text = folder}, &app);
        assert(!ui.dialog.kind && !strcmp(du_get(&ui, MV_STATUS)->text, "12 attachments saved."));
        assert(folder_entries(folder) == 12u * (unsigned)(round + 1));
    }
    for (unsigned i = 0; i < sizeof(first) / sizeof(first[0]); i++) saved_file(folder, first[i][0], first[i][1]);
    for (unsigned i = 0; i < sizeof(second) / sizeof(second[0]); i++) saved_file(folder, second[i][0], second[i][1]);
    /* Nothing was written beside the chosen folder or above it. */
    struct stat st; char path[800];
    assert(folder_entries(scratch) == scratch_before);
    snprintf(path, sizeof(path), "%s/Startup", scratch); assert(stat(path, &st));
    snprintf(path, sizeof(path), "%s/../Startup", scratch); assert(stat(path, &st));
    snprintf(path, sizeof(path), "%s/../../Startup", scratch); assert(stat(path, &st));
    /* The cleaning rule itself, including names the message above does not carry. */
    static const char *const rule[][2] = {{"Report?.doc", "Report_.doc"}, {"a*b<c>d|e\"f.txt", "a_b_c_d_e_f.txt"}, {"  lead.txt", "lead.txt"},
        {"dots...", "dots"}, {".", "attachment.bin"}, {"..", "attachment.bin"}, {" . ", "attachment.bin"}, {"", "attachment.bin"},
        {"tab\there.txt", "tab_here.txt"}, {"del\177.txt", "del_.txt"}, {"caf\303\251.txt", "caf\303\251.txt"}, {"bad\377\300\200.txt", "bad___.txt"},
        {"sur\355\240\200.txt", "sur___.txt"}, {"cut\342\202", "cut__"}, {".profile", ".profile"}, {"E:\\x.txt", "E__x.txt"},
        /* round 4: not UCS-2 (U+1F389, U+10000, U+10FFFF, U+FFFE, U+FFFF), and the neighbours that are (U+FFFD, U+E000, U+07FF) */
        {"a\360\237\216\211.jpg", "a_.jpg"}, {"\360\220\200\200x", "_x"}, {"x\364\217\277\277", "x_"}, {"a\357\277\276.txt", "a_.txt"},
        {"a\357\277\277.txt", "a_.txt"}, {"a\357\277\275.txt", "a\357\277\275.txt"}, {"a\356\200\200.txt", "a\356\200\200.txt"},
        {"a\337\277.txt", "a\337\277.txt"}, {"\360\237\216\211\360\237\216\211", "__"}, {"\360\237\216", "___"}, {"\364\220\200\200.txt", "____.txt"},
        /* round 4: reserved device names, with or without an extension, any case, after the trailing dots and spaces are gone */
        {"CON", "_CON"}, {"con.txt", "_con.txt"}, {"PRN.", "_PRN"}, {"Aux .tar.gz", "_Aux .tar.gz"}, {"nul .txt", "_nul .txt"}, {"NUL.tar.gz", "_NUL.tar.gz"},
        {"COM1.pdf", "_COM1.pdf"}, {"com9", "_com9"}, {"LPT1", "_LPT1"}, {"lpt9.x", "_lpt9.x"}, {"CON  ", "_CON"}, {"  nul", "_nul"},
        {"COM0.txt", "COM0.txt"}, {"COM10.txt", "COM10.txt"}, {"LPT.txt", "LPT.txt"}, {"Console.txt", "Console.txt"}, {"xCON.txt", "xCON.txt"},
        {"NUL:x", "NUL_x"}, {"CON/x.txt", "CON_x.txt"}, {"a.con", "a.con"}};
    for (unsigned i = 0; i < sizeof(rule) / sizeof(rule[0]); i++) {
        char out[128]; mail_attachment_clean_name(rule[i][0], out, sizeof(out));
        if (strcmp(out, rule[i][1])) { fprintf(stderr, "clean %s -> %s\n", rule[i][0], out); assert(0); }
    }
    { char out[16]; mail_attachment_clean_name("abcdefghijklmn\303\251", out, sizeof(out)); assert(!strcmp(out, "abcdefghijklmn")); }   /* a whole character */
    /* round 4: the '_' of a reserved name needs room, so the cut drops a whole character and never leaves a trailing dot */
    { char out[16]; mail_attachment_clean_name("con.abcdefghijklmnopq", out, sizeof(out)); assert(!strcmp(out, "_con.abcdefghij"));
      mail_attachment_clean_name("con.abcdefghi.jk", out, sizeof(out)); assert(!strcmp(out, "_con.abcdefghi"));
      mail_attachment_clean_name("con.abcdefghi\303\251z", out, sizeof(out)); assert(!strcmp(out, "_con.abcdefghi"));
      mail_attachment_clean_name("nul.abcdefghij\303\251", out, sizeof(out)); assert(!strcmp(out, "_nul.abcdefghij")); }
    { char out[24]; assert(!mail_attachment_numbered(".profile", 2, out, sizeof(out)) && !strcmp(out, ".profile (2)"));
      assert(!mail_attachment_numbered("a.tar.gz", 3, out, sizeof(out)) && !strcmp(out, "a.tar (3).gz"));
      assert(!mail_attachment_numbered("plain", 1, out, sizeof(out)) && !strcmp(out, "plain"));
      assert(mail_attachment_numbered("abcdefghijklmnopqrst.txt", 2, out, sizeof(out)) == -ENAMETOOLONG); }
    /* fx-f9update round 5 (review r4 finding 3): a name that makes the path too long loses characters at the end of
     * its base name (extension kept) and is tried again; one that cannot fit at all is skipped and the rest are saved. */
    { static const struct { const char *in; size_t max; int result; const char *out; } cut[] = {
          {"short.txt", 20, 0, "short.txt"}, {"abcdefgh.txt", 9, 0, "abcde.txt"}, {"console.txt", 7, 0, "co.txt"},
          {"COM1x.pdf", 8, 0, "COM.pdf"}, {"abc\303\251def.txt", 8, 0, "abc.txt"}, {"ab  cd", 4, 0, "ab"}, {".profile", 4, 0, ".pro"},
          {"x.verylongext", 5, -ENAMETOOLONG, "x.verylongext"}, {"a.tar.gz", 3, -ENAMETOOLONG, "a.tar.gz"}, {"a.tar.gz", 4, 0, "a.gz"},
          {"...", 1, -ENAMETOOLONG, "..."}, {"aux.txt", 6, 0, "au.txt"}};
      for (unsigned i = 0; i < sizeof(cut) / sizeof(cut[0]); i++) {
          char name[64]; snprintf(name, sizeof(name), "%s", cut[i].in);
          int r = mail_attachment_shorten(name, cut[i].max);
          if (r != cut[i].result || strcmp(name, cut[i].out)) { fprintf(stderr, "shorten %s %zu -> %d %s\n", cut[i].in, cut[i].max, r, name); assert(0); }
      } }
    { char deep[700]; int k = snprintf(deep, sizeof(deep), "%s/received-long", scratch); assert(k > 0 && k < 500);
      size_t len = (size_t)k, base = len;
      while (600 - len > 101) { memset(deep + len, 'd', 101); deep[len] = '/'; len += 101; }
      if (600 - len >= 2) { memset(deep + len, 'd', 600 - len); deep[len] = '/'; len = 600; } else if (600 - len == 1) deep[len++] = 'd';
      deep[len] = 0; assert(strlen(deep) == 600);
      for (size_t i = base; i <= len; i++) if (i == base || i == len || deep[i] == '/') { char c = deep[i]; deep[i] = 0; assert(!mkdir(deep, 0700)); deep[i] = c; }
      char five[128], six[128]; memset(five, 'L', 110); memcpy(five + 110, ".pdf", 5); memcpy(six, "x.", 2); memset(six + 2, 'e', 100); six[102] = 0;
      snprintf(app.parts[5].name, sizeof(app.parts[5].name), "%s", five); snprintf(app.parts[6].name, sizeof(app.parts[6].name), "%s", six);
      char expected[2][128]; memset(expected[0], 'L', 94); memcpy(expected[0] + 94, ".pdf", 5); memset(expected[1], 'L', 90); memcpy(expected[1] + 90, " (2).pdf", 9);
      for (int round = 0; round < 2; round++) {
          ui.dialog.kind = 0;
          mail_event(&ui, &(struct du_event){.type = DU_EV_DIALOG, .id = MD_SAVE_ATTACH, .index = 0, .text = deep}, &app);
          assert(ui.dialog.kind);   /* the extension that cannot fit is reported, after the others are saved */
          assert(folder_entries(deep) == 11u * (unsigned)(round + 1));
          saved_file(deep, expected[round], "five");
          char path[800]; snprintf(path, sizeof(path), "%s/%s", deep, expected[round]); assert(strlen(path) <= 699);
      }
      saved_file(deep, "Agenda (2).pdf", "ten"); saved_file(deep, "a_ (2).txt", "twelve");
      ui.dialog.kind = 0; }
    free(app.message); app.message = keep_message; app.message_length = keep_length; app.part_count = keep_count;
    memcpy(app.parts, keep_parts, sizeof(app.parts)); free(keep_parts);
}
static void shot(const char *name) { du_render(&ui); at_save(renders, name, &ui); }
static unsigned find_node(const char *folder) { for (unsigned i = 0; i < app.node_count; i++) if (!strcmp(app.nodes[i].folder, folder)) return i; assert(0); return 0; }
int main(int argc, char **argv)
{
    assert(argc == 3); const char *scratch = argv[1]; renders = argv[2]; scratch_dir = scratch;
    char root[600], book[600]; snprintf(root, sizeof(root), "%s/Mail", scratch); snprintf(book, sizeof(book), "%s/Book", scratch); assert(!mkdir(book, 0700));
    struct people_contact ann = {"Ann Devon", "ann@x.test", "555 0101", "first=Ann\tlast=Devon\thphone=555 0199", 0};
    assert(!people_change(book, NULL, &ann));
    { struct mail_store s; assert(!store_open(&s, root));
      struct mail_account acc[2] = {{.id = "mail1", .name = "Ciuki Mail", .kind = MAIL_ACCOUNT_MAIL, .server = "pop.test", .port = 110, .smtp = "smtp.test", .smtp_port = 25,
          .user = "owner", .display = "Owner", .email = "owner@x.test"}, {.id = "news1", .name = "Ciuki News", .kind = MAIL_ACCOUNT_NEWS, .server = "news.test", .port = 119}};
      assert(!store_accounts_save(&s, acc, 2));
      assert(!store_subscribe(&s, "news1", "alt.test", 1));
      char dir[600], path[700]; assert(!store_news_dir(&s, "news1", NULL, dir, sizeof(dir))); snprintf(path, sizeof(path), "%s/groups.txt", dir);
      FILE *f = fopen(path, "w"); assert(f); fputs("alt.test\ncomp.os.misc\nit.comp.retrocomputing\n", f); fclose(f); }
    mail_connector = test_connect;
    du_init(&ui, pixels, MAIL_W, MAIL_H);
    { char clip[700]; snprintf(clip, sizeof(clip), "%s/text.clip", scratch); assert(!du_clipboard_path(clip)); }   /* round 3: Copy */
    assert(!mail_open(&app, root, book)); app.documents = scratch;
    mail_attach(&app, &ui);
    assert(app.account_count == 2 && app.node_count == 8 && !strcmp(app.nodes[1].folder, "Inbox") && app.nodes[7].kind == NODE_GROUP);
    assert(!strcmp(du_get(&ui, MV_STATUS)->text, "0 messages"));
    shot("mail-empty");
    /* Send and Receive asks once for each mail account's password, then runs on the worker. */
    ev(DU_EV_ACTIVATE, MC_SEND_RECEIVE, 0);
    assert(ui.dialog.kind && ui.dialog.items[5].secret && app.pending_job == JOB_SEND_RECEIVE);
    du_set_text(&ui.dialog.items[5], "secret"); shot("mail-password");
    press_dialog(0);
    assert(!ui.dialog.kind && app.have_password[0] && !strcmp(app.passwords[0], "secret") && app.job.started);
    wait_job();
    assert(app.list_count == 2 && !strcmp(app.list[0].subject, "Holiday photos") && !strcmp(app.list[0].from, "Ann Devon") && app.list[0].attachments);
    assert(strstr(app.nodes[1].label, "(2)"));
    ev(DU_EV_SELECT, MV_LIST, 0);
    assert(app.message && strstr(app.preview.text, "photos from the lake") && strstr(du_get(&ui, MV_ATTACHED)->text, "lake.png"));
    assert(strstr(app.nodes[1].label, "(1)") && (app.list[0].flags & MAIL_FLAG_READ));
    assert(!(app.file_items[5].flags & DU_ITEM_DISABLED));   /* Save Attachments (round 4 added Rename Folder before it) */
    shot("mail-inbox");
    /* Save Attachments writes the decoded bytes and never replaces an existing file. */
    mail_event(&ui, &(struct du_event){.type = DU_EV_DIALOG, .id = MD_SAVE_ATTACH, .index = 0, .text = scratch}, &app);
    { char path[700]; snprintf(path, sizeof(path), "%s/lake.png", scratch); FILE *f = fopen(path, "rb"); assert(f); unsigned char b[16]; assert(fread(b, 1, 16, f) == 8 && b[0] == 0x89 && b[1] == 'P'); fclose(f); }
    ui.dialog.kind = 0;
    /* fx-f9update round 2 (review r1 finding 1): a received name with a backslash, a colon or a control
     * character is never joined under the folder (the C runtime respells E:\... paths; mime.c keeps '\').
     * On Linux these names are plain files, so the check is that the raw name never appears. Round 3 (review
     * r2 Low 2): Mail saves the name with each forbidden character replaced by '_'. */
    { char keep[128]; snprintf(keep, sizeof(keep), "%s", app.parts[1].name);
      static const char *const unsafe[][2] = {{"\\..\\..\\Startup\\x.txt", "_.._.._Startup_x.txt"}, {"..\\up.txt", ".._up.txt"},
          {"C:x.txt", "C_x.txt"}, {"E:\\x.txt", "E__x.txt"}, {"a\001b.txt", "a_b.txt"}, {"a|b.txt", "a_b.txt"}};
      for (unsigned i = 0; i < sizeof(unsafe) / sizeof(unsafe[0]); i++) {
          { char clean[128]; mail_attachment_clean_name(unsafe[i][0], clean, sizeof(clean)); assert(!strcmp(clean, unsafe[i][1])); }
          snprintf(app.parts[1].name, sizeof(app.parts[1].name), "%s", unsafe[i][0]);
          mail_event(&ui, &(struct du_event){.type = DU_EV_DIALOG, .id = MD_SAVE_ATTACH, .index = 0, .text = scratch}, &app);
          assert(!ui.dialog.kind);
          char path[700]; struct stat st;
          snprintf(path, sizeof(path), "%s/%s", scratch, unsafe[i][1]); assert(!stat(path, &st) && st.st_size == 8 && !unlink(path));
          snprintf(path, sizeof(path), "%s/%s", scratch, unsafe[i][0]); assert(stat(path, &st));
          snprintf(path, sizeof(path), "%s/attachment.bin", scratch); assert(stat(path, &st));
          ui.dialog.kind = 0;
      }
      save_received_names(scratch);
      /* Round 5 (review r4 finding 2): the strict check of round 2 is gone; the live rule is the cleaner Save and Open use. */
      { static const char *const live[][2] = {{"lake.png", "lake.png"}, {"notes v2 (final).txt", "notes v2 (final).txt"}, {"..", "attachment.bin"},
            {".hidden", ".hidden"}, {"a/b", "a_b"}, {"", "attachment.bin"}};
        for (unsigned i = 0; i < sizeof(live) / sizeof(live[0]); i++) { char clean[128]; mail_attachment_clean_name(live[i][0], clean, sizeof(clean)); assert(!strcmp(clean, live[i][1])); } }
      const char *was_temp = app.temp; int (*was_open)(void *, const char *) = app.open_file;
      app.temp = scratch; app.open_file = fake_open; open_request[0] = 0;
      app.temp = was_temp; app.open_file = was_open;
      snprintf(app.parts[1].name, sizeof(app.parts[1].name), "%s", keep); }
    /* fx-mail: File > Open Attachment (one attachment: no list) writes a private temporary copy and asks the shell to open it. */
    { char temp[700]; snprintf(temp, sizeof(temp), "%s/Temp", scratch); assert(!mkdir(temp, 0700));
      app.temp = temp; app.open_file = fake_open; open_result = 0;
      assert(!(app.file_items[5].flags & DU_ITEM_DISABLED) && app.file_items[5].id == MC_OPEN_ATTACH && app.file_items[6].id == MC_SAVE_ATTACH);
      ev(DU_EV_ACTIVATE, MC_OPEN_ATTACH, 0);
      assert(!ui.dialog.kind && open_request[0] && !strcmp(open_request, app.opened) && mail_attachment_open_path(temp, open_request));
      assert(!strncmp(open_request, temp, strlen(temp)) && strstr(open_request, "/ciuki-mail-") && !strcmp(strrchr(open_request, '/'), "/lake.png"));
      struct stat st; assert(!stat(open_request, &st) && (st.st_mode & 0777) == 0600 && st.st_size == 8);
      char dir[200]; snprintf(dir, sizeof(dir), "%.*s", (int)(strrchr(open_request, '/') - open_request), open_request);
      assert(!stat(dir, &st) && (st.st_mode & 0777) == 0700);
      /* The desktop refusing the launch removes the copy; a program type is never written or opened. */
      open_request[0] = 0; open_result = -EPERM;
      assert(mail_open_attachment(&app, 1) == -EPERM && open_request[0]);
      assert(stat(open_request, &st) && stat(dir, &st) == 0);   /* the earlier copy stays, the refused one is gone */
      open_result = 0; open_request[0] = 0;
      char keep[128]; snprintf(keep, sizeof(keep), "%s", app.parts[1].name);
      snprintf(app.parts[1].name, sizeof(app.parts[1].name), "lake.png.exe");
      ev(DU_EV_ACTIVATE, MC_OPEN_PART + 1, 0); assert(ui.dialog.kind && !open_request[0]); shot("mail-open-blocked"); ui.dialog.kind = 0;
      snprintf(app.parts[1].name, sizeof(app.parts[1].name), "README");
      assert(mail_open_attachment(&app, 1) == -EPERM && !open_request[0]);
      assert(mail_open_attachment(&app, 0) == -EINVAL);                      /* the text body is not an attachment */
      /* fx-f9update round 4 (review r3, Open Attachment): the temporary copy gets the cleaned name Save Attachments
       * writes, so a name Save accepts also opens; the program and script rule applies to the written name. */
      { static const struct { const char *name; int result; const char *file; } open_names[] = {
            {"E:\\x.txt", 0, "E__x.txt"}, {"Meeting 10:30.pdf", 0, "Meeting 10_30.pdf"}, {"invoice.pdf ", 0, "invoice.pdf"}, {"con.txt", 0, "_con.txt"},
            {"Aux .tar.gz", 0, "_Aux .tar.gz"}, {"Festa \360\237\216\211.jpg", 0, "Festa _.jpg"}, {"a\357\277\277.txt", 0, "a_.txt"},
            {"a<b>|c?.txt", 0, "a_b__c_.txt"}, {"", 0, "attachment.bin"}, {"\\..\\..\\Startup\\x.png", 0, "_.._.._Startup_x.png"},
            {"nul", -EPERM, NULL}, {"run.exe ", -EPERM, NULL}, {"run.exe.", -EPERM, NULL}, {"E:\\run.exe", -EPERM, NULL},
            {"x\\y.vbs", -EPERM, NULL}, {"Festa \360\237\216\211", -EPERM, NULL},
            {".hidden.txt", -EINVAL, NULL}, {".profile", -EINVAL, NULL}, {"..\\up.txt", -EINVAL, NULL}, {"...", 0, "attachment.bin"},
            /* fx-regcase (owner decision 2026-12-18): the registry compares names as Windows does
             * (sdk/libreg/upcase.h), and no non-ASCII character equals an ASCII letter, so these round-5 spellings
             * (U+017F, U+212A, U+FB05, U+FB06) are not .js, .vbs, .lnk or .desktop: no HKCR program, script or
             * shortcut type resolves them and they open as ordinary files. ASCII case still matches. */
            {"invoice.j\305\277", 0, "invoice.j\305\277"}, {"x.vb\305\277", 0, "x.vb\305\277"}, {"x.w\305\277f", 0, "x.w\305\277f"},
            {"x.m\305\277i", 0, "x.m\305\277i"}, {"x.j\305\277e", 0, "x.j\305\277e"}, {"x.\305\277h", 0, "x.\305\277h"},
            {"x.ln\342\204\252", 0, "x.ln\342\204\252"}, {"x.\342\204\252sh", 0, "x.\342\204\252sh"}, {"x.m\357\254\205", 0, "x.m\357\254\205"},
            {"x.p\357\254\206", 0, "x.p\357\254\206"}, {"x.\305\277\305\277\305\277", 0, "x.\305\277\305\277\305\277"},
            {"x.J\305\277", 0, "x.J\305\277"}, {"x.j\305\233", 0, "x.j\305\233"}, {"x.DE\305\277\342\204\252TOP", 0, "x.DE\305\277\342\204\252TOP"},
            {"x.JS", -EPERM, NULL}, {"x.vBs", -EPERM, NULL}, {"x.LnK", -EPERM, NULL}, {"x.DeskTop", -EPERM, NULL}};
        for (unsigned i = 0; i < sizeof(open_names) / sizeof(open_names[0]); i++) {
            snprintf(app.parts[1].name, sizeof(app.parts[1].name), "%s", open_names[i].name);
            open_request[0] = 0; unsigned entries = folder_entries(temp);
            int r = mail_open_attachment(&app, 1);
            if (r != open_names[i].result) { fprintf(stderr, "open %s -> %d\n", open_names[i].name, r); assert(0); }
            if (!open_names[i].file) { assert(!open_request[0] && folder_entries(temp) == entries); continue; }   /* nothing written, no empty folder */
            assert(open_request[0] && !strcmp(open_request, app.opened) && mail_attachment_open_path(temp, open_request));
            if (strcmp(strrchr(open_request, '/') + 1, open_names[i].file)) { fprintf(stderr, "open %s -> %s\n", open_names[i].name, open_request); assert(0); }
            assert(!stat(open_request, &st) && st.st_size == 8 && folder_entries(temp) == entries + 1);
        }
        snprintf(app.parts[1].name, sizeof(app.parts[1].name), "%s", keep); open_request[0] = 0; }
      snprintf(app.parts[1].name, sizeof(app.parts[1].name), "%s", keep);
      /* The shared admission rule. */
      char path[300];
      snprintf(path, sizeof(path), "%s/ciuki-mail-Ab3x9Z/photo.jpg", temp); assert(mail_attachment_open_path(temp, path));
      snprintf(path, sizeof(path), "%s/ciuki-mail-Ab3x9Z/photo.EXE", temp); assert(!mail_attachment_open_path(temp, path));
      snprintf(path, sizeof(path), "%s/ciuki-mail-Ab3x9Z/a.txt.", temp); assert(!mail_attachment_open_path(temp, path));
      snprintf(path, sizeof(path), "%s/ciuki-mail-Ab3x9/x.txt", temp); assert(!mail_attachment_open_path(temp, path));
      snprintf(path, sizeof(path), "%s/ciuki-mail-Ab3x9Z/../x.txt", temp); assert(!mail_attachment_open_path(temp, path));
      snprintf(path, sizeof(path), "%s/ciuki-mail-Ab3x9Z/d/x.txt", temp); assert(!mail_attachment_open_path(temp, path));
      snprintf(path, sizeof(path), "%s/ciuki-mail-Ab3x9Z/.hidden.txt", temp); assert(!mail_attachment_open_path(temp, path));
      snprintf(path, sizeof(path), "/Documents/ciuki-mail-Ab3x9Z/x.txt"); assert(!mail_attachment_open_path(temp, path));
      assert(mail_attachment_blocked("run.vbs") && mail_attachment_blocked("noext") && mail_attachment_blocked(".png") && !mail_attachment_blocked("notes.txt"));
      /* Round 5: the desktop admission shares the registry's comparison with Mail; fx-regcase: as on Windows, a
       * non-ASCII spelling is not the ASCII type, an ASCII case variant is. */
      snprintf(path, sizeof(path), "%s/ciuki-mail-Ab3x9Z/invoice.j\305\277", temp); assert(mail_attachment_open_path(temp, path));
      snprintf(path, sizeof(path), "%s/ciuki-mail-Ab3x9Z/x.ln\342\204\252", temp); assert(mail_attachment_open_path(temp, path));
      snprintf(path, sizeof(path), "%s/ciuki-mail-Ab3x9Z/invoice.Js", temp); assert(!mail_attachment_open_path(temp, path));
      snprintf(path, sizeof(path), "%s/ciuki-mail-Ab3x9Z/x.LNK", temp); assert(!mail_attachment_open_path(temp, path));
      snprintf(path, sizeof(path), "%s/ciuki-mail-Ab3x9Z/x.j\305\233", temp); assert(mail_attachment_open_path(temp, path));
      /* Round 5 (review r4 finding 3): a name too long for the temporary path is shortened, its extension kept. */
      { char keep_name[128]; snprintf(keep_name, sizeof(keep_name), "%s", app.parts[1].name);
        char longname[128]; for (int i = 0; i < 120; i++) longname[i] = "VeryLong"[i % 8]; memcpy(longname + 120, ".txt", 5);
        snprintf(app.parts[1].name, sizeof(app.parts[1].name), "%s", longname); open_request[0] = 0;
        assert(!mail_open_attachment(&app, 1) && open_request[0] && strlen(open_request) <= MAIL_OPEN_PATH_MAX && mail_attachment_open_path(temp, open_request));
        const char *base = strrchr(open_request, '/') + 1; size_t b = strlen(base);
        assert(b > 4 && b < 124 && !strcmp(base + b - 4, ".txt") && !strncmp(base, longname, b - 4));
        snprintf(app.parts[1].name, sizeof(app.parts[1].name), "%s", keep_name); open_request[0] = 0; }
      app.temp = NULL; app.open_file = NULL; }
    /* Reply All quotes the text and leaves this account out of Cc. */
    ev(DU_EV_ACTIVATE, MC_REPLY_ALL, 0);
    assert(app.mode == MAIL_COMPOSE && !strcmp(du_get(&ui, MV_C_TO)->text, "Ann Devon <ann@x.test>") && !strcmp(du_get(&ui, MV_C_CC)->text, "bob@x.test"));
    assert(!strcmp(du_get(&ui, MV_C_SUBJECT)->text, "Re: Holiday photos") && strstr(app.body.text, "> Here are the photos") && !strcmp(app.reply_id, "<m1@x.test>"));
    shot("mail-compose");
    ev(DU_EV_ACTIVATE, MV_C_CANCEL, 0); assert(app.mode == MAIL_BROWSE);
    /* New message: Check Names resolves "ann" from the Address Book, an attachment is added, Send moves it through the Outbox. */
    ev(DU_EV_ACTIVATE, MC_NEW_MAIL, 0);
    du_set_text(du_get(&ui, MV_C_TO), "ann"); du_set_text(du_get(&ui, MV_C_BCC), "hidden@x.test"); du_set_text(du_get(&ui, MV_C_SUBJECT), "Re: pizza");
    du_ta_set_text(&app.body, "See you there.\n.\n", 17);
    ev(DU_EV_ACTIVATE, MV_C_CHECK, 0); assert(!strcmp(du_get(&ui, MV_C_TO)->text, "Ann Devon <ann@x.test>"));
    char attach[700]; snprintf(attach, sizeof(attach), "%s/menu.txt", scratch); FILE *f = fopen(attach, "w"); fputs("margherita\n", f); fclose(f);
    mail_event(&ui, &(struct du_event){.type = DU_EV_DIALOG, .id = MD_ATTACH, .index = 0, .text = attach}, &app);
    assert(app.attachment_count == 1 && strstr(du_get(&ui, MV_C_ATTACHED)->text, "menu.txt"));
    shot("mail-compose-new");
    ev(DU_EV_ACTIVATE, MV_C_SEND, 0); if (app.mode != MAIL_BROWSE) fprintf(stderr, "send refused: %s\n", ui.dialog.text); assert(app.mode == MAIL_BROWSE); wait_job();
    assert(strstr(sent, "RCPT TO:<ann@x.test>\nRCPT TO:<hidden@x.test>\n") && strstr(sent, "Subject: Re: pizza") && !strstr(sent, "Bcc:") && strstr(sent, "\n..\n") && strstr(sent, "menu.txt"));
    mail_select_node(&app, (int)find_node("Sent Items")); assert(app.list_count == 1 && !strcmp(app.list[0].from, "Ann Devon"));
    mail_select_node(&app, (int)find_node("Outbox")); assert(app.list_count == 0);
    /* Drafts keep the message and reopen it in the composer. */
    ev(DU_EV_ACTIVATE, MC_NEW_MAIL, 0); du_set_text(du_get(&ui, MV_C_TO), "carl@x.test"); du_set_text(du_get(&ui, MV_C_SUBJECT), "Draft");
    ev(DU_EV_ACTIVATE, MV_C_DRAFT, 0); mail_select_node(&app, (int)find_node("Drafts")); assert(app.list_count == 1);
    ev(DU_EV_OPEN, MV_LIST, 0); assert(app.mode == MAIL_COMPOSE && !strcmp(du_get(&ui, MV_C_TO)->text, "carl@x.test") && app.compose_draft[0]);
    ev(DU_EV_ACTIVATE, MV_C_CANCEL, 0);
    /* fx-gap61 G3 round 2: File > Send of Paint and WordPad starts a message with the file attached and its name as the subject. */
    { char doc[700]; snprintf(doc, sizeof(doc), "%s/Letter.rtf", scratch); FILE *g = fopen(doc, "w"); assert(g); fputs("{\\rtf1 sent from WordPad}", g); fclose(g);
      mail_compose_attach(&app, doc);
      assert(app.mode == MAIL_COMPOSE && app.attachment_count == 1 && !strcmp(du_get(&ui, MV_C_SUBJECT)->text, "Letter.rtf") &&
             strstr(du_get(&ui, MV_C_ATTACHED)->text, "Letter.rtf") && !du_get(&ui, MV_C_TO)->text[0] && du_focused(&ui) == MV_C_TO);
      shot("mail-compose-send");
      du_set_text(du_get(&ui, MV_C_TO), "carl@x.test"); sent[0] = 0; sent_used = 0;
      ev(DU_EV_ACTIVATE, MV_C_SEND, 0); assert(app.mode == MAIL_BROWSE); wait_job();
      assert(strstr(sent, "RCPT TO:<carl@x.test>") && strstr(sent, "Subject: Letter.rtf") && strstr(sent, "filename=\"Letter.rtf\"") && strstr(sent, "application/rtf"));
      remove(doc); }
    /* Delete moves to Deleted Items. */
    mail_select_node(&app, (int)find_node("Inbox")); ev(DU_EV_SELECT, MV_LIST, 1); ev(DU_EV_ACTIVATE, MC_DELETE, 0);
    assert(app.list_count == 1); mail_select_node(&app, (int)find_node("Deleted Items")); assert(app.list_count == 1);
    /* Add Sender, then the Address Book panel and a new contact. */
    mail_select_node(&app, (int)find_node("Inbox")); ev(DU_EV_SELECT, MV_LIST, 0); ev(DU_EV_ACTIVATE, MC_ADD_SENDER, 0);
    assert(strstr(du_get(&ui, MV_STATUS)->text, "already has"));
    ev(DU_EV_ACTIVATE, MC_ADDRESS_BOOK, 0); assert(app.mode == MAIL_BOOK && app.book_count == 1 && !strcmp(app.book_items[0].text[3], "555 0199"));
    shot("mail-addressbook");
    ev(DU_EV_ACTIVATE, MV_A_NEW, 0); assert(ui.dialog.kind);
    du_set_text(&ui.dialog.items[5], "Zo\xc3\xab Example"); du_set_text(&ui.dialog.items[7], "zoe@x.test"); du_set_text(&ui.dialog.items[23], "06 555 1234");
    du_set_text(&ui.dialog.items[27], "Met at the LAN party");
    shot("mail-contact");
    press_dialog(0); assert(!ui.dialog.kind && app.book_count == 2);
    assert(app.book->count == 2 && strstr(app.book->contact[1].extra, "notes=Met at the LAN party") && !strcmp(app.book->contact[1].phone, "06 555 1234"));
    /* Round 3: a group of two contacts and an address; sending to its name expands it. */
    assert(!du_get(&ui, MV_A_GROUP)->hidden);
    ev(DU_EV_ACTIVATE, MV_A_GROUP, 0); assert(ui.dialog.id == MD_GROUP);
    du_set_text(&ui.dialog.items[5], "LAN party"); du_set_text(&ui.dialog.items[7], "Ann, Nobody");
    press_dialog(0); assert(ui.dialog.kind && ui.dialog.id == MD_GROUP && strstr(ui.dialog.items[8].text, "Nobody"));
    du_set_text(&ui.dialog.items[7], "Ann, Zo\xc3\xab Example, carl@y.test");
    shot("mail-group");
    press_dialog(0); assert(!ui.dialog.kind && app.group_total == 1 && app.groups[0].count == 3 && app.book_count == 3 && !strcmp(app.book_items[2].text[0], "LAN party"));
    ev(DU_EV_SELECT, MV_A_LIST, 2); ev(DU_EV_ACTIVATE, MV_A_MAIL, 0); assert(app.mode == MAIL_COMPOSE && !strcmp(du_get(&ui, MV_C_TO)->text, "LAN party"));
    du_set_text(du_get(&ui, MV_C_SUBJECT), "Saturday"); assert(!mail_send_compose(&app, 0));
    { struct mail_summary *out; unsigned n; char *m; size_t len; char to[600];
      assert(!store_list(&app.store, "Outbox", &out, &n) && n == 1 && !store_read(&app.store, "Outbox", out[0].file, &m, &len)); free(out);
      assert(!mime_header(m, len, "To", to, sizeof(to)) && strstr(to, "ann@x.test") && strstr(to, "zoe@x.test") && strstr(to, "carl@y.test")); free(m); }
    if (app.job.started) { app.cancel = 1; wait_job(); ui.dialog.kind = 0; }
    ev(DU_EV_ACTIVATE, MC_ADDRESS_BOOK, 0); ev(DU_EV_SELECT, MV_A_LIST, 2); ev(DU_EV_ACTIVATE, MV_A_DELETE, 0); assert(app.group_total == 0 && app.book_count == 2);
    ev(DU_EV_ACTIVATE, MV_A_CLOSE, 0); assert(app.mode == MAIL_BROWSE);
    /* Account dialog: invalid input keeps it open with a message; a news account is added. */
    ev(DU_EV_ACTIVATE, MC_ADD_NEWS, 0); assert(ui.dialog.kind);
    shot("mail-account");
    press_dialog(0); assert(ui.dialog.kind && ui.dialog.items[18].text[0]);
    du_set_text(&ui.dialog.items[5], "Retro News"); du_set_text(&ui.dialog.items[7], "news.retro.test");
    press_dialog(0); assert(!ui.dialog.kind && app.account_count == 3 && !strcmp(app.accounts[2].id, "news2") && app.accounts[2].port == 119);
    /* Newsgroups panel: the cached list with the subscription marks. */
    mail_select_node(&app, (int)find_node("News/news1/alt.test"));
    if (app.job.started) { app.cancel = 1; wait_job(); ui.dialog.kind = 0; }
    ev(DU_EV_ACTIVATE, MC_NEWSGROUPS, 0); assert(app.mode == MAIL_BOOK && app.book_count == 3 && !strcmp(app.book_items[0].text[1], "Yes"));
    ev(DU_EV_SELECT, MV_A_LIST, 1); ev(DU_EV_ACTIVATE, MV_A_NEW, 0); assert(!strcmp(app.book_items[1].text[1], "Yes"));
    shot("mail-newsgroups");
    ev(DU_EV_ACTIVATE, MV_A_CLOSE, 0);
    assert(app.node_count == 10);
    /* NW-9 round 3: an IMAP account with SSL. On the usual ports the box means STARTTLS, elsewhere TLS from the start;
     * the port follows the server type. Its cached mailboxes appear under the account. */
    ev(DU_EV_ACTIVATE, MC_ACCOUNTS, 0); assert(ui.dialog.kind && ui.dialog.items[22].count == 2);
    du_set_text(&ui.dialog.items[5], "Ciuki IMAP"); du_set_text(&ui.dialog.items[7], "imap.test"); du_set_text(&ui.dialog.items[13], "me@x.test");
    du_set_text(&ui.dialog.items[17], "smtp.test"); du_set_text(&ui.dialog.items[19], "465");
    ui.dialog.items[22].value = 1; ui.dialog.items[23].value = 1; ui.dialog.items[24].value = 1;
    assert(ui.dialog.items[25].kind == DU_CHECKBOX && !ui.dialog.items[25].value);   /* round 3 (D6): Log on using Secure Password Authentication */
    shot("mail-account-imap");
    press_dialog(0); assert(!ui.dialog.kind && app.account_count == 4);
    { const struct mail_account *m = &app.accounts[3];
      assert(m->imap && m->port == 143 && m->security == MAIL_SECURITY_STARTTLS && m->smtp_port == 465 && m->smtp_security == MAIL_SECURITY_SSL && !m->spa); }
    { char dir[600], file[24] = ""; assert(!store_ensure_folder(&app.store, "IMAP/mail2/INBOX", dir, sizeof(dir)));
      assert(!store_add(&app.store, "IMAP/mail2/INBOX", "Subject: cached\r\n\r\nx\r\n", 22, 0, file)); }
    ev(DU_EV_ACTIVATE, MC_FORMAT_HTML, 0); assert(app.compose_html && (app.message_items[8].flags & DU_ITEM_CHECKED) && !(app.message_items[9].flags & DU_ITEM_CHECKED));
    ev(DU_EV_ACTIVATE, MC_FORMAT_PLAIN, 0); assert(!app.compose_html && (app.message_items[9].flags & DU_ITEM_CHECKED));
    ev(DU_EV_ACTIVATE, MC_REFRESH, 0);
    { unsigned k = find_node("IMAP/mail2/INBOX"); assert(k < app.node_count && app.nodes[k - 1].kind == NODE_IMAP && !strcmp(app.nodes[k].label, "Inbox (1)")); }
    /* round 4: server folders of an IMAP account. INBOX cannot be renamed or
     * deleted; another mailbox can; New Folder on an IMAP node asks for a
     * server folder name. */
    { char dir[600]; assert(!store_ensure_folder(&app.store, "IMAP/mail2/Arch&AOk-", dir, sizeof(dir))); }
    ev(DU_EV_ACTIVATE, MC_REFRESH, 0);
    { unsigned k = find_node("IMAP/mail2/INBOX"); ev(DU_EV_SELECT, MV_TREE, (int)k);
      assert((app.file_items[3].flags & DU_ITEM_DISABLED) && (app.file_items[4].flags & DU_ITEM_DISABLED));
      ev(DU_EV_ACTIVATE, MC_NEW_FOLDER, 0); assert(ui.dialog.kind && ui.dialog.id == MD_IMAP_FOLDER); ui.dialog.kind = 0;
      k = find_node("IMAP/mail2/Arch&AOk-"); assert(!strcmp(app.nodes[k].label, "Arch\xc3\xa9")); ev(DU_EV_SELECT, MV_TREE, (int)k);
      assert(!(app.file_items[3].flags & DU_ITEM_DISABLED) && !(app.file_items[4].flags & DU_ITEM_DISABLED));
      ev(DU_EV_ACTIVATE, MC_RENAME_FOLDER, 0); assert(ui.dialog.kind && ui.dialog.id == MD_IMAP_RENAME && !strcmp(app.job_imap_name, "Arch\xc3\xa9"));
      shot("mail-imap-rename"); ui.dialog.kind = 0;
      k = find_node("Inbox"); ev(DU_EV_SELECT, MV_TREE, (int)k); assert(app.file_items[3].flags & DU_ITEM_DISABLED); }
    /* fx-mail round 2: Tools > Options (defaults: every 30 minutes, IDLE on), the periodic check and IMAP IDLE. */
    assert(app.options.check_minutes == 30 && app.options.idle == 1);
    ev(DU_EV_ACTIVATE, MC_OPTIONS, 0); assert(ui.dialog.kind && ui.dialog.id == MD_OPTIONS && ui.dialog.items[4].value && !strcmp(ui.dialog.items[5].text, "30") && ui.dialog.items[7].value);
    du_set_text(&ui.dialog.items[5], "0"); press_dialog(0); assert(ui.dialog.kind && ui.dialog.items[8].text[0]);
    du_set_text(&ui.dialog.items[5], "5"); du_set_text(&ui.dialog.items[8], ""); shot("mail-options");
    press_dialog(0); assert(!ui.dialog.kind && app.options.check_minutes == 5);
    { struct mail_options o; assert(!store_options_load(&app.store, &o) && o.check_minutes == 5 && o.idle == 1); }
    /* The timer never prompts: with the IMAP account's password unknown the check is skipped with a status line. */
    while (app.job.started) { struct timespec d = {0, 10000000}; nanosleep(&d, NULL); mail_tick(&app); }
    uint64_t t = mail_now_ms(); app.next_check = 0;                  /* the same monotonic clock as mail_tick */
    mail_periodic(&app, t); assert(!app.job.started && app.next_check == t + 5 * 60000);
    mail_periodic(&app, t + 5 * 60000 - 1); assert(!app.job.started);
    mail_periodic(&app, t + 5 * 60000); assert(!app.job.started && !ui.dialog.kind && strstr(du_get(&ui, MV_STATUS)->text, "Automatic check skipped"));
    /* With every password known the check runs on its own, then IDLE waits on the IMAP server that offers it. */
    app.accounts[3].security = app.accounts[3].smtp_security = MAIL_SECURITY_NONE; app.accounts[3].smtp_port = 25; app.accounts[3].smtp_auth = 0;
    app.have_password[3] = 1; snprintf(app.passwords[3], sizeof(app.passwords[3]), "pw"); snprintf(app.accounts[3].user, sizeof(app.accounts[3].user), "owner");
    /* round 3: a second IMAP account on the same server */
    app.accounts[4] = app.accounts[3]; snprintf(app.accounts[4].id, sizeof(app.accounts[4].id), "imap2"); snprintf(app.accounts[4].name, sizeof(app.accounts[4].name), "Second IMAP");
    app.account_count = 5; app.have_password[4] = 1; snprintf(app.passwords[4], sizeof(app.passwords[4]), "pw");
    mail_periodic(&app, t + 10 * 60000); assert(app.job.started && app.job_kind == JOB_SEND_RECEIVE && app.auto_job);
    #define WAIT_FOR(cond) do { int _i = 0; for (; _i < 800 && !(cond); _i++) { struct timespec d = {0, 10000000}; nanosleep(&d, NULL); mail_tick(&app); } assert(cond); } while (0)
    WAIT_FOR(app.job_kind == JOB_IDLE);
    /* round 3: every IMAP account that offers IDLE, one connection each */
    assert(app.idle_count == 2 && app.idle_slots[0] == 3 && app.idle_slots[1] == 4 && app.idle_capable[3] && app.idle_capable[4] && !app.idle_capable[0] &&
           !ui.dialog.kind && imap_logged("LOGIN \"owner\" \"pw\""));
    WAIT_FOR(imap_logged("IDLE"));
    /* A Send and Receive by the user waits for IDLE to end with DONE, then runs; IDLE resumes afterwards. */
    ev(DU_EV_ACTIVATE, MC_SEND_RECEIVE, 0); assert(app.queued_job == JOB_SEND_RECEIVE && app.idle_stop && !ui.dialog.kind);
    WAIT_FOR(app.job_kind == JOB_SEND_RECEIVE); assert(imap_logged("IDLE\nDONE\nLOGOUT\n") && !app.auto_job);
    WAIT_FOR(app.job_kind == JOB_IDLE);
    /* New mail reported during IDLE (* 1 EXISTS) synchronizes at once; IDLE is re-entered (RFC 2177 section 3). */
    __atomic_store_n(&idle_notify, 1, __ATOMIC_SEQ_CST);
    pthread_mutex_lock(&imap_lock); imap_log[0] = 0; pthread_mutex_unlock(&imap_lock);
    app.idle_stop = 1;                                               /* end the current IDLE as a re-issue would */
    WAIT_FOR(app.job_kind == JOB_IDLE && imap_logged("EXAMINE") && !__atomic_load_n(&idle_notify, __ATOMIC_SEQ_CST));
    WAIT_FOR(imap_logged("SELECT \"INBOX\"") && app.job_kind == JOB_IDLE);
    pthread_mutex_lock(&imap_lock); imap_log[0] = 0; pthread_mutex_unlock(&imap_lock);
    WAIT_FOR(imap_logged("IDLE"));
    /* View > Stop ends IDLE until the next Send and Receive. */
    ev(DU_EV_ACTIVATE, MC_CANCEL_JOB, 0); WAIT_FOR(!app.job.started); assert(app.idle_failed && !ui.dialog.kind);
    /* fx-mail round 2: an HTML message (multipart/alternative inside multipart/related, ISO-8859-1, an inline
     * cid: picture) in the hosted NetSurf view, here a scripted child: Mail serves mid: and cid:, shows the
     * blocked-content bar, allows the content on a click, opens a link only right after a click in the pane
     * and turns mailto: into a new message. */
    { static const char html_mail[] = "From: News <news@x.test>\r\nTo: owner@x.test\r\nSubject: Newsletter\r\nMIME-Version: 1.0\r\n"
          "Content-Type: multipart/related; boundary=r1\r\n\r\n--r1\r\nContent-Type: multipart/alternative; boundary=a1\r\n\r\n"
          "--a1\r\nContent-Type: text/plain; charset=iso-8859-1\r\n\r\nCaff\xe8 plain\r\n--a1\r\nContent-Type: text/html; charset=iso-8859-1\r\n\r\n"
          "<p>Caff\xe8 <img src=\"cid:logo@x.test\"></p>\r\n--a1--\r\n--r1\r\nContent-Type: image/png; name=\"logo.png\"\r\nContent-ID: <logo@x.test>\r\n"
          "Content-Transfer-Encoding: base64\r\n\r\niVBORw0KGgo=\r\n--r1--\r\n";
      char file[24]; assert(!store_add(&app.store, "Inbox", html_mail, sizeof(html_mail) - 1, MAIL_FLAG_READ, file));
      app.html_ops = &fake_ops; app.open_url = fake_open_url;
      mail_select_node(&app, (int)find_node("Inbox")); int k = -1;
      for (unsigned i = 0; i < app.list_count; i++) if (!strcmp(app.list[i].subject, "Newsletter")) k = (int)i;
      assert(k >= 0); du_get(&ui, MV_LIST)->active = (unsigned)k; ev(DU_EV_SELECT, MV_LIST, k);
      assert(app.html_shown && !du_get(&ui, MV_HTML)->hidden && du_get(&ui, MV_PREVIEW)->hidden && strstr(app.preview.text, "Caff\xc3\xa8 plain"));
      assert(!strstr(du_get(&ui, MV_ATTACHED)->text, "logo.png"));          /* the inline picture is not listed as an attachment */
      WAIT_FOR(child_state >= 3 && app.html_bar);
      assert(strstr(child_html, "<p>Caff\xc3\xa8 <img src=\"cid:logo@x.test\"></p>") && !du_get(&ui, MV_HTML_BAR)->hidden);
      assert(du_get(&ui, MV_HTML)->box.y == du_get(&ui, MV_PREVIEW)->box.y + 22);
      WAIT_FOR(child_configures >= 1);                                 /* the bar made the view shorter */
      shot("mail-html-blocked");
      { struct du_rect box = du_get(&ui, MV_HTML)->box; assert(pixels[(box.y + 40) * MAIL_W + box.x + 20] == 0x00cc2222 && pixels[(box.y + 4) * MAIL_W + box.x + 100] == 0x00336699); }
      ev(DU_EV_ACTIVATE, MV_HTML_BAR, 0); WAIT_FOR(child_state >= 5); assert(!app.html_bar && du_get(&ui, MV_HTML_BAR)->hidden);
      for (int i = 0; i < 20; i++) { struct timespec d = {0, 5000000}; nanosleep(&d, NULL); mail_tick(&app); }
      assert(!opened_url[0] && app.mode == MAIL_BROWSE);               /* a link nobody clicked is never opened */
      WAIT_FOR(__atomic_load_n(&child_repaints, __ATOMIC_SEQ_CST) == 2);   /* what the browser repaints is shown */
      struct du_rect box = du_get(&ui, MV_HTML)->box;
      mail_event(&ui, &(struct du_event){.type = DU_EV_POINTER, .id = MV_HTML, .index = DU_POINTER_DOWN, .key = 1, .x = box.x + 30, .y = box.y + 40}, &app);
      mail_event(&ui, &(struct du_event){.type = DU_EV_POINTER, .id = MV_HTML, .index = DU_POINTER_UP, .key = 1, .x = box.x + 30, .y = box.y + 40}, &app);
      __atomic_store_n(&child_click, 1, __ATOMIC_SEQ_CST);
      WAIT_FOR(!strcmp(opened_url, "https://example.test/news?id=1")); assert(child_buttons >= 2 && child_motions >= 2);
      mail_event(&ui, &(struct du_event){.type = DU_EV_POINTER, .id = MV_HTML, .index = DU_POINTER_UP, .key = 1, .x = box.x + 30, .y = box.y + 40}, &app);
      __atomic_store_n(&child_click_mailto, 1, __ATOMIC_SEQ_CST);
      WAIT_FOR(app.mode == MAIL_COMPOSE);
      assert(!strcmp(du_get(&ui, MV_C_TO)->text, "ann@x.test") && !strcmp(du_get(&ui, MV_C_SUBJECT)->text, "Re: Hi"));
      ev(DU_EV_ACTIVATE, MV_C_CANCEL, 0);
      assert(!strcmp(child_parts, "|thismessage:/ciuki-mail-1|"));      /* round 3: PARTS: a new list, then the document; round 4: no location, no BASE */
      /* round 3 (D9): without an HTML message on show the child stops after a minute. */
      assert(mail_html_running(app.html) && !app.html_shown);
      app.html_unused_since = 0; uint64_t now = mail_now_ms() + 1000000;
      mail_html_lifetime(&app, now); assert(app.html_unused_since == now);
      mail_html_lifetime(&app, now + MAIL_HTML_IDLE_MS - 1); assert(mail_html_running(app.html));
      mail_html_lifetime(&app, now + MAIL_HTML_IDLE_MS); assert(!mail_html_running(app.html));
      /* The HTML message again: a new child; Copy and Select All act on the view, Print opens the browser's dialog. */
      mail_select_node(&app, (int)find_node("Inbox")); k = -1;
      for (unsigned i = 0; i < app.list_count; i++) if (!strcmp(app.list[i].subject, "Newsletter")) k = (int)i;
      du_get(&ui, MV_LIST)->active = (unsigned)k; ev(DU_EV_SELECT, MV_LIST, k);
      assert(app.html_shown && mail_html_running(app.html) && !(app.file_items[7].flags & DU_ITEM_DISABLED) && app.file_items[7].id == MC_PRINT);
      du_focus(&ui, MV_LIST);
      ev(DU_EV_ACTIVATE, MC_SELECT_ALL, 0); WAIT_FOR(__atomic_load_n(&child_last_action, __ATOMIC_SEQ_CST) == (int)CIUKI_HELP_ACTION_SELECT_ALL);
      ev(DU_EV_ACTIVATE, MC_COPY, 0); WAIT_FOR(__atomic_load_n(&child_clip_ok, __ATOMIC_SEQ_CST) == 4);
      assert(!strcmp(du_clipboard_get(), "Caff\xc3\xa8 \xf0\x9f\x90\x95"));
      ev(DU_EV_ACTIVATE, MC_PRINT, 0); WAIT_FOR(__atomic_load_n(&child_last_action, __ATOMIC_SEQ_CST) == (int)CIUKI_HELP_ACTION_PRINT);
      /* A plain message shows the text view again and stops the child at once (D9); Copy copies the text's selection. */
      for (unsigned i = 0; i < app.list_count; i++) if (strcmp(app.list[i].subject, "Newsletter")) { ev(DU_EV_SELECT, MV_LIST, (int)i); break; }
      assert(!app.html_shown && du_get(&ui, MV_HTML)->hidden && !du_get(&ui, MV_PREVIEW)->hidden && !mail_html_running(app.html));
      assert(app.file_items[7].flags & DU_ITEM_DISABLED);
      /* round 4 (D13): with the host's libprint hook a plain-text message prints its header block and its text. */
      { static const char plain[] = "From: Bob <bob@x.test>\r\nTo: Owner <owner@x.test>\r\nCc: carl@x.test\r\nSubject: =?utf-8?q?Caff=C3=A8?= at one\r\n"
            "Date: Mon, 9 Nov 2026 12:00:00 +0100\r\n\r\nPizza at one.\r\nBring the lake photos.\r\n";
        char file[24]; assert(!store_add(&app.store, "Inbox", plain, sizeof(plain) - 1, 0, file)); }
      app.print_text = fake_print; ev(DU_EV_ACTIVATE, MC_REFRESH, 0);
      for (unsigned i = 0; i < app.list_count; i++) if (!strcmp(app.list[i].subject, "Caff\xc3\xa8 at one")) { ev(DU_EV_SELECT, MV_LIST, (int)i); break; }
      assert(app.message && !app.html_shown && !(app.file_items[7].flags & DU_ITEM_DISABLED));
      ev(DU_EV_ACTIVATE, MC_PRINT, 0);
      assert(printed_calls == 1 && !strcmp(printed_title, "Caff\xc3\xa8 at one") && printed_bytes == strlen(printed_text));
      { char sent[64]; struct tm tm; time_t when = store_parse_date("Mon, 9 Nov 2026 12:00:00 +0100"); localtime_r(&when, &tm); strftime(sent, sizeof(sent), "%d/%m/%Y %H:%M", &tm);
        char want[512]; snprintf(want, sizeof(want), "From:       Bob <bob@x.test>\nSent:       %s\nTo:         Owner <owner@x.test>\nCc:         carl@x.test\n"
                                 "Subject:    Caff\xc3\xa8 at one\n\n%s", sent, app.preview.text);
        assert(strstr(app.preview.text, "Bring the lake photos."));
        if (strcmp(printed_text, want)) { fprintf(stderr, "printout:\n%s\nwanted:\n%s\n", printed_text, want); abort(); } }
      { char *text = NULL, title[8]; size_t n = 0; static struct mail_app none;                 /* nothing shown: nothing to print */
        assert(mail_print_document(&none, &text, &n, title, sizeof(title)) == -ENOENT && !text && !n && !title[0]); }
      /* Mail's host glue (mail_print.c) opens libprint's own Print dialog with that printout, as CiukNote's File > Print;
       * Cancel discards it. No printer configuration on the host: libprint's default printer. */
      { struct cp_ui *printer = mail_print_create(); assert(printer);
        mail_print_text(printer, &ui, printed_title, printed_text, printed_bytes);
        assert(ui.dialog.kind && du_dialog_id(&ui) == 31000);   /* libprint PRINT_DIALOG */
        shot("mail-print");
        assert(mail_print_event(printer, &ui, &(struct du_event){.type = DU_EV_DIALOG, .id = 31000, .index = 1}));
        assert(!mail_print_event(printer, &ui, &(struct du_event){.type = DU_EV_DIALOG, .id = MD_INFO, .index = 0}));   /* Mail's own dialogs pass */
        ui.dialog.kind = 0; mail_print_poll(printer, &ui); mail_print_destroy(printer); }
      free(printed_text); printed_text = NULL; app.print_text = NULL;
      for (unsigned i = 0; i < app.list_count; i++) if (strcmp(app.list[i].subject, "Newsletter")) { ev(DU_EV_SELECT, MV_LIST, (int)i); break; }
      du_focus(&ui, MV_PREVIEW); ev(DU_EV_ACTIVATE, MC_SELECT_ALL, 0); ev(DU_EV_ACTIVATE, MC_COPY, 0);
      { char *copied = strdup(du_clipboard_get()); assert(copied && !strcmp(copied, app.preview.text)); free(copied); }
      assert(mail_link_argument("https://example.test/a?b=c") && !mail_link_argument("javascript:alert(1)") && !mail_link_argument("http:///x") &&
             !mail_link_argument("https://x.test/a b") && !mail_link_argument("file:///etc/passwd"));
      /* round 3: a link longer than a LAUNCH argument travels as DESK_URL_OPEN chunks, up to DESK_URL_OPEN_MAX bytes. */
      { static char url[2100]; snprintf(url, sizeof(url), "https://example.test/track?id="); size_t n = strlen(url);
        while (n < 400) { url[n] = (char)('a' + n % 26); n++; } url[n] = 0;
        struct ciuki_message *m = calloc(MAIL_LINK_CHUNKS, sizeof(*m)); assert(m && MAIL_LINK_CHUNKS == 13);
        unsigned count = mail_link_chunks(url, 77, m, MAIL_LINK_CHUNKS); assert(count == 3);
        char back[2100] = "";
        for (unsigned i = 0; i < count; i++) {
            struct desk_packet p; assert(desk_parse(&m[i], 1, NULL, &p) && p.opcode == DESK_URL_OPEN && p.flags == 77 && p.count == 400 && p.index == i * DESK_ARG_MAX);
            strcat(back, p.argument);
        }
        assert(!strcmp(back, url) && !mail_link_chunks(url, 0, m, MAIL_LINK_CHUNKS) && !mail_link_chunks("ftp://x.test/a", 1, m, MAIL_LINK_CHUNKS));
        memset(url + 30, 'b', DESK_URL_OPEN_MAX - 30); url[DESK_URL_OPEN_MAX] = 0;
        assert(mail_link_argument(url) && mail_link_chunks(url, 1, m, MAIL_LINK_CHUNKS) == 13);
        url[DESK_URL_OPEN_MAX] = 'c'; url[DESK_URL_OPEN_MAX + 1] = 0;
        assert(!mail_link_argument(url) && !mail_link_chunks(url, 1, m, MAIL_LINK_CHUNKS));
        m[0].data[16] = ' '; { struct desk_packet p; assert(!desk_parse(&m[0], 1, NULL, &p)); }   /* the desktop refuses a space */
        free(m); } }
    for (unsigned i = 0; i < thread_count; i++) pthread_join(threads[i], NULL);
    mail_detach(&app);
    puts("PASS mail window");
    return 0;
}
