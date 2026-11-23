/* net7 (NW-9): the Mail and News window through the real toolkit: folder
 * tree, password prompt, Send and Receive on the worker against scripted
 * POP3/SMTP peers, preview with attachments, Reply with quoting, Check
 * Names against the Address Book, attachments, Outbox to Sent Items, the
 * Address Book panel, contact and account dialogs and the Newsgroups panel.
 * SPDX-License-Identifier: MIT */
#include "../../../apps/mail/mail.h"
#include "../../../apps/mail/secure.h"
#include "../../../apps/mail/attachment_open.h"
#include "acc_test.h"
#include <errno.h>
#include <pthread.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

static uint32_t pixels[MAIL_W * MAIL_H];
static struct du_ui ui; static struct mail_app app;
static const char *renders;
static char sent[16384]; static size_t sent_used;
struct peer { int fd, kind; };
static int line_in(int fd, char *out, size_t cap)
{ size_t n = 0; for (;;) { char c; if (recv(fd, &c, 1, 0) <= 0) return -1; if (c == '\n') { if (n && out[n - 1] == '\r') n--; out[n] = 0; return 0; } if (n + 1 < cap) out[n++] = c; } }
static void out(int fd, const char *s) { assert(send(fd, s, strlen(s), MSG_NOSIGNAL) == (ssize_t)strlen(s)); }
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
static pthread_t threads[16]; static unsigned thread_count;
static int test_connect(void *ctx, const char *host, unsigned port, int *fd)
{
    (void)ctx; assert(!strcmp(host, port == 110 ? "pop.test" : port == 119 ? "news.test" : "smtp.test"));
    int sv[2]; assert(!socketpair(AF_UNIX, SOCK_STREAM, 0, sv));
    struct peer *p = malloc(sizeof(*p)); p->fd = sv[1]; p->kind = (int)port;
    assert(thread_count < 16 && !pthread_create(&threads[thread_count++], NULL, peer_main, p));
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
static void shot(const char *name) { du_render(&ui); at_save(renders, name, &ui); }
static unsigned find_node(const char *folder) { for (unsigned i = 0; i < app.node_count; i++) if (!strcmp(app.nodes[i].folder, folder)) return i; assert(0); return 0; }
int main(int argc, char **argv)
{
    assert(argc == 3); const char *scratch = argv[1]; renders = argv[2];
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
    shot("mail-account-imap");
    press_dialog(0); assert(!ui.dialog.kind && app.account_count == 4);
    { const struct mail_account *m = &app.accounts[3];
      assert(m->imap && m->port == 143 && m->security == MAIL_SECURITY_STARTTLS && m->smtp_port == 465 && m->smtp_security == MAIL_SECURITY_SSL); }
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
    for (unsigned i = 0; i < thread_count; i++) pthread_join(threads[i], NULL);
    mail_detach(&app);
    puts("PASS mail window");
    return 0;
}
