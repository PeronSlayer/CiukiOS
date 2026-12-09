/* fx-resize: Mail and News (apps/mail, Outlook Express on Windows 98) at its minimum (MAIL_MIN_W x MAIL_MIN_H, a
 * resizable window since fx-resize), default (MAIL_W x MAIL_H) and maximised sizes: one mail account, three messages
 * in the Inbox, the first shown in the preview. Outlook Express keeps the folder pane's width and the message list's
 * height on WM_SIZE (its splitters stay where they are) and gives the new space to the list's width and the preview;
 * the status bar spans the bottom with the size grip. SPDX-License-Identifier: MIT */
#include "../../../apps/mail/mail.h"
#include "resize_audit.h"
#include <assert.h>
#include <sys/stat.h>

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
    mail_detach(&app);
    du_release(&ui);
    free(pixels);
    return failures ? 1 : 0;
}
