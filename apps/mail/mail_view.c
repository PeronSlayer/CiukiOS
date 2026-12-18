/* SPDX-License-Identifier: MIT
 * Mail and News window (NW-9). Layout and commands follow Outlook Express 5
 * of Windows 98 Second Edition / Internet Explorer 5: folder list on the
 * left (Local Folders, then each news account with its subscribed groups),
 * message list and preview pane on the right, the New Message window
 * (here the compose view of the same window), Tools > Send and Receive,
 * Accounts, Newsgroups and Address Book. Network work runs on a worker. */
#include "mail.h"
#include "l10n.h"
#include "attachment_open.h"
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

int (*mail_connector)(void *ctx, const char *host, unsigned port, int *fd);
void *mail_connector_ctx;
#define MENU_H 24   /* the menu bar is drawn over the top of the client area */
#define TOOL_H (MENU_H + 30)
#define TREE_W 168
#define LIST_H 150
static const struct du_rect ZERO = {0, 0, 0, 0};
static int groups_mode;
static void load_groups(struct mail_app *a);
static int job_busy(struct mail_app *a);
static void html_widgets(struct mail_app *a);
#define BAR_H 22   /* fx-mail round 2: the blocked-content bar above an HTML message */
static int canvas_w(struct mail_app *a) { return a->ui->canvas.width; }
static int canvas_h(struct mail_app *a) { return a->ui->canvas.height; }
static void status(struct mail_app *a, const char *text) { struct du_widget *w = du_get(a->ui, MV_STATUS); if (w) { du_set_text(w, text); du_invalidate(a->ui, w->box); } }
static void info(struct mail_app *a, const char *text, int icon) { du_message(a->ui, MD_INFO, _("Mail and News"), text, icon, NULL, 0, 0, 0); }
static const char *folder_label(const char *folder)
{
    static const char *const names[MAIL_STANDARD] = {N_("Inbox"), N_("Outbox"), N_("Sent Items"), N_("Deleted Items"), N_("Drafts")};
    for (unsigned i = 0; i < MAIL_STANDARD; i++) if (!strcmp(folder, mail_standard_folders[i])) return _(names[i]);
    return folder;
}
static const char *error_text(struct mail_app *a, int e, char *out, size_t cap)
{
    const char *what = e == -EPERM ? _("The server rejected your user name or password.") :
        e == -ECONNREFUSED ? _("The server refused the connection. Check the server name and port in the account properties.") :
        e == -ETIMEDOUT ? _("The server did not answer in time.") : e == -EHOSTUNREACH ? _("The server name could not be found.") :
        e == -EOPNOTSUPP ? _("The server does not offer the authentication or the secure connection this account requires.") :
        e == -ECONNABORTED ? _("A secure connection (SSL) to the server could not be established.") :
        e == -EDESTADDRREQ ? _("The message has no recipients.") : e == -EINPROGRESS ? _("The connection was lost after the article was sent. It may have been posted; check the newsgroup before posting it again.") :
        e == -ECANCELED ? _("The operation was canceled.") : ciuki_strerror(-e);
    snprintf(out, cap, a->job_message[0] ? "%s\n\n%s" : "%s", what, a->job_message);
    return out;
}

/* ---- folder tree ---- */
static void add_node(struct mail_app *a, int kind, int account, const char *folder, const char *label, int depth)
{
    if (a->node_count >= MAIL_NODES) return;
    struct mail_node *n = &a->nodes[a->node_count]; n->kind = kind; n->account = account;
    snprintf(n->folder, sizeof(n->folder), "%s", folder); snprintf(n->label, sizeof(n->label), "%s", label);
    a->tree_items[a->node_count] = (struct du_item){.text = {n->label}, .depth = (uint8_t)depth, .children = depth == 0, .expanded = depth == 0};
    a->node_count++;
}
static void rebuild_tree(struct mail_app *a)
{
    char keep[200] = ""; if (a->current >= 0 && (unsigned)a->current < a->node_count) strcpy(keep, a->nodes[a->current].folder);
    a->node_count = 0;
    add_node(a, NODE_LOCAL, -1, "", _("Local Folders"), 0);
    char label[160];
    for (unsigned i = 0; i < MAIL_STANDARD; i++) {
        int unread = a->store_ready && i != MAIL_OUTBOX && i != MAIL_SENT ? store_unread(&a->store, mail_standard_folders[i]) : 0;
        if (unread > 0) snprintf(label, sizeof(label), "%s (%d)", folder_label(mail_standard_folders[i]), unread);
        else snprintf(label, sizeof(label), "%s", folder_label(mail_standard_folders[i]));
        add_node(a, NODE_FOLDER, -1, mail_standard_folders[i], label, 1);
    }
    char (*names)[MAIL_FOLDER_NAME] = calloc(32, MAIL_FOLDER_NAME);
    int n = names && a->store_ready ? store_folders(&a->store, names, 32) : 0;
    for (int i = 0; i < n; i++) add_node(a, NODE_FOLDER, -1, names[i], names[i], 1);
    free(names);
    char (*groups)[128] = calloc(64, 128);
    for (unsigned k = 0; groups && k < a->account_count; k++) {      /* IMAP accounts: the server's mailboxes, cached */
        if (a->accounts[k].kind != MAIL_ACCOUNT_MAIL || !a->accounts[k].imap) continue;
        add_node(a, NODE_IMAP, (int)k, "", a->accounts[k].name, 0);
        int g = a->store_ready ? store_imap_folders(&a->store, a->accounts[k].id, groups, 64) : 0;
        for (int i = 0; i < g; i++) {
            char folder[200], mailbox[128], shown[128]; snprintf(folder, sizeof(folder), "IMAP/%s/%s", a->accounts[k].id, groups[i]);   /* l10n-ignore: on-disk names */
            if (store_imap_decode(groups[i], mailbox, sizeof(mailbox))) continue;
            imap_display_name(mailbox, shown, sizeof(shown));
            const char *leaf = !strcmp(mailbox, "INBOX") ? _("Inbox") : shown;   /* l10n-ignore: RFC 3501 mailbox name */
            int unread = a->store_ready ? store_unread(&a->store, folder) : 0;
            if (unread > 0) snprintf(label, sizeof(label), "%s (%d)", leaf, unread); else snprintf(label, sizeof(label), "%s", leaf);
            add_node(a, NODE_FOLDER, (int)k, folder, label, 1);
        }
    }
    for (unsigned k = 0; groups && k < a->account_count; k++) {
        if (a->accounts[k].kind != MAIL_ACCOUNT_NEWS) continue;
        char root[40]; snprintf(root, sizeof(root), "News/%s", a->accounts[k].id);
        add_node(a, NODE_NEWS, (int)k, root, a->accounts[k].name, 0);
        int g = a->store_ready ? store_subscribed(&a->store, a->accounts[k].id, groups, 64) : 0;
        for (int i = 0; i < g; i++) { char folder[200]; snprintf(folder, sizeof(folder), "%s/%s", root, groups[i]); add_node(a, NODE_GROUP, (int)k, folder, groups[i], 1); }
    }
    free(groups);
    a->current = 1;
    for (unsigned i = 0; i < a->node_count; i++) if (keep[0] && !strcmp(a->nodes[i].folder, keep)) a->current = (int)i;
    for (unsigned i = 0; i < a->node_count; i++) a->tree_items[i].selected = (int)i == a->current;
    struct du_widget *t = du_get(a->ui, MV_TREE); t->items = a->tree_items; t->count = a->node_count; t->active = (unsigned)a->current;
    du_invalidate(a->ui, t->box);
}
/* round 4: the IMAP account of the selected node (an IMAP account or one of
 * its mailboxes), and the selected mailbox's server name in UTF-8. */
static int imap_target(struct mail_app *a, char *mailbox, size_t capacity)
{
    const struct mail_node *n = &a->nodes[a->current];
    if (mailbox && capacity) mailbox[0] = 0;
    if (n->kind == NODE_IMAP) return n->account >= 0 && (unsigned)n->account < a->account_count && a->accounts[n->account].imap ? n->account : -1;
    if (n->kind != NODE_FOLDER || strncmp(n->folder, "IMAP/", 5)) return -1;
    const char *id = n->folder + 5, *slash = strchr(id, '/');
    if (!slash) return -1;
    for (unsigned k = 0; k < a->account_count; k++) {
        if (!a->accounts[k].imap || strlen(a->accounts[k].id) != (size_t)(slash - id) || strncmp(a->accounts[k].id, id, (size_t)(slash - id))) continue;
        char raw[128];
        if (mailbox && (store_imap_decode(slash + 1, raw, sizeof(raw)) == 0)) imap_display_name(raw, mailbox, capacity);
        return (int)k;
    }
    return -1;
}
static const char *current_folder(struct mail_app *a)
{
    const struct mail_node *n = &a->nodes[a->current];
    return n->kind == NODE_FOLDER || n->kind == NODE_GROUP ? n->folder : NULL;
}
static void clear_preview(struct mail_app *a)
{
    if (a->html) a->html->message = NULL;                        /* round 2: the view serves nothing until the next message */
    a->html_shown = a->html_bar = 0; html_widgets(a);
    free(a->message); a->message = NULL; a->message_length = 0; a->part_count = 0; a->selected = -1;
    a->preview.readonly = 0; du_ta_set_text(&a->preview, "", 0); a->preview.readonly = 1;
    du_set_text(du_get(a->ui, MV_FROM), ""); du_set_text(du_get(a->ui, MV_SUBJECT), ""); du_set_text(du_get(a->ui, MV_ATTACHED), "");
}
static void format_received(time_t when, char *out, size_t cap)
{
    if (!when) { snprintf(out, cap, "-"); return; }
    struct tm tm; localtime_r(&when, &tm); strftime(out, cap, "%d/%m/%Y %H:%M", &tm);
}
static void load_list(struct mail_app *a)
{
    free(a->list); a->list = NULL; a->list_count = 0; clear_preview(a);
    const char *folder = current_folder(a); struct du_widget *w = du_get(a->ui, MV_LIST);
    if (folder && a->store_ready && store_list(&a->store, folder, &a->list, &a->list_count)) { a->list = NULL; a->list_count = 0; }
    int outgoing = folder && (!strcmp(folder, "Outbox") || !strcmp(folder, "Sent Items") || !strcmp(folder, "Drafts"));
    w->columns[1].title = outgoing ? _("To") : _("From");
    for (unsigned i = 0; i < a->list_count; i++) {
        struct mail_summary *m = &a->list[i];
        if (outgoing && a->store_ready) {          /* sent mail shows the recipients */
            char *data; size_t n; if (!store_read(&a->store, folder, m->file, &data, &n)) { char to[256]; if (!mime_header(data, n, "To", to, sizeof(to)) || to[0]) mime_display_name(to, m->from, sizeof(m->from)); free(data); }
        }
        format_received(m->when, a->received[i], sizeof(a->received[i]));
        /* Tango 0.8.90 icons mark unread messages and attachments, as Outlook Express's envelope and paper-clip glyphs do. */
        a->list_items[i] = (struct du_item){.text = {"", m->from, m->subject[0] ? m->subject : _("(no subject)"), a->received[i]},
            .icon16 = !(m->flags & MAIL_FLAG_READ) ? du_icon_argb("mail-message-new", 16) : m->attachments ? du_icon_argb("mail-attachment", 16) : NULL};
    }
    w->items = a->list_items; w->count = a->list_count; w->active = 0; w->scroll = 0;
    char text[160]; snprintf(text, sizeof(text), P_("%u message", "%u messages", a->list_count), a->list_count);
    status(a, text); du_invalidate(a->ui, w->box);
}
void mail_select_node(struct mail_app *a, int index)
{
    if (index < 0 || (unsigned)index >= a->node_count) return;
    a->current = index;
    for (unsigned i = 0; i < a->node_count; i++) a->tree_items[i].selected = (int)i == index;
    load_list(a);
    const struct mail_node *n = &a->nodes[index];
    if (n->kind == NODE_GROUP && !a->list_count && !job_busy(a)) { snprintf(a->pending_group, sizeof(a->pending_group), "%s", strrchr(n->folder, '/') + 1); a->job_account = n->account; mail_start_job(a, JOB_HEADERS); }
    du_invalidate(a->ui, (struct du_rect){0, 0, canvas_w(a), canvas_h(a)});
}
/* fx-mail round 2: an HTML body is rendered by NetSurf (mail_html.c); the text preview stays the fallback.
 * Round 3 (decision D9): a message without HTML stops the view's child at once. */
static void show_html(struct mail_app *a)
{
    if (mime_html_part(a->parts, a->part_count) < 0) { if (a->html && mail_html_running(a->html)) mail_html_stop(a->html); return; }
    if (!a->html_ops || (!a->html && !(a->html = calloc(1, sizeof(*a->html))))) return;
    struct du_rect box = du_get(a->ui, MV_PREVIEW)->box;
    if (!mail_html_running(a->html) && mail_html_start(a->html, a->html_ops, (unsigned)box.w, (unsigned)box.h)) a->html_ops = NULL;   /* no NetSurf: text from now on */
    else if (!mail_html_show(a->html, a->message, a->message_length, a->parts, a->part_count)) a->html_shown = 1;
    a->html_unused_since = 0; html_widgets(a);
}
static __attribute__((noinline)) void show_message(struct mail_app *a, int index)
{
    const char *folder = current_folder(a); if (!folder || index < 0 || (unsigned)index >= a->list_count) return;
    struct mail_summary *m = &a->list[index];
    if ((m->flags & MAIL_FLAG_PARTIAL) && !job_busy(a)) {          /* a news article whose body is not downloaded yet */
        const struct mail_node *n = &a->nodes[a->current];
        snprintf(a->pending_group, sizeof(a->pending_group), "%s", strrchr(n->folder, '/') + 1); a->pending_number = m->number; a->job_account = n->account;
        a->selected = index; mail_start_job(a, JOB_ARTICLE); return;
    }
    clear_preview(a); a->selected = index;
    if (store_read(&a->store, folder, m->file, &a->message, &a->message_length)) { a->message = NULL; return; }
    char *text = NULL; int e = mime_display_text(a->message, a->message_length, &text);
    a->preview.readonly = 0; du_ta_set_text(&a->preview, e ? "" : text, e ? 0 : strlen(text)); a->preview.readonly = 1; a->preview.top = 0; free(text);
    char from[200], to[200], subject[200], line[256];
    if (mime_header(a->message, a->message_length, "From", from, sizeof(from)) < 0 && !from[0]) from[0] = 0;
    if (mime_header(a->message, a->message_length, "To", to, sizeof(to)) == -ENOENT && mime_header(a->message, a->message_length, "Newsgroups", to, sizeof(to)) == -ENOENT) to[0] = 0;
    if (mime_header(a->message, a->message_length, "Subject", subject, sizeof(subject)) == -ENOENT) subject[0] = 0;
    snprintf(line, sizeof(line), _("From: %s   To: %s"), from, to); du_set_text(du_get(a->ui, MV_FROM), line);
    snprintf(line, sizeof(line), _("Subject: %s"), subject); du_set_text(du_get(a->ui, MV_SUBJECT), line);
    a->part_count = mime_parts(a->message, a->message_length, a->parts, MIME_PARTS);
    show_html(a);
    size_t o = 0; line[0] = 0;
    for (int i = 0; i < a->part_count; i++) if (a->parts[i].attachment && !(a->html_shown && a->parts[i].related && a->parts[i].cid[0])) {   /* inline images are not attachments */
        int k = snprintf(line + o, sizeof(line) - o, "%s%s", o ? ", " : _("Attachments: "), a->parts[i].name[0] ? a->parts[i].name : _("(unnamed)"));
        if (k < 0 || (size_t)k >= sizeof(line) - o) break; o += (size_t)k;
    }
    du_set_text(du_get(a->ui, MV_ATTACHED), line);
    if (!(m->flags & MAIL_FLAG_READ)) {
        m->flags |= MAIL_FLAG_READ; (void)store_set_flags(&a->store, folder, m->file, m->flags);
        a->list_items[index].icon16 = m->attachments ? du_icon_argb("mail-attachment", 16) : NULL; rebuild_tree(a);
    }
    du_invalidate(a->ui, (struct du_rect){TREE_W, 0, canvas_w(a) - TREE_W, canvas_h(a)});
}

/* ---- modes and layout ---- */
static void set_hidden(struct mail_app *a, int lo, int hi, int hidden)
{ for (int id = lo; id <= hi; id++) { struct du_widget *w = du_get(a->ui, id); if (w) w->hidden = (uint8_t)hidden; } }
static void layout(struct mail_app *a)
{
    int W = canvas_w(a), H = canvas_h(a); struct du_ui *u = a->ui;
    for (int i = 0; i < 7; i++) du_get(u, MV_B_NEW + i)->box = (struct du_rect){4 + i * 88, MENU_H + 2, 84, 26};
    du_get(u, MV_TOOLBAR)->box = (struct du_rect){0, MENU_H, W, 30};
    du_get(u, MV_TREE)->box = (struct du_rect){0, TOOL_H + 2, TREE_W, H - TOOL_H - 24};
    du_get(u, MV_LIST)->box = (struct du_rect){TREE_W + 2, TOOL_H + 2, W - TREE_W - 2, LIST_H};
    int y = TOOL_H + LIST_H + 6;
    du_get(u, MV_FROM)->box = (struct du_rect){TREE_W + 6, y, W - TREE_W - 8, 18};
    du_get(u, MV_SUBJECT)->box = (struct du_rect){TREE_W + 6, y + 18, W - TREE_W - 8, 18};
    du_get(u, MV_ATTACHED)->box = (struct du_rect){TREE_W + 6, y + 36, W - TREE_W - 8, 18};
    du_get(u, MV_PREVIEW)->box = (struct du_rect){TREE_W + 2, y + 56, W - TREE_W - 2, H - y - 56 - 22};
    du_ta_fit(&a->preview, du_get(u, MV_PREVIEW)->box);
    struct du_rect pv = du_get(u, MV_PREVIEW)->box;                 /* round 2: the HTML view and its bar share the preview pane */
    du_get(u, MV_HTML_BAR)->box = (struct du_rect){pv.x, pv.y, pv.w, BAR_H};
    du_get(u, MV_HTML)->box = a->html_bar ? (struct du_rect){pv.x, pv.y + BAR_H, pv.w, pv.h - BAR_H} : pv;
    /* fx-resize round 2 (review F3): compared with the size the helper was given (mail_html_limit), so a layout pass
     * that changes nothing resends nothing. */
    struct du_rect hv = du_get(u, MV_HTML)->box;
    if (a->html && mail_html_running(a->html) && hv.w > 0 && hv.h > 0 &&
        (mail_html_limit((unsigned)hv.w) != a->html->width || mail_html_limit((unsigned)hv.h) != a->html->height))
        (void)mail_html_resize(a->html, (unsigned)hv.w, (unsigned)hv.h);
    static const int buttons[] = {MV_C_SEND, MV_C_DRAFT, MV_C_ATTACH, MV_C_CHECK, MV_C_CANCEL};
    for (int i = 0; i < 5; i++) du_get(u, buttons[i])->box = (struct du_rect){4 + i * 104, MENU_H + 2, 100, 26};
    du_get(u, MV_C_FROM)->box = (struct du_rect){8, MENU_H + 34, W - 16, 18};
    static const int rows[][2] = {{MV_C_TO_LABEL, MV_C_TO}, {MV_C_CC_LABEL, MV_C_CC}, {MV_C_BCC_LABEL, MV_C_BCC}, {MV_C_SUBJECT_LABEL, MV_C_SUBJECT}};
    for (int i = 0; i < 4; i++) {
        du_get(u, rows[i][0])->box = (struct du_rect){8, MENU_H + 58 + i * 28, 76, 20};
        du_get(u, rows[i][1])->box = (struct du_rect){88, MENU_H + 56 + i * 28, W - 96, 24};
    }
    du_get(u, MV_C_ATTACHED)->box = (struct du_rect){8, MENU_H + 170, W - 16, 18};
    du_get(u, MV_C_BODY)->box = (struct du_rect){4, MENU_H + 192, W - 8, H - MENU_H - 192 - 22};
    du_ta_fit(&a->body, du_get(u, MV_C_BODY)->box);
    du_get(u, MV_A_TITLE)->box = (struct du_rect){8, MENU_H + 4, W - 16, 20};
    for (int i = 0; i < 8; i++) du_get(u, MV_A_NEW + i)->box = (struct du_rect){4 + (i % 5) * 126, MENU_H + 26 + (i / 5) * 28, 122, 26};
    du_get(u, MV_A_ADD)->box = (struct du_rect){4 + 4 * 126, MENU_H + 26 + 28, 122, 26};
    du_get(u, MV_A_GROUP)->box = (struct du_rect){4 + 3 * 126, MENU_H + 26 + 28, 122, 26};
    du_get(u, MV_A_LIST)->box = (struct du_rect){4, MENU_H + 86, W - 8, H - MENU_H - 86 - 22};
    du_get(u, MV_STATUS)->box = (struct du_rect){0, H - 20, W, 20};
}
/* fx-resize: WM_SIZE. Outlook Express keeps the folder tree's width and the message list's height (the splitters
 * stay where they are) while the preview, the composer's body and the address book's list take the new space. */
static void resize_layout(struct du_ui *u, void *user) { (void)u; layout(user); }
/* round 2: which of the text preview, the HTML view and its bar show. */
static void html_widgets(struct mail_app *a)
{
    if (!a->ui) return;
    int browse = a->mode == MAIL_BROWSE;
    du_get(a->ui, MV_PREVIEW)->hidden = !browse || a->html_shown;
    du_get(a->ui, MV_HTML)->hidden = !browse || !a->html_shown;
    du_get(a->ui, MV_HTML_BAR)->hidden = !browse || !a->html_shown || !a->html_bar;
    du_invalidate(a->ui, du_get(a->ui, MV_PREVIEW)->box);
}
static void set_mode(struct mail_app *a, enum mail_mode mode)
{
    a->mode = mode;
    set_hidden(a, MV_TREE, MV_ATTACHED, mode != MAIL_BROWSE); set_hidden(a, MV_B_NEW, MV_TOOLBAR, mode != MAIL_BROWSE);
    set_hidden(a, MV_C_FROM, MV_C_BCC, mode != MAIL_COMPOSE);
    set_hidden(a, MV_A_LIST, MV_A_TITLE, mode != MAIL_BOOK);
    html_widgets(a);
    du_get(a->ui, MV_A_GROUP)->hidden = mode != MAIL_BOOK || groups_mode || a->showing_results;
    if (mode == MAIL_COMPOSE) {
        set_hidden(a, MV_C_CC_LABEL, MV_C_CC, a->compose_news); set_hidden(a, MV_C_BCC_LABEL, MV_C_BCC, a->compose_news);
        du_set_text(du_get(a->ui, MV_C_TO_LABEL), a->compose_news ? _("Newsgroups:") : _("To:"));
    }
    if (mode == MAIL_BOOK) {
        for (int id = MV_A_NEW; id <= MV_A_ADD; id++) { struct du_widget *w = du_get(a->ui, id); w->hidden = !w->text[0]; }
        du_get(a->ui, MV_A_ADD)->hidden |= !a->showing_results;
    }
    du_focus(a->ui, mode == MAIL_COMPOSE ? MV_C_TO : mode == MAIL_BOOK ? MV_A_LIST : MV_LIST);
    du_invalidate(a->ui, (struct du_rect){0, 0, canvas_w(a), canvas_h(a)});
}

/* ---- compose ---- */
static int first_account(struct mail_app *a, int kind)
{ for (unsigned i = 0; i < a->account_count; i++) if (a->accounts[i].kind == kind) return (int)i; return -1; }
static void attached_label(struct mail_app *a)
{
    char line[512]; size_t o = 0; line[0] = 0;
    for (unsigned i = 0; i < a->attachment_count; i++) {
        const char *name = strrchr(a->attachments[i], '/'); name = name ? name + 1 : a->attachments[i];
        int k = snprintf(line + o, sizeof(line) - o, "%s%s", o ? ", " : _("Attach: "), name); if (k < 0 || (size_t)k >= sizeof(line) - o) break; o += (size_t)k;
    }
    du_set_text(du_get(a->ui, MV_C_ATTACHED), line);
}
static void from_label(struct mail_app *a)
{
    char line[300]; int k = a->compose_account;
    if (k >= 0) snprintf(line, sizeof(line), _("From: %s <%s> (%s)"), a->accounts[k].display, a->accounts[k].email, a->accounts[k].name);
    else snprintf(line, sizeof(line), "%s", _("From: no account. Use Tools > Add Mail Account first."));
    du_set_text(du_get(a->ui, MV_C_FROM), line);
}
void mail_compose(struct mail_app *a, int kind)
{
    a->compose_news = kind == 4 || kind == 5;
    a->compose_account = a->compose_news ? (a->nodes[a->current].kind == NODE_GROUP ? a->nodes[a->current].account : first_account(a, MAIL_ACCOUNT_NEWS)) : first_account(a, MAIL_ACCOUNT_MAIL);
    a->attachment_count = 0; a->reply_id[0] = a->references[0] = a->compose_draft[0] = 0;
    for (int id = MV_C_TO; id <= MV_C_BCC; id++) { struct du_widget *w = du_get(a->ui, id); if (w->kind == DU_EDIT) du_set_text(w, ""); }
    a->body.readonly = 0; du_ta_set_text(&a->body, "", 0);
    if (kind == 5 || (kind == 4 && !a->message)) { if (a->nodes[a->current].kind == NODE_GROUP) du_set_text(du_get(a->ui, MV_C_TO), strrchr(a->nodes[a->current].folder, '/') + 1); }
    if (kind >= 1 && kind <= 4 && a->message) {
        struct { char from[512], to[512], cc[512], subject[512], id[512], refs[512], reply_to[512], line[600], all[1100], addresses[16][160], out[1000], groups[256]; } *k = calloc(1, sizeof(*k));
        if (!k) return;
        char *from = k->from, *to = k->to, *cc = k->cc, *subject = k->subject, *id = k->id, *refs = k->refs, *reply_to = k->reply_to;
        const char *m = a->message; size_t n = a->message_length;
        if (mime_header(m, n, "Reply-To", reply_to, 512) || !reply_to[0]) mime_header(m, n, "From", reply_to, 512);
        mime_header(m, n, "From", from, 512); mime_header(m, n, "To", to, 512); mime_header(m, n, "Cc", cc, 512); mime_header(m, n, "Subject", subject, 512);
        mime_header_raw(m, n, "Message-ID", id, 512); mime_header_raw(m, n, "References", refs, 512);
        char *line = k->line;
        if (kind == 3) { mime_reply_subject(subject, "Fw: ", line, sizeof(k->line)); }
        else {
            mime_reply_subject(subject, "Re: ", line, sizeof(k->line));
            if (kind == 4) { if (!mime_header_raw(m, n, "Newsgroups", k->groups, sizeof(k->groups))) du_set_text(du_get(a->ui, MV_C_TO), k->groups); }
            else du_set_text(du_get(a->ui, MV_C_TO), reply_to);
            if (kind == 2) {                                  /* Reply All: the other recipients, without this account */
                snprintf(k->all, sizeof(k->all), "%s%s%s", to, to[0] && cc[0] ? ", " : "", cc);
                int count = mime_addresses(k->all, k->addresses, 16); size_t o = 0; char *out = k->out; out[0] = 0;
                for (int i = 0; i < count; i++) {
                    if (a->compose_account >= 0 && !strcasecmp(k->addresses[i], a->accounts[a->compose_account].email)) continue;
                    int w = snprintf(out + o, sizeof(k->out) - o, "%s%s", o ? ", " : "", k->addresses[i]); if (w < 0 || (size_t)w >= sizeof(k->out) - o) break; o += (size_t)w;
                }
                du_set_text(du_get(a->ui, MV_C_CC), out);
            }
            snprintf(a->reply_id, sizeof(a->reply_id), "%.255s", id);
            snprintf(a->references, sizeof(a->references), "%s%s%s", refs, refs[0] && id[0] ? " " : "", id);
        }
        du_set_text(du_get(a->ui, MV_C_SUBJECT), line);
        char *text = NULL, *quoted = NULL;
        if (!mime_display_text(m, n, &text) && !mime_quote(text, from, &quoted)) { a->body.readonly = 0; du_ta_set_text(&a->body, quoted, strlen(quoted)); a->body.cursor = a->body.anchor = 0; }
        free(text); free(quoted); free(k);
    }
    from_label(a); attached_label(a); set_mode(a, MAIL_COMPOSE);
}
void mail_compose_attach(struct mail_app *a, const char *file)
{
    mail_compose(a, 0);
    if (!file || !file[0] || a->attachment_count >= MAIL_ATTACHMENTS || strlen(file) >= sizeof(a->attachments[0])) return;
    snprintf(a->attachments[a->attachment_count++], sizeof(a->attachments[0]), "%s", file);
    const char *name = strrchr(file, '/'); name = name ? name + 1 : file;
    du_set_text(du_get(a->ui, MV_C_SUBJECT), name);
    attached_label(a);
    du_focus(a->ui, MV_C_TO);
}
static __attribute__((noinline)) void open_draft(struct mail_app *a, int index)
{
    if (index < 0 || (unsigned)index >= a->list_count) return;
    char *m; size_t n; if (store_read(&a->store, "Drafts", a->list[index].file, &m, &n)) return;
    mail_compose(a, 0);
    char value[1040]; static const struct { const char *name; int id; } fields[] = {{"To", MV_C_TO}, {"Cc", MV_C_CC}, {"Bcc", MV_C_BCC}, {"Subject", MV_C_SUBJECT}};
    for (unsigned i = 0; i < 4; i++) if (mime_header(m, n, fields[i].name, value, sizeof(value)) != -ENOENT) du_set_text(du_get(a->ui, fields[i].id), value);
    char *text = NULL; if (!mime_display_text(m, n, &text)) du_ta_set_text(&a->body, text, strlen(text));
    free(text); free(m);
    snprintf(a->compose_draft, sizeof(a->compose_draft), "%s", a->list[index].file);
}
static const int recipient_fields[3] = {MV_C_TO, MV_C_CC, MV_C_BCC};
static int resolve_field(struct mail_app *a, int id)
{
    struct du_widget *w = du_get(a->ui, id); if (!w->text[0]) return 0;
    char out[DU_TEXT_MAX]; int e = wab_resolve(a->book, w->text, out, sizeof(out));
    if (e != -E2BIG) du_set_text(w, out);
    return e;
}
int mail_send_compose(struct mail_app *a, int draft)
{
    if (a->compose_account < 0) { info(a, a->compose_news ? _("Add a news account first (Tools > Add News Account).") : _("Add a mail account first (Tools > Add Mail Account)."), DU_DLG_ICON_WARNING); return -ENOENT; }
    if (a->book) (void)people_load(a->book_dir, a->book);
    if (!a->compose_news && !draft) {                                /* group names become their members first */
        load_groups(a);
        char *expanded = a->group_total ? malloc(DU_TEXT_MAX) : NULL;
        for (int i = 0; expanded && i < 3; i++) {
            struct du_widget *w = du_get(a->ui, recipient_fields[i]);
            if (wab_expand_groups(a->groups, a->group_total, w->text, expanded, DU_TEXT_MAX)) { free(expanded); info(a, _("The group has too many members for one recipient field."), DU_DLG_ICON_WARNING); return -E2BIG; }
            du_set_text(w, expanded);
        }
        free(expanded);
    }
    if (!a->compose_news && !draft) {
        int e = 0; for (int i = 0; i < 3; i++) if (resolve_field(a, recipient_fields[i]) == -ENOENT) e = -ENOENT;
        if (e) { info(a, _("Some names could not be matched to an e-mail address in the Address Book. Type full addresses (name@example.com)."), DU_DLG_ICON_WARNING); return e; }
        if (!du_get(a->ui, MV_C_TO)->text[0] && !du_get(a->ui, MV_C_CC)->text[0] && !du_get(a->ui, MV_C_BCC)->text[0]) { info(a, _("The message must have at least one recipient."), DU_DLG_ICON_WARNING); return -EDESTADDRREQ; }
    }
    if (a->compose_news && !draft && !du_get(a->ui, MV_C_TO)->text[0]) { info(a, _("Type the newsgroup to post to."), DU_DLG_ICON_WARNING); return -EDESTADDRREQ; }
    const struct mail_account *acc = &a->accounts[a->compose_account];
    char from[300]; const char *display = acc->display[0] ? acc->display : acc->name;
    const char *email = acc->email[0] ? acc->email : first_account(a, MAIL_ACCOUNT_MAIL) >= 0 ? a->accounts[first_account(a, MAIL_ACCOUNT_MAIL)].email : "";
    snprintf(from, sizeof(from), "%s <%s>", display, email);
    struct mime_attachment att[MAIL_ATTACHMENTS];
    for (unsigned i = 0; i < a->attachment_count; i++) att[i] = (struct mime_attachment){a->attachments[i], NULL};
    const char *host = strchr(email, '@');
    struct mime_compose c = {.from = from, .to = a->compose_news ? NULL : du_get(a->ui, MV_C_TO)->text, .cc = a->compose_news ? NULL : du_get(a->ui, MV_C_CC)->text,
        .bcc = a->compose_news ? NULL : du_get(a->ui, MV_C_BCC)->text, .subject = du_get(a->ui, MV_C_SUBJECT)->text, .body = a->body.text,
        .newsgroups = a->compose_news ? du_get(a->ui, MV_C_TO)->text : NULL, .in_reply_to = a->reply_id, .references = a->references,
        .attachments = att, .attachment_count = a->attachment_count, .date = time(NULL), .host = host ? host + 1 : "ciukios", .serial = ++a->serial, .keep_bcc = 1,
        .html = a->compose_html && !a->compose_news};                 /* news articles stay plain text, as Outlook Express posts them */
    char *m; size_t n; int e = mime_build(&c, &m, &n);
    if (e) { char text[300]; info(a, error_text(a, e, text, sizeof(text)), DU_DLG_ICON_ERROR); return e; }
    if (a->compose_news && !draft) {
        free(a->job_article); a->job_article = m; a->job_article_length = n; a->job_account = a->compose_account;
        mail_start_job(a, JOB_POST); set_mode(a, MAIL_BROWSE); return 0;
    }
    char file[24]; e = store_add(&a->store, draft ? "Drafts" : "Outbox", m, n, draft ? MAIL_FLAG_READ : 0, file); free(m);
    if (e) { char text[300]; info(a, error_text(a, e, text, sizeof(text)), DU_DLG_ICON_ERROR); return e; }
    if (a->compose_draft[0]) (void)store_delete(&a->store, "Drafts", a->compose_draft);
    a->compose_draft[0] = 0;
    set_mode(a, MAIL_BROWSE); rebuild_tree(a); load_list(a);
    if (!draft) mail_start_job(a, JOB_SEND_RECEIVE);
    return 0;
}

/* ---- the worker ---- */
static void job_progress(void *ctx, unsigned done, unsigned total) { struct mail_app *a = ctx; a->job_done = done; a->job_total = total; }
static int slot_password(struct mail_app *a, int slot, const char **out)
{ *out = a->have_password[slot] ? a->passwords[slot] : NULL; return 0; }
static void job_work(void *arg)
{
    struct mail_app *a = arg; const char *password;
    struct mail_net net = {.connect = mail_connector, .ctx = mail_connector_ctx, .cancel = &a->cancel, .progress = job_progress, .progress_ctx = a};
    int e = 0; memset(&a->job_result, 0, sizeof(a->job_result));
    switch (a->job_kind) {
    case JOB_SEND_RECEIVE:
        for (unsigned k = 0; k < a->account_count && !e; k++) {
            const struct mail_account *acc = &a->accounts[k]; slot_password(a, (int)k, &password);
            if (acc->kind == MAIL_ACCOUNT_MAIL) {
                e = smtp_send_outbox(&net, &a->store, acc, password, &a->job_result);
                a->job_result.idle = 0;
                if (!e) e = acc->imap ? imap_sync(&net, &a->store, acc, password, &a->job_result) : pop3_receive(&net, &a->store, acc, password, &a->job_result);
                a->idle_capable[k] = acc->imap && a->job_result.idle;   /* fx-mail round 2: read by the UI after the job */
            } else if (acc->kind == MAIL_ACCOUNT_NEWS) {
                char (*groups)[128] = calloc(64, 128); int g = groups ? store_subscribed(&a->store, acc->id, groups, 64) : -ENOMEM;
                for (int i = 0; i < g && !e; i++) e = nntp_headers(&net, &a->store, acc, password, groups[i], 300, &a->job_result);
                if (g < 0) e = g; free(groups);
            }
        }
        break;
    case JOB_GROUPS: slot_password(a, a->job_account, &password); e = nntp_list_groups(&net, &a->store, &a->accounts[a->job_account], password, &a->job_found); break;
    case JOB_HEADERS: slot_password(a, a->job_account, &password); e = nntp_headers(&net, &a->store, &a->accounts[a->job_account], password, a->job_group, 300, &a->job_result); break;
    case JOB_ARTICLE: slot_password(a, a->job_account, &password); e = nntp_article(&net, &a->store, &a->accounts[a->job_account], password, a->job_group, a->job_number); break;
    case JOB_POST: slot_password(a, a->job_account, &password); e = nntp_post(&net, &a->accounts[a->job_account], password, a->job_article, a->job_article_length); break;
    case JOB_IDLE:                                               /* fx-mail round 2: RFC 2177, the copies taken when the job started */
        for (unsigned i = 0; i < a->idle_count; i++) {             /* round 3: every account at once */
            slot_password(a, a->idle_slots[i], &password);
            a->idle_list[i] = (struct imap_idle_account){.account = &a->idle_copies[i], .password = password};
        }
        e = imap_idle_accounts(&net, a->idle_list, a->idle_count, IMAP_IDLE_MAX_MS, &a->idle_stop);
        if (e > 0) a->idle_changed = 1;
        if (e > 0) e = 0;
        break;
    case JOB_IMAP_FOLDER: slot_password(a, a->job_account, &password);
        e = imap_folder(&net, &a->store, &a->accounts[a->job_account], password, (enum imap_folder_op)a->job_imap_op, a->job_imap_name, a->job_imap_new); break;
    case JOB_LDAP: {
        int slot = MAIL_ACCOUNTS + a->job_account; slot_password(a, slot, &password);
        unsigned cap = a->directories[a->job_account].max_results ? a->directories[a->job_account].max_results : 100;
        free(a->results); a->results = calloc(cap, sizeof(*a->results)); a->result_count = 0;
        e = a->results ? ldap_search(&net, &a->directories[a->job_account], password, a->job_query, a->results, cap, &a->job_found) : -ENOMEM;
        break;
    }
    default: break;
    }
    snprintf(a->job_message, sizeof(a->job_message), "%s", net.error);
    a->job_error = e;
}
/* Which password slot a job needs, or -1. */
static int job_slot(struct mail_app *a, enum mail_job kind)
{
    if (kind == JOB_LDAP) return a->directories[a->job_account].user[0] ? MAIL_ACCOUNTS + a->job_account : -1;
    if (kind == JOB_SEND_RECEIVE) {
        for (unsigned k = 0; k < a->account_count; k++) {
            const struct mail_account *acc = &a->accounts[k];
            if ((acc->kind == MAIL_ACCOUNT_MAIL || acc->news_auth) && !a->have_password[k]) return (int)k;
        }
        return -1;
    }
    if (kind == JOB_IMAP_FOLDER) return a->have_password[a->job_account] ? -1 : a->job_account;
    return a->accounts[a->job_account].news_auth && !a->have_password[a->job_account] ? a->job_account : -1;
}
static void password_dialog(struct mail_app *a, int slot);
/* fx-mail round 2: a job other than IDLE is running (IDLE only waits and gives way). */
static int job_busy(struct mail_app *a) { return a->job.started && a->job_kind != JOB_IDLE; }
static int starting_auto;                                        /* the next mail_start_job comes from the timer or IDLE */
static void auto_start(struct mail_app *a, enum mail_job kind) { starting_auto = 1; mail_start_job(a, kind); starting_auto = 0; }
/* IDLE on every IMAP account whose server offered it at the last synchronization (round 3: not only
 * the first), one connection each, at most IMAP_IDLE_ACCOUNTS. */
static void start_idle(struct mail_app *a)
{
    if (!a->options.idle || a->idle_failed || a->job.started || !mail_connector) return;
    a->idle_count = 0;
    for (unsigned k = 0; k < a->account_count && a->idle_count < IMAP_IDLE_ACCOUNTS; k++) {
        if (!a->accounts[k].imap || !a->idle_capable[k] || !a->have_password[k] || a->idle_refused[k]) continue;
        a->idle_copies[a->idle_count] = a->accounts[k]; a->idle_slots[a->idle_count++] = (int)k;
    }
    if (!a->idle_count) return;
    a->idle_stop = 0; a->job_kind = JOB_IDLE; a->cancel = 0; a->auto_job = 1;
    if (cp_job_start(&a->job, job_work, a, NULL, NULL)) { a->job_kind = JOB_NONE; a->auto_job = 0; a->idle_failed = 1; }
}
/* Ends IDLE at once (abrupt: no DONE) for an action that cannot wait, such as editing the accounts. */
static void stop_idle_now(struct mail_app *a)
{
    if (!a->job.started || a->job_kind != JOB_IDLE) return;
    a->cancel = 1; a->idle_stop = 1; cp_job_finish(&a->job); a->job_kind = JOB_NONE; a->auto_job = 0;
}
void mail_start_job(struct mail_app *a, enum mail_job kind)
{
    int automatic = starting_auto;
    if (a->job.started && a->job_kind == JOB_IDLE) {             /* IDLE gives way: DONE, LOGOUT, then this job (job_finished) */
        if (!a->queued_job || !automatic) { a->queued_job = kind; a->queued_auto = automatic; }
        a->idle_stop = 1; return;
    }
    if (a->job.started) { if (!automatic) status(a, _("Another transfer is still running.")); return; }
    if (!mail_connector) { if (!automatic) info(a, _("The network is not available."), DU_DLG_ICON_WARNING); return; }
    if (kind != JOB_LDAP && !a->account_count) { if (!automatic) info(a, _("Add a mail or news account first (Tools menu)."), DU_DLG_ICON_INFO); return; }
    int slot = job_slot(a, kind);
    if (slot >= 0 && !a->have_password[slot]) {
        if (automatic) { status(a, _("Automatic check skipped: a password is needed (Tools > Send and Receive).")); return; }
        a->pending_job = kind; password_dialog(a, slot); return;
    }
    if (kind == JOB_HEADERS || kind == JOB_ARTICLE) { snprintf(a->job_group, sizeof(a->job_group), "%s", a->pending_group); a->job_number = a->pending_number; }
    if (kind == JOB_SEND_RECEIVE) { a->idle_changed = 0; if (!automatic) { a->idle_failed = 0; memset(a->idle_refused, 0, sizeof(a->idle_refused)); } }
    a->job_kind = kind; a->cancel = 0; a->job_done = a->job_total = 0; a->job_message[0] = 0; a->auto_job = automatic;
    int e = cp_job_start(&a->job, job_work, a, NULL, NULL);
    if (e) { a->job_kind = JOB_NONE; a->auto_job = 0; if (!automatic) { char text[300]; info(a, error_text(a, e, text, sizeof(text)), DU_DLG_ICON_ERROR); } return; }
    status(a, kind == JOB_SEND_RECEIVE ? _("Sending and receiving...") : kind == JOB_LDAP ? _("Searching the directory service...") :
              kind == JOB_POST ? _("Posting the article...") : kind == JOB_IMAP_FOLDER ? _("Updating the folders on the IMAP server...") :
              _("Downloading from the news server..."));
}
static void job_finished(struct mail_app *a)
{
    cp_job_finish(&a->job);
    enum mail_job kind = a->job_kind; int e = a->job_error, automatic = a->auto_job; a->job_kind = JOB_NONE; a->auto_job = 0;
    char text[400];
    if (kind == JOB_IDLE) {                                      /* fx-mail round 2 */
        int queued = a->queued_job, queued_auto = a->queued_auto; a->queued_job = JOB_NONE;
        /* round 3: an account that failed waits for the next Send and Receive, the others go on */
        int refused = -1;
        for (unsigned i = 0; i < a->idle_count; i++) {
            int r = a->idle_list[i].result, k = a->idle_slots[i];
            if (r >= 0 || r == -ECANCELED || k < 0 || (unsigned)k >= MAIL_ACCOUNTS) continue;
            a->idle_refused[k] = 1; if (r == -EPERM) a->have_password[k] = 0;
            if (refused < 0) refused = k;
        }
        if (e && (e != -ECANCELED || !queued)) {                  /* every account failed, or View > Stop: no IDLE until the next Send and Receive */
            a->idle_failed = 1;
            if (e != -ECANCELED) status(a, _("Waiting for new IMAP mail stopped: the connection to the server failed."));
        } else if (refused >= 0 && (unsigned)refused < a->account_count) {
            snprintf(text, sizeof(text), _("Waiting for new mail on %s stopped: the connection to the server failed."), a->accounts[refused].name); status(a, text);
        }
        if (queued) { starting_auto = queued_auto; mail_start_job(a, (enum mail_job)queued); starting_auto = 0; }
        else if (!e && a->idle_changed) auto_start(a, JOB_SEND_RECEIVE);
        else if (!e) start_idle(a);                               /* RFC 2177 section 3: re-issued at least every 29 minutes */
        return;
    }
    if (kind == JOB_POST) { free(a->job_article); a->job_article = NULL; }
    if (e == -EPERM) {                                          /* a wrong password is forgotten so the next attempt asks again */
        int slot = kind == JOB_LDAP ? MAIL_ACCOUNTS + a->job_account : kind == JOB_SEND_RECEIVE ? -1 : a->job_account;
        if (slot < 0) memset(a->have_password, 0, MAIL_ACCOUNTS); else a->have_password[slot] = 0;
    }
    if (e && automatic) status(a, error_text(a, e, text, sizeof(text)));   /* the timer's checks never open a dialog */
    else if (e) { info(a, error_text(a, e, text, sizeof(text)), e == -ECANCELED ? DU_DLG_ICON_INFO : DU_DLG_ICON_ERROR); status(a, _("Ready")); }
    if (kind == JOB_SEND_RECEIVE || kind == JOB_HEADERS) {
        /* round 2: the message being read stays selected after a (periodic) check */
        char keep[24] = ""; const char *folder = current_folder(a);
        if (folder && a->selected >= 0 && (unsigned)a->selected < a->list_count) snprintf(keep, sizeof(keep), "%s", a->list[a->selected].file);
        rebuild_tree(a); load_list(a);
        for (unsigned i = 0; keep[0] && i < a->list_count; i++) if (!strcmp(a->list[i].file, keep)) { du_get(a->ui, MV_LIST)->active = i; show_message(a, (int)i); break; }
        snprintf(text, sizeof(text), _("%u sent, %u received, %u news headers."), a->job_result.sent, a->job_result.received, a->job_result.articles);
        if (!e) status(a, text);
        if (a->job_result.uncertain) info(a, _("A message in the Outbox may already have been delivered: the connection was lost before the server confirmed it. It will not be sent again automatically; delete it or move it to Drafts and send it again."), DU_DLG_ICON_WARNING);
    } else if (kind == JOB_ARTICLE) {
        int keep = a->selected; load_list(a);
        for (unsigned i = 0; i < a->list_count; i++) if (a->list[i].number == a->job_number) keep = (int)i;
        if (!e) { struct du_widget *w = du_get(a->ui, MV_LIST); w->active = (unsigned)keep; show_message(a, keep); }
    } else if (kind == JOB_GROUPS) {
        snprintf(text, sizeof(text), P_("%u newsgroup downloaded.", "%u newsgroups downloaded.", a->job_found), a->job_found);
        if (!e) status(a, text);
        mail_show_book(a);
    } else if (kind == JOB_LDAP) {
        a->result_count = e ? 0 : a->job_found; a->showing_results = 1; mail_show_book(a);
        snprintf(text, sizeof(text), P_("%u entry found.", "%u entries found.", a->result_count), a->result_count); status(a, text);
    } else if (kind == JOB_POST && !e) status(a, _("Article posted."));
    else if (kind == JOB_IMAP_FOLDER) {                          /* the tree shows the server's folders after the next Send/Receive */
        if (!e) { status(a, _("The folder was changed on the IMAP server.")); a->current = 0; rebuild_tree(a); load_list(a); mail_start_job(a, JOB_SEND_RECEIVE); }
    }
    /* round 2: new mail reported by IDLE while another job ran, else IDLE again */
    if (!a->job.started) { if (a->idle_changed) auto_start(a, JOB_SEND_RECEIVE); else if (!e || kind != JOB_SEND_RECEIVE) start_idle(a); }
    if (kind == JOB_SEND_RECEIVE && a->options.check_minutes) a->next_check = mail_now_ms() + a->options.check_minutes * 60000ull;
}
/* fx-mail round 2: Tools > Options > "Check for new messages every N minutes". */
void mail_periodic(struct mail_app *a, uint64_t now)
{
    if (!a->options.check_minutes || !a->store_ready) return;
    uint64_t every = a->options.check_minutes * 60000ull;
    if (!a->next_check || a->next_check > now + every) a->next_check = now + every;
    if (now < a->next_check || job_busy(a)) return;
    a->next_check = now + every;
    auto_start(a, JOB_SEND_RECEIVE);
}
void mail_tick(struct mail_app *a)
{
    mail_service(a);
    if (a->job.started && cp_job_ready(&a->job)) job_finished(a);
    else if (!a->job.started || a->job_kind == JOB_IDLE) mail_periodic(a, mail_now_ms());
    else if (a->job.started && a->job_total) {
        char text[128]; snprintf(text, sizeof(text), _("Working: %u of %u..."), a->job_done, a->job_total); status(a, text);
    }
}

/* ---- dialogs ---- */
static const char *ok_cancel[2];
static void buttons_init(void) { ok_cancel[0] = "OK"; ok_cancel[1] = _("Cancel"); }
static void row(struct mail_app *a, unsigned slot, int y, const char *label, const char *value, int id)
{
    du_property_control(a->ui, slot, DU_LABEL, 0, (struct du_rect){16, y + 3, 170, 20}, label);
    du_property_control(a->ui, slot + 1, DU_EDIT, id, (struct du_rect){190, y, 250, 24}, value);
}
static int password_accept(struct du_ui *ui, int button, void *ctx)
{
    struct mail_app *a = ctx; if (button == 1) { a->pending_job = JOB_NONE; return 0; }
    const char *p = ui->dialog.items[5].text; if (strlen(p) >= sizeof(a->passwords[0])) return 1;
    snprintf(a->passwords[a->password_for], sizeof(a->passwords[0]), "%s", p); a->have_password[a->password_for] = 1;
    return 0;
}
static void password_dialog(struct mail_app *a, int slot)
{
    buttons_init(); a->password_for = slot;
    const char *name = slot < MAIL_ACCOUNTS ? a->accounts[slot].name : a->directories[slot - MAIL_ACCOUNTS].name;
    const char *user = slot < MAIL_ACCOUNTS ? a->accounts[slot].user : a->directories[slot - MAIL_ACCOUNTS].user;
    char text[300]; snprintf(text, sizeof(text), _("Type the password for %s on %s."), user, name);
    du_form_dialog(a->ui, MD_PASSWORD, _("Logon"), text, 460, 150, ok_cancel, 2, 1);
    a->ui->dialog.accept = password_accept; a->ui->dialog.accept_ctx = a;
    du_property_control(a->ui, 4, DU_LABEL, 0, (struct du_rect){16, 58, 170, 20}, _("&Password:"));
    du_property_control(a->ui, 5, DU_EDIT, 401, (struct du_rect){190, 54, 250, 24}, "")->secret = 1;
    a->ui->dialog.focus = 5;
}
static int editing_account = -1, editing_kind;
void mail_open_account_dialog(struct mail_app *a, int kind)
{
    buttons_init(); editing_kind = kind;
    struct mail_account blank = {.kind = kind, .port = kind == MAIL_ACCOUNT_NEWS ? 119 : kind == 3 ? 389 : 110, .smtp_port = 25};
    struct ldap_directory dir = {.port = 389, .timeout_s = 60, .max_results = 100};
    const struct mail_account *acc = editing_account >= 0 && kind != 3 ? &a->accounts[editing_account] : &blank;
    if (editing_account >= 0 && kind == 3) dir = a->directories[editing_account];
    char port[16], smtp_port[16];
    snprintf(port, sizeof(port), "%u", kind == 3 ? dir.port : acc->port); snprintf(smtp_port, sizeof(smtp_port), "%u", acc->smtp_port);
    const char *title = kind == MAIL_ACCOUNT_MAIL ? _("Mail Account Properties") : kind == MAIL_ACCOUNT_NEWS ? _("News Account Properties") : _("Directory Service Properties");
    du_form_dialog(a->ui, MD_ACCOUNT, title, _("Type the information your Internet service provider or administrator gave you."), 470, kind == MAIL_ACCOUNT_MAIL ? 430 : 330, ok_cancel, 2, 1);
    static struct du_item incoming[2]; incoming[0] = (struct du_item){.text = {"POP3"}}; incoming[1] = (struct du_item){.text = {"IMAP"}};   /* l10n-ignore: protocol names */
    a->ui->dialog.accept_ctx = a;
    int y = 44;
    row(a, 4, y, _("&Account name:"), kind == 3 ? dir.name : acc->name, 410); y += 28;
    row(a, 6, y, kind == MAIL_ACCOUNT_MAIL ? _("&Incoming mail server:") : kind == MAIL_ACCOUNT_NEWS ? _("&News server (NNTP):") : _("&Directory server (LDAP):"), kind == 3 ? dir.server : acc->server, 411);
    if (kind == MAIL_ACCOUNT_MAIL) {                                 /* "My incoming mail server is a POP3/IMAP server" */
        a->ui->dialog.items[7].box.w = 164;
        struct du_widget *w = du_property_control(a->ui, 22, DU_COMBO, 420, (struct du_rect){360, y, 80, 24}, "");
        w->items = incoming; w->count = 2; w->value = acc->imap ? 1 : 0;
    }
    y += 28;
    row(a, 8, y, _("&Port:"), port, 412);
    if (kind != 3) {                                                 /* "This server requires a secure connection (SSL)" */
        a->ui->dialog.items[9].box.w = 70;
        du_property_control(a->ui, kind == MAIL_ACCOUNT_MAIL ? 23 : 17, DU_CHECKBOX, 421, (struct du_rect){270, y + 1, 176, 22}, _("Secure connection (&SSL)"))->value = acc->security != MAIL_SECURITY_NONE;
    }
    y += 28;
    row(a, 10, y, kind == 3 ? _("Search &base:") : _("&Display name:"), kind == 3 ? dir.base : acc->display, 413); y += 28;
    row(a, 12, y, _("&E-mail address:"), kind == 3 ? "" : acc->email, 414); if (kind == 3) { a->ui->dialog.items[12].hidden = a->ui->dialog.items[13].hidden = 1; } y += 28;
    row(a, 14, y, _("Account &user name:"), kind == 3 ? dir.user : acc->user, 415); y += 28;
    unsigned slot = 16;
    if (kind == MAIL_ACCOUNT_MAIL) {
        row(a, 16, y, _("&Outgoing mail (SMTP):"), acc->smtp, 416); y += 28;
        row(a, 18, y, _("SMTP p&ort:"), smtp_port, 417);
        a->ui->dialog.items[19].box.w = 70;
        du_property_control(a->ui, 24, DU_CHECKBOX, 422, (struct du_rect){270, y + 1, 176, 22}, _("Secure c&onnection (SSL)"))->value = acc->smtp_security != MAIL_SECURITY_NONE;
        y += 30;
        du_property_control(a->ui, 20, DU_CHECKBOX, 418, (struct du_rect){16, y, 430, 22}, _("&Leave a copy of messages on server"))->value = acc->leave_on_server; y += 24;
        du_property_control(a->ui, 21, DU_CHECKBOX, 419, (struct du_rect){16, y, 430, 22}, _("My server &requires authentication"))->value = acc->smtp_auth; y += 22;
        /* round 3 (D6): Outlook Express' logon option; the password never crosses the network */
        du_property_control(a->ui, 25, DU_CHECKBOX, 423, (struct du_rect){16, y, 430, 22}, _("Log on using Secure Pass&word Authentication"))->value = acc->spa;
        slot = 26;
    } else if (kind == MAIL_ACCOUNT_NEWS) {
        du_property_control(a->ui, 16, DU_CHECKBOX, 419, (struct du_rect){16, y + 2, 430, 22}, _("This server &requires me to log on"))->value = acc->news_auth;
        slot = 18;
    }
    du_property_control(a->ui, slot, DU_LABEL, 0, (struct du_rect){16, kind == MAIL_ACCOUNT_MAIL ? 430 - 92 : 330 - 100, 430, 20}, "");
    a->ui->dialog.focus = 5;
}
/* Reads the account dialog into acc; -EINVAL with the message in the dialog's last label. */
int mail_account_from_dialog(struct mail_app *a, struct mail_account *acc)
{
    struct du_dialog *d = &a->ui->dialog; memset(acc, 0, sizeof(*acc));
    acc->kind = editing_kind;
    if (editing_account >= 0) snprintf(acc->id, sizeof(acc->id), "%s", a->accounts[editing_account].id);
    else for (unsigned n = 1; n < 1000 && !acc->id[0]; n++) {
        char id[16]; snprintf(id, sizeof(id), "%s%u", editing_kind == MAIL_ACCOUNT_NEWS ? "news" : "mail", n); int used = 0;   /* l10n-ignore */
        for (unsigned k = 0; k < a->account_count; k++) used |= !strcmp(a->accounts[k].id, id);
        if (!used) strcpy(acc->id, id);
    }
    #define FIELD(dst, slot) do { if (strlen(d->items[slot].text) >= sizeof(dst)) return -EINVAL; strcpy(dst, d->items[slot].text); } while (0)
    FIELD(acc->name, 5); FIELD(acc->server, 7); FIELD(acc->display, 11); FIELD(acc->email, 13); FIELD(acc->user, 15);
    acc->port = (unsigned)strtoul(d->items[9].text, NULL, 10);
    if (editing_kind == MAIL_ACCOUNT_MAIL) {
        FIELD(acc->smtp, 17); acc->smtp_port = (unsigned)strtoul(d->items[19].text, NULL, 10);
        acc->leave_on_server = d->items[20].value; acc->smtp_auth = d->items[21].value; acc->spa = d->items[25].value != 0;
        acc->imap = d->items[22].value == 1;
        /* The usual port of the other protocol follows the server type. */
        if (acc->imap && acc->port == mail_default_port(MAIL_PROTO_POP3, 0)) acc->port = mail_default_port(MAIL_PROTO_IMAP, 0);
        if (acc->imap && acc->port == mail_default_port(MAIL_PROTO_POP3, 1)) acc->port = mail_default_port(MAIL_PROTO_IMAP, 1);
        if (!acc->imap && acc->port == mail_default_port(MAIL_PROTO_IMAP, 0)) acc->port = mail_default_port(MAIL_PROTO_POP3, 0);
        if (!acc->imap && acc->port == mail_default_port(MAIL_PROTO_IMAP, 1)) acc->port = mail_default_port(MAIL_PROTO_POP3, 1);
        /* SSL on the protocol's usual port upgrades with STARTTLS, any other port is TLS from the start. */
        acc->security = d->items[23].value ? mail_security_for_port(acc->imap ? MAIL_PROTO_IMAP : MAIL_PROTO_POP3, acc->port) : MAIL_SECURITY_NONE;
        acc->smtp_security = d->items[24].value ? mail_security_for_port(MAIL_PROTO_SMTP, acc->smtp_port) : MAIL_SECURITY_NONE;
    } else {
        acc->news_auth = d->items[16].value;
        acc->security = d->items[17].value ? mail_security_for_port(MAIL_PROTO_NNTP, acc->port) : MAIL_SECURITY_NONE;
    }
    #undef FIELD
    return store_account_valid(acc) ? 0 : -EINVAL;
}
static int account_accept(struct du_ui *ui, int button, void *ctx)
{
    struct mail_app *a = ctx; if (button == 1) return 0;
    struct du_dialog *d = &ui->dialog; unsigned last = editing_kind == MAIL_ACCOUNT_MAIL ? 26 : editing_kind == MAIL_ACCOUNT_NEWS ? 18 : 16;
    if (editing_kind == 3) {
        struct ldap_directory dir = {0};
        if (strlen(d->items[5].text) >= sizeof(dir.name) || strlen(d->items[7].text) >= sizeof(dir.server) || strlen(d->items[11].text) >= sizeof(dir.base) || strlen(d->items[15].text) >= sizeof(dir.user)) return 1;
        strcpy(dir.name, d->items[5].text); strcpy(dir.server, d->items[7].text); strcpy(dir.base, d->items[11].text); strcpy(dir.user, d->items[15].text);
        dir.port = (unsigned)strtoul(d->items[9].text, NULL, 10); dir.timeout_s = 60; dir.max_results = 100;
        if (!ldap_directory_valid(&dir) || !dir.port) { du_set_text(&d->items[last], _("Type a name, a server name without spaces and a port.")); return 1; }
        unsigned at = editing_account >= 0 ? (unsigned)editing_account : a->directory_count;
        if (at >= LDAP_DIRECTORIES) { du_set_text(&d->items[last], _("No more directory services can be added.")); return 1; }
        struct ldap_directory saved = a->directories[at]; a->directories[at] = dir;
        if (ldap_directories_save(a->book_dir, a->directories, at == a->directory_count ? a->directory_count + 1 : a->directory_count)) {
            a->directories[at] = saved; du_set_text(&d->items[last], _("The directory service could not be saved.")); return 1; }
        if (at == a->directory_count) a->directory_count++;
        a->have_password[MAIL_ACCOUNTS + at] = 0; return 0;
    }
    struct mail_account acc;
    if (mail_account_from_dialog(a, &acc)) {
        du_set_text(&d->items[last], editing_kind == MAIL_ACCOUNT_MAIL ? _("Fill in the account name, both servers, the ports and an e-mail address.") : _("Fill in the account name, the server and the port."));
        return 1;
    }
    unsigned at = editing_account >= 0 ? (unsigned)editing_account : a->account_count;
    if (at >= MAIL_ACCOUNTS) { du_set_text(&d->items[last], _("No more accounts can be added.")); return 1; }
    struct mail_account saved = a->accounts[at]; a->accounts[at] = acc;
    if (store_accounts_save(&a->store, a->accounts, at == a->account_count ? a->account_count + 1 : a->account_count)) {
        a->accounts[at] = saved; du_set_text(&d->items[last], _("The account could not be saved.")); return 1; }
    if (at == a->account_count) a->account_count++;
    a->have_password[at] = 0; memset(a->passwords[at], 0, sizeof(a->passwords[at]));
    rebuild_tree(a); return 0;
}
/* fx-mail round 2: Tools > Options, the General page items of Outlook Express 5 that apply here. */
static int options_accept(struct du_ui *ui, int button, void *ctx)
{
    struct mail_app *a = ctx; if (button == 1) return 0;
    struct du_dialog *d = &ui->dialog; char *end; unsigned long minutes = strtoul(d->items[5].text, &end, 10);
    if (d->items[4].value && (end == d->items[5].text || *end || !minutes || minutes > MAIL_CHECK_MAX)) {
        du_set_text(&d->items[8], _("Type a number of minutes from 1 to 480.")); return 1; }
    struct mail_options o = {d->items[4].value ? (unsigned)minutes : 0, d->items[7].value != 0};
    if (store_options_save(&a->store, &o)) { du_set_text(&d->items[8], _("The options could not be saved.")); return 1; }
    a->options = o; a->next_check = 0; a->idle_failed = 0;
    if (!o.idle && a->job.started && a->job_kind == JOB_IDLE) a->idle_stop = 1;
    else if (o.idle) start_idle(a);
    return 0;
}
void mail_options_dialog(struct mail_app *a)
{
    buttons_init();
    char minutes[16]; snprintf(minutes, sizeof(minutes), "%u", a->options.check_minutes ? a->options.check_minutes : 30);
    du_form_dialog(a->ui, MD_OPTIONS, _("Options"), _("Sending and receiving messages"), 470, 190, ok_cancel, 2, 1);
    a->ui->dialog.accept = options_accept; a->ui->dialog.accept_ctx = a;
    du_property_control(a->ui, 4, DU_CHECKBOX, 430, (struct du_rect){16, 52, 224, 22}, _("Check for new &messages every"))->value = a->options.check_minutes != 0;
    du_property_control(a->ui, 5, DU_EDIT, 431, (struct du_rect){244, 50, 50, 24}, minutes);
    du_property_control(a->ui, 6, DU_LABEL, 0, (struct du_rect){302, 54, 150, 20}, _("minute(s)"));
    du_property_control(a->ui, 7, DU_CHECKBOX, 432, (struct du_rect){16, 82, 440, 22}, _("&Notify me at once of new mail on IMAP servers (IDLE)"))->value = a->options.idle;
    du_property_control(a->ui, 8, DU_LABEL, 0, (struct du_rect){16, 114, 440, 20}, "");
    a->ui->dialog.focus = 4;
}
static void open_account(struct mail_app *a, int index, int kind)
{
    stop_idle_now(a);
    if (a->job.started) { status(a, _("Wait for the transfer to finish.")); return; }
    editing_account = index; mail_open_account_dialog(a, kind);
    a->ui->dialog.accept = account_accept;
}
static int contact_accept(struct du_ui *ui, int button, void *ctx)
{
    struct mail_app *a = ctx; if (button == 1) return 0;
    struct du_dialog *d = &ui->dialog;
    struct { struct wab_contact w; struct people_contact p; } *k = malloc(sizeof(*k)); if (!k) return 1;
    struct wab_contact *w = &k->w; struct people_contact *p = &k->p;
    wab_from_people(&a->editing, w);
    static const int fields[] = {-1, -2, WAB_FIRST, WAB_LAST, WAB_NICKNAME, WAB_EMAILS, WAB_COMPANY, WAB_TITLE, WAB_BUSINESS_PHONE, WAB_HOME_PHONE, WAB_MOBILE, WAB_NOTES};
    for (unsigned i = 0; i < 12; i++) {
        const char *v = d->items[5 + 2 * i].text;
        if (fields[i] == -1) snprintf(w->display, sizeof(w->display), "%s", v);
        else if (fields[i] == -2) snprintf(w->email, sizeof(w->email), "%s", v);
        else snprintf(w->field[fields[i]], WAB_VALUE, "%s", v);
    }
    int keep = 0;
    if (wab_to_people(w, p)) { du_set_text(&d->items[28], _("Type a name. The contact must fit the Address Book (1 KB of extra details).")); keep = 1; }
    else if (people_change(a->book_dir, a->editing_existing ? &a->editing : NULL, p)) {
        du_set_text(&d->items[28], errno == EAGAIN ? _("The contact was changed in another window. Close this dialog and open it again.") : _("The contact could not be saved.")); keep = 1; }
    free(k); return keep;
}
static void contact_dialog(struct mail_app *a, const struct people_contact *existing)
{
    buttons_init(); a->editing_existing = existing != NULL;
    if (existing) a->editing = *existing; else memset(&a->editing, 0, sizeof(a->editing));
    struct wab_contact *w = calloc(1, sizeof(*w)); if (!w) return;
    wab_from_people(&a->editing, w);
    du_form_dialog(a->ui, MD_CONTACT, existing ? _("Contact Properties") : _("New Contact"), _("Name, e-mail addresses, telephones and notes:"), 470, 440, ok_cancel, 2, 1);
    a->ui->dialog.accept = contact_accept; a->ui->dialog.accept_ctx = a;
    const char *labels[12] = {_("&Display name:"), _("&E-mail:"), _("&First name:"), _("&Last name:"), _("&Nickname:"), _("Other e-mail (;):"),
        _("&Company:"), _("Job &title:"), _("&Business phone:"), _("&Home phone:"), _("&Mobile:"), _("N&otes:")};
    const char *values[12] = {w->display, w->email, w->field[WAB_FIRST], w->field[WAB_LAST], w->field[WAB_NICKNAME], w->field[WAB_EMAILS],
        w->field[WAB_COMPANY], w->field[WAB_TITLE], w->field[WAB_BUSINESS_PHONE], w->field[WAB_HOME_PHONE], w->field[WAB_MOBILE], w->field[WAB_NOTES]};
    for (unsigned i = 0; i < 12; i++) row(a, 4 + 2 * i, 36 + (int)i * 27, labels[i], values[i], 420 + (int)i);
    du_property_control(a->ui, 28, DU_LABEL, 0, (struct du_rect){16, 362, 430, 20}, "");
    a->ui->dialog.focus = 5; free(w);
}
static int find_accept(struct du_ui *ui, int button, void *ctx)
{
    struct mail_app *a = ctx; if (button == 1) return 0;
    const char *q = ui->dialog.items[7].text;
    if (!q[0] || strlen(q) >= sizeof(a->job_query)) return 1;
    int where = ui->dialog.items[5].value;
    snprintf(a->job_query, sizeof(a->job_query), "%s", q);
    if (where <= 0) {                                          /* the local Address Book */
        free(a->results); a->results = calloc(PEOPLE_CONTACTS, sizeof(*a->results)); a->result_count = 0;
        unsigned *hits = calloc(PEOPLE_CONTACTS, sizeof(*hits));
        if (a->results && hits && a->book) { unsigned n = people_search(a->book, q, hits); for (unsigned i = 0; i < n; i++) wab_from_people(&a->book->contact[hits[i]], &a->results[a->result_count++]); }
        free(hits); a->showing_results = 1; return 0;
    }
    a->job_account = where - 1; a->pending_job = JOB_LDAP; return 0;
}
static struct du_item find_places[LDAP_DIRECTORIES + 1];
static void find_dialog(struct mail_app *a)
{
    buttons_init(); static const char *buttons[2]; buttons[0] = _("Find Now"); buttons[1] = _("Cancel");
    du_form_dialog(a->ui, MD_FIND, _("Find People"), _("Search the Address Book or a directory service by name or e-mail."), 460, 190, buttons, 2, 1);
    a->ui->dialog.accept = find_accept; a->ui->dialog.accept_ctx = a;
    find_places[0] = (struct du_item){.text = {_("Address Book")}};
    for (unsigned i = 0; i < a->directory_count; i++) find_places[i + 1] = (struct du_item){.text = {a->directories[i].name}};
    du_property_control(a->ui, 4, DU_LABEL, 0, (struct du_rect){16, 52, 100, 20}, _("&Look in:"));
    struct du_widget *w = du_property_control(a->ui, 5, DU_COMBO, 430, (struct du_rect){120, 48, 320, 24}, "");
    w->items = find_places; w->count = a->directory_count + 1; w->value = 0;
    du_property_control(a->ui, 6, DU_LABEL, 0, (struct du_rect){16, 88, 100, 20}, _("&Name:"));
    du_property_control(a->ui, 7, DU_EDIT, 431, (struct du_rect){120, 84, 320, 24}, "");
    a->ui->dialog.focus = 7;
}

/* ---- Address Book and Newsgroups (one list panel) ---- */
static char (*group_names)[128]; static unsigned group_count;
static void load_groups(struct mail_app *a)
{
    if (!a->groups) a->groups = calloc(WAB_GROUPS, sizeof(*a->groups));
    int n = a->groups ? wab_groups_load(a->book_dir, a->groups, WAB_GROUPS) : 0;
    a->group_total = n > 0 ? (unsigned)n : 0;
}
void mail_show_book(struct mail_app *a)
{
    struct du_widget *list = du_get(a->ui, MV_A_LIST); a->book_count = 0;
    static const char *const book_labels[9] = {N_("&New Contact..."), N_("&Properties..."), N_("&Delete"), N_("&Find People..."), N_("&Import..."), N_("E&xport..."), N_("&Send Mail"), N_("&Close"), N_("&Add to Address Book")};
    static const char *const group_labels[9] = {N_("&Subscribe"), N_("&Unsubscribe"), N_("&Reset List"), N_("&Go to"), "", "", "", N_("&Close"), ""};
    for (int i = 0; i < 9; i++) {
        struct du_widget *b = du_get(a->ui, i == 8 ? MV_A_ADD : MV_A_NEW + i);
        const char *label = groups_mode ? group_labels[i] : book_labels[i];
        du_set_text(b, label[0] ? _(label) : ""); b->hidden = !label[0] || (i == 8 && !a->showing_results);
    }
    if (groups_mode) {
        const struct mail_account *acc = &a->accounts[a->job_account];
        char title[200]; snprintf(title, sizeof(title), _("Newsgroups on %s (subscribed groups are marked)"), acc->name); du_set_text(du_get(a->ui, MV_A_TITLE), title);
        if (!group_names) group_names = calloc(PEOPLE_CONTACTS, 128);
        int n = group_names ? nntp_cached_groups(&a->store, acc->id, "", group_names, PEOPLE_CONTACTS) : 0;
        group_count = n > 0 ? (unsigned)n : 0;
        char (*subscribed)[128] = calloc(64, 128); int s = subscribed ? store_subscribed(&a->store, acc->id, subscribed, 64) : 0;
        list->column_count = 2; list->columns[0] = (struct du_column){_("Newsgroup"), 420, 0}; list->columns[1] = (struct du_column){_("Subscribed"), 120, 0};
        for (unsigned i = 0; i < group_count; i++) {
            int on = 0; for (int k = 0; k < s; k++) on |= !strcmp(subscribed[k], group_names[i]);
            a->book_items[i] = (struct du_item){.text = {group_names[i], on ? _("Yes") : ""}};
        }
        free(subscribed); a->book_count = group_count;
        if (!group_count) status(a, _("No newsgroup list yet. Click Reset List to download it."));
    } else {
        du_set_text(du_get(a->ui, MV_A_TITLE), a->showing_results ? _("Find People results") : _("Address Book"));
        list->column_count = 4; list->columns[0] = (struct du_column){_("Name"), 170, 0}; list->columns[1] = (struct du_column){_("E-mail Address"), 200, 0};
        list->columns[2] = (struct du_column){_("Business Phone"), 120, 0}; list->columns[3] = (struct du_column){_("Home Phone"), 120, 0};
        if (a->book && !a->showing_results && people_load(a->book_dir, a->book)) a->book->count = 0;
        static struct wab_contact scratch;
        if (a->showing_results) for (unsigned i = 0; i < a->result_count && i < PEOPLE_CONTACTS; i++) {
            const struct wab_contact *w = &a->results[i];
            a->book_items[a->book_count++] = (struct du_item){.text = {w->display, w->email, w->field[WAB_BUSINESS_PHONE], w->field[WAB_HOME_PHONE]}};
        } else for (unsigned i = 0; a->book && i < a->book->count; i++) {
            const struct people_contact *p = &a->book->contact[i]; wab_from_people(p, &scratch);
            snprintf(a->book_phone[a->book_count], sizeof(a->book_phone[0]), "%s", scratch.field[WAB_HOME_PHONE]);
            a->book_items[a->book_count] = (struct du_item){.text = {p->name, p->email, p->phone, a->book_phone[a->book_count]}};
            a->book_count++;
        }
        if (!a->showing_results) {                                   /* groups follow the contacts, as in the Windows Address Book */
            load_groups(a);
            for (unsigned i = 0; i < a->group_total && a->book_count < PEOPLE_CONTACTS; i++) {
                snprintf(a->book_phone[a->book_count], sizeof(a->book_phone[0]), P_("Group, %u member", "Group, %u members", a->groups[i].count), a->groups[i].count);
                a->book_items[a->book_count] = (struct du_item){.text = {a->groups[i].name, a->book_phone[a->book_count], "", ""}};
                a->book_count++;
            }
        }
    }
    list->items = a->book_items; list->count = a->book_count; list->active = 0; list->scroll = 0; a->book_selected = a->book_count ? 0 : -1;
    set_mode(a, MAIL_BOOK);
}
static int group_accept(struct du_ui *ui, int button, void *ctx)
{
    struct mail_app *a = ctx; if (button == 1) return 0;
    struct du_dialog *d = &ui->dialog;
    load_groups(a); if (!a->groups) return 1;
    unsigned at = a->editing_group >= 0 ? (unsigned)a->editing_group : a->group_total;
    if (at >= WAB_GROUPS) { du_set_text(&d->items[8], _("No more groups can be added.")); return 1; }
    struct wab_group *g = calloc(1, sizeof(*g)); if (!g) return 1;
    const char *name = d->items[5].text; char bad[128];
    int e = !name[0] || strlen(name) >= sizeof(g->name) || strpbrk(name, ",;\t") ? -EINVAL : 0;
    for (unsigned i = 0; !e && i < a->group_total; i++) if (i != at && !strcasecmp(a->groups[i].name, name)) e = -EEXIST;
    if (e) du_set_text(&d->items[8], e == -EEXIST ? _("Another group already has this name.") : _("Type a group name without commas or semicolons."));
    if (!e) { strcpy(g->name, name); g->id = at < a->group_total ? a->groups[at].id : 0; e = wab_group_set_members(g, a->book, d->items[7].text, bad, sizeof(bad)); }   /* an edit keeps the group's id */
    if (e == -ENOENT) { char text[300]; snprintf(text, sizeof(text), _("\"%s\" is not in the Address Book."), bad); du_set_text(&d->items[8], text); }
    else if (e == -E2BIG) du_set_text(&d->items[8], _("A group can have at most 64 members."));
    if (!e) {
        int existed = at < a->group_total;                           /* g keeps the previous group to restore on failure */
        struct wab_group *slot = &a->groups[at]; { struct wab_group *t = malloc(sizeof(*t)); if (!t) { free(g); return 1; } *t = *slot; *slot = *g; *g = *t; free(t); }
        if (wab_groups_save(a->book_dir, a->groups, existed ? a->group_total : a->group_total + 1)) {
            if (existed) *slot = *g;
            du_set_text(&d->items[8], _("The group could not be saved.")); e = -EIO;
        } else if (!existed) a->group_total++;
    }
    free(g);
    if (!e) mail_show_book(a);
    return e ? 1 : 0;
}
static void group_dialog(struct mail_app *a, int index)
{
    buttons_init(); load_groups(a); a->editing_group = index;
    if (a->book) (void)people_load(a->book_dir, a->book);
    du_form_dialog(a->ui, MD_GROUP, index >= 0 ? _("Group Properties") : _("New Group"),
                   _("Name the group and list its members, separated by commas."), 470, 220, ok_cancel, 2, 1);
    a->ui->dialog.accept = group_accept; a->ui->dialog.accept_ctx = a;
    du_property_control(a->ui, 4, DU_LABEL, 0, (struct du_rect){16, 67, 110, 20}, _("&Group name:"));
    du_property_control(a->ui, 5, DU_EDIT, 440, (struct du_rect){130, 64, 310, 24}, index >= 0 ? a->groups[index].name : "");
    char *members = calloc(1, DU_TEXT_MAX); if (members && index >= 0) (void)wab_group_list(&a->groups[index], members, DU_TEXT_MAX);
    du_property_control(a->ui, 6, DU_LABEL, 0, (struct du_rect){16, 99, 110, 20}, _("&Members:"));
    du_property_control(a->ui, 7, DU_EDIT, 441, (struct du_rect){130, 96, 310, 24}, members ? members : ""); free(members);
    du_property_control(a->ui, 8, DU_LABEL, 0, (struct du_rect){16, 130, 430, 20}, "");
    a->ui->dialog.focus = 5;
}
static void import_export_dialog(struct mail_app *a, int export)
{
    static const struct du_file_filter filters[] = {{N_("Address Book files (*.wab;*.vcf;*.ldif;*.csv)"), "*.wab;*.vcf;*.ldif;*.ldi;*.csv"}, {N_("All Files (*.*)"), "*.*"}};
    static struct du_file_filter shown[2]; for (int i = 0; i < 2; i++) shown[i] = (struct du_file_filter){_(filters[i].label), filters[i].pattern};
    static const struct du_file_filter export_filters[] = {{"Text File (Comma Separated Values) (*.csv)", "*.csv"}, {"Business Card (vCard) (*.vcf)", "*.vcf"}, {"LDIF (*.ldif)", "*.ldif"}};   /* l10n-ignore: format names */
    struct du_file_options o = {.flags = export ? DU_FILE_SAVE | DU_FILE_OVERWRITE_PROMPT : DU_FILE_FILE_MUST_EXIST, .title = export ? _("Export Address Book") : _("Import Address Book"),
        .folder = a->documents, .name = export ? "address-book.csv" : "", .filters = export ? export_filters : shown, .filter_count = export ? 3 : 2, .lister = du_posix_lister};   /* l10n-ignore */
    if (du_file_open(a->ui, export ? MD_EXPORT : MD_IMPORT, &o)) info(a, _("The folder could not be listed."), DU_DLG_ICON_WARNING);
}
static __attribute__((noinline)) void book_command(struct mail_app *a, int id)
{
    int sel = a->book_selected;
    if (groups_mode) {
        const struct mail_account *acc = &a->accounts[a->job_account];
        if ((id == MV_A_NEW || id == MV_A_PROPERTIES) && sel >= 0 && (unsigned)sel < group_count) {
            (void)store_subscribe(&a->store, acc->id, group_names[sel], id == MV_A_NEW); rebuild_tree(a); mail_show_book(a);
            du_get(a->ui, MV_A_LIST)->active = (unsigned)sel; a->book_selected = sel;
        } else if (id == MV_A_DELETE) mail_start_job(a, JOB_GROUPS);
        else if (id == MV_A_FIND && sel >= 0 && (unsigned)sel < group_count) {
            (void)store_subscribe(&a->store, acc->id, group_names[sel], 1); rebuild_tree(a);
            for (unsigned i = 0; i < a->node_count; i++) if (a->nodes[i].kind == NODE_GROUP && !strcmp(strrchr(a->nodes[i].folder, '/') + 1, group_names[sel])) { set_mode(a, MAIL_BROWSE); mail_select_node(a, (int)i); return; }
        } else if (id == MV_A_CLOSE) { set_mode(a, MAIL_BROWSE); load_list(a); }
        return;
    }
    int contacts = a->book && !a->showing_results ? (int)a->book->count : 0, group = !a->showing_results && sel >= contacts && sel - contacts < (int)a->group_total ? sel - contacts : -1;
    if (group >= 0 && (id == MV_A_PROPERTIES || id == MV_A_DELETE || id == MV_A_MAIL)) {
        if (id == MV_A_PROPERTIES) group_dialog(a, group);
        else if (id == MV_A_MAIL) { mail_compose(a, 0); du_set_text(du_get(a->ui, MV_C_TO), a->groups[group].name); }
        else {
            memmove(&a->groups[group], &a->groups[group + 1], (a->group_total - (unsigned)group - 1) * sizeof(*a->groups));
            if (wab_groups_save(a->book_dir, a->groups, a->group_total - 1)) info(a, _("The group could not be deleted."), DU_DLG_ICON_WARNING);
            mail_show_book(a);
        }
        return;
    }
    switch (id) {
    case MV_A_GROUP: group_dialog(a, -1); break;
    case MV_A_NEW: contact_dialog(a, NULL); break;
    case MV_A_PROPERTIES: if (!a->showing_results && a->book && sel >= 0 && (unsigned)sel < a->book->count) contact_dialog(a, &a->book->contact[sel]); break;
    case MV_A_DELETE: if (!a->showing_results && a->book && sel >= 0 && (unsigned)sel < a->book->count) { if (people_change(a->book_dir, &a->book->contact[sel], NULL)) info(a, _("The contact could not be deleted."), DU_DLG_ICON_WARNING); mail_show_book(a); } break;
    case MV_A_FIND: find_dialog(a); break;
    case MV_A_IMPORT: import_export_dialog(a, 0); break;
    case MV_A_EXPORT: import_export_dialog(a, 1); break;
    case MV_A_MAIL: {
        const char *address = a->showing_results ? (sel >= 0 && (unsigned)sel < a->result_count ? a->results[sel].email : NULL) : (a->book && sel >= 0 && (unsigned)sel < a->book->count ? a->book->contact[sel].email : NULL);
        const char *name = a->showing_results ? (address ? a->results[sel].display : "") : (address ? a->book->contact[sel].name : "");
        if (!address || !address[0]) { info(a, _("Select a contact with an e-mail address."), DU_DLG_ICON_INFO); break; }
        mail_compose(a, 0); char to[300]; snprintf(to, sizeof(to), "%s <%s>", name, address); du_set_text(du_get(a->ui, MV_C_TO), to); break;
    }
    case MV_A_ADD: if (a->showing_results && sel >= 0 && (unsigned)sel < a->result_count) {
        struct people_contact p; unsigned added = 0, skipped = 0;
        if (wab_to_people(&a->results[sel], &p) || people_add_many(a->book_dir, &p, 1, &added, &skipped)) info(a, _("The contact could not be added."), DU_DLG_ICON_WARNING);
        else status(a, added ? _("Added to the Address Book.") : _("The Address Book already has this contact."));
        break; }
    case MV_A_CLOSE:
        if (a->showing_results) { a->showing_results = 0; mail_show_book(a); }
        else { set_mode(a, MAIL_BROWSE); load_list(a); }
        break;
    default: break;
    }
}
static __attribute__((noinline)) void add_sender(struct mail_app *a)
{
    if (!a->message) return;
    char from[300]; if (mime_header(a->message, a->message_length, "From", from, sizeof(from))) return;
    char addresses[1][160];
    if (mime_addresses(from, addresses, 1) != 1) return;
    struct { struct wab_contact w; struct people_contact p; } *k = calloc(1, sizeof(*k)); if (!k) return;
    mime_display_name(from, k->w.display, sizeof(k->w.display)); snprintf(k->w.email, sizeof(k->w.email), "%s", addresses[0]);
    unsigned added = 0, skipped = 0;
    if (wab_to_people(&k->w, &k->p) || people_add_many(a->book_dir, &k->p, 1, &added, &skipped)) info(a, _("The sender could not be added to the Address Book."), DU_DLG_ICON_WARNING);
    else status(a, added ? _("Sender added to the Address Book.") : _("The Address Book already has this sender."));
    free(k);
}
static __attribute__((noinline)) void save_attachments(struct mail_app *a, const char *folder)
{
    unsigned saved = 0; int e = 0, too_long = 0;
    for (int i = 0; i < a->part_count && !e; i++) {
        if (!a->parts[i].attachment) continue;
        /* fx-f9update round 3 (review r2 Low 2): the received name with the characters Windows forbids replaced
         * by '_' and trailing dots and spaces removed ("Meeting 10:30.pdf" -> "Meeting 10_30.pdf"; empty:
         * attachment.bin), numbered "name (2).ext" when the folder already has it, so one name never stops
         * the other attachments (attachment_open.h). The file is still created exclusively ("wx").
         * Round 5 (review r4 finding 3): a name that makes the path too long (this buffer or the kernel's
         * path limit) loses characters at the end of its base name, keeping its extension, and is tried
         * again; when even one character and the extension do not fit, that attachment is skipped, the others
         * are saved and the error is reported at the end. */
        char clean[sizeof(a->parts[i].name)], name[sizeof(clean) + 16], path[700];
        mail_attachment_clean_name(a->parts[i].name, clean, sizeof(clean));
        char *data; size_t n; if ((e = mime_decode(a->message, &a->parts[i], &data, &n))) break;
        FILE *f = NULL;
        for (unsigned k = 1; !f && k < 1000; k++) {
            if ((e = mail_attachment_numbered(clean, k, name, sizeof(name)))) break;
            int w = snprintf(path, sizeof(path), "%s/%s", folder, name);
            if (w < 0 || (size_t)w >= sizeof(path)) e = -ENAMETOOLONG;
            else { f = fopen(path, "wx"); e = f ? 0 : -errno; }
            if (e == -ENAMETOOLONG) {
                size_t len = strlen(clean);
                if (len > 1 && !mail_attachment_shorten(clean, len - 1)) { k--; continue; }   /* the same number again */
                break;
            }
            if (e && e != -EEXIST) break;
        }
        if (e == -ENAMETOOLONG) { too_long = 1; e = 0; }
        if (f) { if (fwrite(data, 1, n, f) != n) e = -EIO; if (fclose(f) && !e) e = -errno; if (e) remove(path); else saved++; }
        free(data);
    }
    if (!e && too_long) e = -ENAMETOOLONG;
    char text[300];
    if (e) info(a, error_text(a, e, text, sizeof(text)), DU_DLG_ICON_ERROR);
    else { snprintf(text, sizeof(text), P_("%u attachment saved.", "%u attachments saved.", saved), saved); status(a, text); }
}
static void command_open(struct mail_app *a, int index);
/* fx-mail: Outlook Express opens an attachment as a temporary file handed to the shell (attachment_open.h). */
int mail_open_attachment(struct mail_app *a, int index)
{
    if (!a->message || index < 0 || index >= a->part_count || !a->parts[index].attachment) return -EINVAL;
    /* fx-f9update round 4 (review r3 Low 1 and 2): the temporary copy gets the same cleaned name as File > Save
     * Attachments (attachment_open.h: forbidden characters become '_', reserved device names get '_' in front),
     * as Outlook Express saves the part before it opens it, so a name Save accepts is also opened. The program
     * and script rule is applied to the name that is written and opened, not to the received text. The launch
     * admission (client.c) takes no name that starts with a dot, so that one is refused here, before anything is written. */
    char name[sizeof(a->parts[index].name)];
    mail_attachment_clean_name(a->parts[index].name, name, sizeof(name));
    if (name[0] == '.') return -EINVAL;
    if (mail_attachment_blocked(name)) return -EPERM;
    if (!a->temp || !a->temp[0] || !a->open_file) return -ENOSYS;
    /* Round 5 (review r4 finding 3): a name too long for the temporary path is shortened as Save does
     * (extension kept, so the rule above still holds for it). */
    size_t dir_bytes = strlen(a->temp) + sizeof(MAIL_OPEN_STEM) - 1 + 6;
    if (dir_bytes + 1 >= MAIL_OPEN_PATH_MAX || mail_attachment_shorten(name, MAIL_OPEN_PATH_MAX - dir_bytes - 1)) return -ENAMETOOLONG;
    if (mail_attachment_blocked(name)) return -EPERM;
    char dir[160], path[MAIL_OPEN_PATH_MAX + 2];
    int k = snprintf(dir, sizeof(dir), "%s%sXXXXXX", a->temp, MAIL_OPEN_STEM);
    if (k < 0 || (size_t)k >= sizeof(dir) || !mkdtemp(dir)) return k < 0 || (size_t)k >= sizeof(dir) ? -ENAMETOOLONG : -errno;
    k = snprintf(path, sizeof(path), "%s/%s", dir, name);
    if (k < 0 || (size_t)k >= sizeof(path) || !mail_attachment_open_path(a->temp, path)) { rmdir(dir); return -ENAMETOOLONG; }
    char *data; size_t n; int e = mime_decode(a->message, &a->parts[index], &data, &n);
    if (e) { rmdir(dir); return e; }
    int fd = open(path, O_WRONLY | O_CREAT | O_EXCL, 0600);
    if (fd < 0) e = -errno;
    else {
        for (size_t done = 0; done < n && !e;) { ssize_t w = write(fd, data + done, n - done); if (w > 0) done += (size_t)w; else if (w < 0 && errno == EINTR) continue; else e = w < 0 ? -errno : -EIO; }
        if (close(fd) && !e) e = -errno;
    }
    free(data);
    if (!e) e = a->open_file(a->host, path);
    if (e) { unlink(path); rmdir(dir); return e; }
    snprintf(a->opened, sizeof(a->opened), "%s", path);
    return 0;
}
static void open_attachment_menu(struct mail_app *a)
{
    unsigned n = 0; int last = -1;
    for (int i = 0; i < a->part_count && n < MIME_PARTS; i++) if (a->parts[i].attachment) {
        a->open_items[n++] = (struct du_menu_item){a->parts[i].name[0] ? a->parts[i].name : _("(unnamed)"), MC_OPEN_PART + i, 0, 0, 0};
        last = i;
    }
    if (n == 1) { command_open(a, last); return; }
    struct du_rect box = du_get(a->ui, MV_ATTACHED)->box;
    if (n) du_popup(a->ui, a->open_items, n, box.x, box.y + box.h, MV_ATTACHED);
}
static void command_open(struct mail_app *a, int index)
{
    int e = mail_open_attachment(a, index); char text[300];
    if (e == -EPERM) info(a, _("This type of file can contain a program and is not opened from mail. Use Save Attachments to keep it."), DU_DLG_ICON_WARNING);
    else if (e) info(a, error_text(a, e, text, sizeof(text)), DU_DLG_ICON_WARNING);
    else status(a, _("Opening the attachment..."));
}
static __attribute__((noinline)) void delete_selected(struct mail_app *a)
{
    const char *folder = current_folder(a); if (!folder || a->selected < 0 || (unsigned)a->selected >= a->list_count) return;
    if (!strncmp(folder, "News/", 5)) return;                       /* articles stay on the server */
    int e = !strcmp(folder, "Deleted Items") ? store_delete(&a->store, folder, a->list[a->selected].file) : store_move(&a->store, folder, a->list[a->selected].file, "Deleted Items");
    if (e) { char text[300]; info(a, error_text(a, e, text, sizeof(text)), DU_DLG_ICON_WARNING); }
    rebuild_tree(a); load_list(a);
}

/* ---- menus ---- */
static void translate(struct du_menu_item *items, unsigned n, const char *context)
{ for (unsigned i = 0; i < n; i++) if (items[i].label && items[i].label[0]) items[i].label = C_(context, items[i].label); }
static const struct du_menu_item file_template[12] = {
    {NC_("menu:mail-file", "&New Message"), MC_NEW_MAIL, 'N', DU_CTRL, 0}, {NC_("menu:mail-file", "New &Post"), MC_NEW_POST, 0, 0, 0},
    {NC_("menu:mail-file", "New &Folder..."), MC_NEW_FOLDER, 0, 0, 0}, {NC_("menu:mail-file", "Rena&me Folder..."), MC_RENAME_FOLDER, 0, 0, 0},
    {NC_("menu:mail-file", "&Delete Folder"), MC_DELETE_FOLDER, 0, 0, 0},
    {NC_("menu:mail-file", "&Open Attachment..."), MC_OPEN_ATTACH, 0, 0, 0},
    {NC_("menu:mail-file", "Save &Attachments..."), MC_SAVE_ATTACH, 0, 0, 0}, {NC_("menu:mail-file", "P&rint..."), MC_PRINT, 'P', DU_CTRL, 0},
    {"", 0, 0, 0, DU_ITEM_SEPARATOR},
    {NC_("menu:mail-file", "&Import Address Book..."), MC_IMPORT, 0, 0, 0}, {NC_("menu:mail-file", "&Export Address Book..."), MC_EXPORT, 0, 0, 0},
    {NC_("menu:mail-file", "E&xit"), MC_EXIT, DU_KEY_F4, DU_ALT, 0}};
static const struct du_menu_item edit_template[8] = {
    {NC_("menu:mail-edit", "&Copy"), MC_COPY, 'C', DU_CTRL, 0}, {NC_("menu:mail-edit", "Select &All"), MC_SELECT_ALL, 'A', DU_CTRL, 0},
    {"", 0, 0, 0, DU_ITEM_SEPARATOR},
    {NC_("menu:mail-edit", "&Delete"), MC_DELETE, 0, 0, 0}, {NC_("menu:mail-edit", "Mark as &Read"), MC_MARK_READ, 'Q', DU_CTRL, 0},
    {NC_("menu:mail-edit", "Mark as &Unread"), MC_MARK_UNREAD, 0, 0, 0}, {"", 0, 0, 0, DU_ITEM_SEPARATOR},
    {NC_("menu:mail-edit", "Empty 'Deleted Items' Folder"), MC_EMPTY_DELETED, 0, 0, 0}};
static const struct du_menu_item view_template[3] = {
    {NC_("menu:mail-view", "&Refresh"), MC_REFRESH, DU_KEY_F5, 0, 0}, {"", 0, 0, 0, DU_ITEM_SEPARATOR}, {NC_("menu:mail-view", "&Stop"), MC_CANCEL_JOB, 0, 0, 0}};
static const struct du_menu_item tools_template[9] = {
    {NC_("menu:mail-tools", "Send and Re&ceive"), MC_SEND_RECEIVE, 'M', DU_CTRL, 0}, {NC_("menu:mail-tools", "Address &Book..."), MC_ADDRESS_BOOK, 'B', DU_CTRL, 0},
    {NC_("menu:mail-tools", "&Newsgroups..."), MC_NEWSGROUPS, 'W', DU_CTRL, 0}, {NC_("menu:mail-tools", "Add &Mail Account..."), MC_ACCOUNTS, 0, 0, 0},
    {NC_("menu:mail-tools", "Add N&ews Account..."), MC_ADD_NEWS, 0, 0, 0}, {NC_("menu:mail-tools", "Add &Directory Service..."), MC_DIRECTORIES, 0, 0, 0},
    {NC_("menu:mail-tools", "Account &Properties..."), MC_ACCOUNT_PROPERTIES, 0, 0, 0}, {"", 0, 0, 0, DU_ITEM_SEPARATOR},
    {NC_("menu:mail-tools", "&Options..."), MC_OPTIONS, 0, 0, 0}};
static const struct du_menu_item message_template[10] = {
    {NC_("menu:mail-message", "&New Message"), MC_NEW_MAIL, 0, 0, 0}, {NC_("menu:mail-message", "&Reply to Sender"), MC_REPLY, 'R', DU_CTRL, 0},
    {NC_("menu:mail-message", "Reply to &All"), MC_REPLY_ALL, 'R', DU_CTRL | DU_SHIFT, 0}, {NC_("menu:mail-message", "Reply to &Group"), MC_REPLY_GROUP, 'G', DU_CTRL, 0},
    {NC_("menu:mail-message", "&Forward"), MC_FORWARD, 'F', DU_CTRL, 0}, {"", 0, 0, 0, DU_ITEM_SEPARATOR},
    {NC_("menu:mail-message", "Add &Sender to Address Book"), MC_ADD_SENDER, 0, 0, 0}, {"", 0, 0, 0, DU_ITEM_SEPARATOR},
    {NC_("menu:mail-message", "Rich Text (&HTML)"), MC_FORMAT_HTML, 0, 0, DU_ITEM_RADIO}, {NC_("menu:mail-message", "Plain &Text"), MC_FORMAT_PLAIN, 0, 0, DU_ITEM_RADIO | DU_ITEM_CHECKED}};
static const struct du_menu_item help_template[1] = {{NC_("menu:mail-help", "&About Mail and News"), MC_ABOUT, 0, 0, 0}};
static void sync_menus(struct mail_app *a)
{
    const char *folder = current_folder(a); int message = a->message != NULL, news = folder && !strncmp(folder, "News/", 5);
    int user_folder = folder && a->nodes[a->current].kind == NODE_FOLDER && a->current > MAIL_STANDARD && strncmp(folder, "IMAP/", 5);   /* l10n-ignore: store prefix */
    a->file_items[1].flags = first_account(a, MAIL_ACCOUNT_NEWS) >= 0 ? 0 : DU_ITEM_DISABLED;
    /* round 4: IMAP mailboxes (not INBOX) are renamed and deleted on the server */
    int imap_box = folder && !strncmp(folder, "IMAP/", 5) && !strstr(folder, "/INBOX");
    a->file_items[3].flags = imap_box ? 0 : DU_ITEM_DISABLED;
    a->file_items[4].flags = user_folder || imap_box ? 0 : DU_ITEM_DISABLED;
    int attached = 0; for (int i = 0; i < a->part_count; i++) attached |= a->parts[i].attachment;
    a->file_items[5].flags = a->file_items[6].flags = attached ? 0 : DU_ITEM_DISABLED;
    /* round 3: Print (the browser's) for an HTML message; round 4 (D13): libprint for a plain-text one */
    a->file_items[7].flags = (a->html_shown && a->html && mail_html_running(a->html)) || (message && a->print_text) ? 0 : DU_ITEM_DISABLED;
    a->edit_items[3].flags = message && !news ? 0 : DU_ITEM_DISABLED;
    a->edit_items[4].flags = a->edit_items[5].flags = message ? 0 : DU_ITEM_DISABLED;
    a->view_items[2].flags = a->job.started ? 0 : DU_ITEM_DISABLED;
    for (int i = 1; i <= 4; i++) a->message_items[i].flags = message ? 0 : DU_ITEM_DISABLED;
    a->message_items[3].flags = message && news ? 0 : DU_ITEM_DISABLED;
    a->message_items[6].flags = message ? 0 : DU_ITEM_DISABLED;
    a->message_items[8].flags = DU_ITEM_RADIO | (a->compose_html ? DU_ITEM_CHECKED : 0);
    a->message_items[9].flags = DU_ITEM_RADIO | (a->compose_html ? 0 : DU_ITEM_CHECKED);
    a->tools_items[2].flags = first_account(a, MAIL_ACCOUNT_NEWS) >= 0 ? 0 : DU_ITEM_DISABLED;
    a->tools_items[6].flags = a->account_count ? 0 : DU_ITEM_DISABLED;
    du_get(a->ui, MV_B_REPLY)->disabled = du_get(a->ui, MV_B_REPLY_ALL)->disabled = du_get(a->ui, MV_B_FORWARD)->disabled = !message;
    du_get(a->ui, MV_B_DELETE)->disabled = !message || news;
}
/* fx-mail round 4 (D13): the printout of a plain-text message. Outlook Express prints a message
 * with its header block (From, Sent, To, Cc, Subject; Newsgroups for an article) above the text. */
int mail_print_document(const struct mail_app *a, char **out, size_t *bytes, char *title, size_t title_capacity)
{
    *out = NULL; *bytes = 0; if (title_capacity) title[0] = 0;
    if (!a->message) return -ENOENT;
    static const char *const names[] = {"From", "Date", "To", "Cc", "Newsgroups", "Subject"};   /* l10n-ignore: header names */
    const char *labels[] = {_("From:"), _("Sent:"), _("To:"), _("Cc:"), _("Newsgroups:"), _("Subject:")};
    size_t cap = a->preview.len + 6 * 1100 + 8, o = 0;
    char *text = malloc(cap); if (!text) return -ENOMEM;
    for (unsigned i = 0; i < 6; i++) {
        char value[1000];
        if (mime_header(a->message, a->message_length, names[i], value, sizeof(value)) < 0 || !value[0]) continue;
        if (i == 1) { time_t when = store_parse_date(value); if (when) format_received(when, value, sizeof(value)); }
        if (i == 5) snprintf(title, title_capacity, "%s", value);
        int k = snprintf(text + o, cap - o, "%-12s%s\n", labels[i], value);
        if (k > 0 && (size_t)k < cap - o) o += (size_t)k;
    }
    text[o++] = '\n';
    if (a->preview.len) { memcpy(text + o, a->preview.text, a->preview.len); o += a->preview.len; }
    text[o] = 0;
    if (title_capacity && !title[0]) snprintf(title, title_capacity, "%s", _("(no subject)"));
    *out = text; *bytes = o; return 0;
}
/* round 3: Edit > Copy and Select All act on the focused text, else on the HTML view
 * (ACTION 8 and 9: NetSurf copies its selection, which arrives as the view's clipboard request). */
static void edit_command(struct mail_app *a, int copy)
{
    struct du_ui *u = a->ui; struct du_widget *f = u->focus >= 0 && (unsigned)u->focus < u->count ? &u->widgets[u->focus] : NULL;
    if (f && f->kind == DU_TEXTAREA && f->data && !f->hidden) {
        struct du_textarea *ta = f->data;
        if (!copy) du_ta_select_all(ta);
        else { size_t from, to; du_ta_selection(ta, &from, &to); if (from != to) (void)du_clipboard_set_n(ta->text + from, to - from); }
        du_invalidate(u, f->box); return;
    }
    if (a->mode == MAIL_BROWSE && a->html && a->html_shown && mail_html_running(a->html)) {
        (void)mail_html_action(a->html, copy ? CIUKI_HELP_ACTION_COPY : CIUKI_HELP_ACTION_SELECT_ALL); mail_service(a);
    }
}
static __attribute__((noinline)) void command(struct mail_app *a, int id)
{
    const char *folder = current_folder(a);
    if (id >= MC_OPEN_PART && id < MC_OPEN_PART + MIME_PARTS) { command_open(a, id - MC_OPEN_PART); return; }
    switch (id) {
    case MC_NEW_MAIL: case MV_B_NEW: mail_compose(a, 0); break;
    case MC_NEW_POST: mail_compose(a, 5); break;
    case MC_REPLY: case MV_B_REPLY: if (a->message) mail_compose(a, 1); break;
    case MC_REPLY_ALL: case MV_B_REPLY_ALL: if (a->message) mail_compose(a, 2); break;
    case MC_FORWARD: case MV_B_FORWARD: if (a->message) mail_compose(a, 3); break;
    case MC_REPLY_GROUP: if (a->message) mail_compose(a, 4); break;
    case MC_DELETE: case MV_B_DELETE: delete_selected(a); break;
    case MC_MARK_READ: case MC_MARK_UNREAD:
        if (folder && a->selected >= 0 && (unsigned)a->selected < a->list_count) {
            struct mail_summary *m = &a->list[a->selected]; m->flags = id == MC_MARK_READ ? m->flags | MAIL_FLAG_READ : m->flags & ~(unsigned)MAIL_FLAG_READ;
            (void)store_set_flags(&a->store, folder, m->file, m->flags); int keep = a->selected; rebuild_tree(a); load_list(a); show_message(a, keep);
            if (id == MC_MARK_UNREAD) { m = &a->list[keep]; m->flags &= ~(unsigned)MAIL_FLAG_READ; (void)store_set_flags(&a->store, folder, m->file, m->flags); rebuild_tree(a); load_list(a); }
        }
        break;
    case MC_EMPTY_DELETED: (void)store_empty_deleted(&a->store); rebuild_tree(a); load_list(a); break;
    case MC_NEW_FOLDER:
        if ((a->job_account = imap_target(a, NULL, 0)) >= 0) du_input_box(a->ui, MD_IMAP_FOLDER, _("Create Folder"), _("Folder name on the IMAP server:"), "");
        else du_input_box(a->ui, MD_FOLDER, _("Create Folder"), _("Folder name:"), "");
        break;
    case MC_RENAME_FOLDER: {
        char name[128]; int k = imap_target(a, name, sizeof(name));
        if (k >= 0 && name[0]) { a->job_account = k; snprintf(a->job_imap_name, sizeof(a->job_imap_name), "%s", name); du_input_box(a->ui, MD_IMAP_RENAME, _("Rename Folder"), _("New name:"), name); }
        break; }
    case MC_DELETE_FOLDER: if (folder && !strncmp(folder, "IMAP/", 5)) {
            char name[128]; int k = imap_target(a, name, sizeof(name));
            if (k >= 0 && name[0]) { a->job_account = k; a->job_imap_op = IMAP_DELETE; snprintf(a->job_imap_name, sizeof(a->job_imap_name), "%s", name); mail_start_job(a, JOB_IMAP_FOLDER); }
        } else if (folder) { int e = store_delete_folder(&a->store, folder); if (e) info(a, _("Only an empty folder you created can be deleted."), DU_DLG_ICON_WARNING); else { a->current = 1; rebuild_tree(a); load_list(a); } } break;
    case MC_OPEN_ATTACH: open_attachment_menu(a); break;
    case MC_SAVE_ATTACH: {
        struct du_folder_options o = {.title = _("Save Attachments"), .prompt = _("Choose the folder for the attachments. Existing files are kept."), .initial = a->documents, .lister = du_posix_lister};
        if (du_folder_dialog(a->ui, MD_SAVE_ATTACH, &o)) info(a, _("The folder could not be listed."), DU_DLG_ICON_WARNING);
        break; }
    case MC_IMPORT: import_export_dialog(a, 0); break;
    case MC_EXPORT: import_export_dialog(a, 1); break;
    case MC_EXIT: if (a->quit) a->quit(a->host); break;
    case MC_SEND_RECEIVE: case MV_B_SEND_RECEIVE: mail_start_job(a, JOB_SEND_RECEIVE); break;
    case MC_ADDRESS_BOOK: case MV_B_ADDRESSES: groups_mode = 0; a->showing_results = 0; mail_show_book(a); break;
    case MC_NEWSGROUPS: {
        int k = a->nodes[a->current].kind == NODE_NEWS || a->nodes[a->current].kind == NODE_GROUP ? a->nodes[a->current].account : first_account(a, MAIL_ACCOUNT_NEWS);
        if (k < 0) { info(a, _("Add a news account first (Tools > Add News Account)."), DU_DLG_ICON_INFO); break; }
        a->job_account = k; groups_mode = 1; mail_show_book(a);
        if (!group_count && !job_busy(a)) mail_start_job(a, JOB_GROUPS);
        break; }
    case MC_ACCOUNTS: open_account(a, -1, MAIL_ACCOUNT_MAIL); break;
    case MC_ADD_NEWS: open_account(a, -1, MAIL_ACCOUNT_NEWS); break;
    case MC_FIND_PEOPLE: groups_mode = 0; a->showing_results = 0; mail_show_book(a); find_dialog(a); break;
    case MC_DIRECTORIES: open_account(a, -1, 3); break;
    case MC_ACCOUNT_PROPERTIES: {
        int k = a->nodes[a->current].account >= 0 ? a->nodes[a->current].account : first_account(a, MAIL_ACCOUNT_MAIL);
        if (k < 0) k = 0;
        if ((unsigned)k < a->account_count) open_account(a, k, a->accounts[k].kind);
        break; }
    case MC_ADD_SENDER: add_sender(a); break;
    case MC_OPTIONS: mail_options_dialog(a); break;
    case MC_COPY: case MC_SELECT_ALL: edit_command(a, id == MC_COPY); break;
    case MC_PRINT:                                               /* round 3: the browser's print dialog, in the view */
        if (a->html && a->html_shown && mail_html_running(a->html)) { (void)mail_html_action(a->html, CIUKI_HELP_ACTION_PRINT); mail_service(a); }
        else if (a->message && a->print_text) {                  /* round 4 (D13): a plain-text message through libprint */
            char *text = NULL, title[200]; size_t n = 0;
            if (!mail_print_document(a, &text, &n, title, sizeof(title))) a->print_text(a->host, title, text, n);
            else info(a, _("The message could not be prepared for printing."), DU_DLG_ICON_ERROR);
            free(text);
        }
        break;
    case MC_FORMAT_HTML: case MC_FORMAT_PLAIN: a->compose_html = id == MC_FORMAT_HTML; sync_menus(a); break;
    case MC_REFRESH: rebuild_tree(a); load_list(a); break;
    case MC_CANCEL_JOB: a->cancel = 1; break;
    case MV_HTML_BAR:                                            /* round 2: the bar's "Click to download." */
        if (a->html && a->html_shown && !mail_html_action(a->html, CIUKI_HELP_ACTION_SHOW_BLOCKED)) { a->html_bar = 0; layout(a); html_widgets(a); }
        break;
    case MC_ABOUT: if (du_about(a->ui, _("Mail and News"), _("POP3, IMAP, SMTP with SSL, NNTP newsgroups,\nAddress Book and LDAP directories. Code: MIT."))) info(a, _("CiukiOS Mail and News - Classic computing, one woof at a time.\nPOP3, IMAP and SMTP mail with SSL, NNTP newsgroups, the Windows Address Book\nand LDAP directory services. Code: MIT."), DU_DLG_ICON_INFO); break;
    case MV_C_SEND: mail_send_compose(a, 0); break;
    case MV_C_DRAFT: mail_send_compose(a, 1); break;
    case MV_C_CANCEL: set_mode(a, MAIL_BROWSE); load_list(a); break;
    case MV_C_CHECK: if (a->book) (void)people_load(a->book_dir, a->book);
        for (int i = 0; i < 3 && !a->compose_news; i++) if (resolve_field(a, recipient_fields[i]) == -ENOENT) status(a, _("Some names are not in the Address Book."));
        du_invalidate(a->ui, (struct du_rect){0, 0, canvas_w(a), 200}); break;
    case MV_C_ATTACH: {
        if (a->attachment_count >= MAIL_ATTACHMENTS) { info(a, _("A message can carry at most 16 attachments."), DU_DLG_ICON_INFO); break; }
        struct du_file_options o = {.flags = DU_FILE_FILE_MUST_EXIST, .title = _("Insert Attachment"), .folder = a->documents, .name = "", .lister = du_posix_lister};
        if (du_file_open(a->ui, MD_ATTACH, &o)) info(a, _("The folder could not be listed."), DU_DLG_ICON_WARNING);
        break; }
    default: if ((id >= MV_A_NEW && id <= MV_A_ADD) || id == MV_A_GROUP) book_command(a, id); break;
    }
}
static __attribute__((noinline)) void dialog_result(struct mail_app *a, const struct du_event *e)
{
    if (e->id == MD_PASSWORD) { if (e->index == 0 && a->pending_job) { int k = a->pending_job; a->pending_job = JOB_NONE; mail_start_job(a, (enum mail_job)k); } return; }
    if (e->id == MD_FIND) { if (e->index == 0) { if (a->pending_job == JOB_LDAP) { a->pending_job = JOB_NONE; mail_start_job(a, JOB_LDAP); } else mail_show_book(a); } return; }
    if (e->index != 0) return;
    char text[300];
    switch (e->id) {
    case MD_CONTACT: case MD_GROUP: mail_show_book(a); break;
    case MD_ACCOUNT: rebuild_tree(a); break;
    case MD_IMAP_FOLDER: case MD_IMAP_RENAME:
        if (e->text && e->text[0] && strlen(e->text) < sizeof(a->job_imap_new)) {
            a->job_imap_op = e->id == MD_IMAP_FOLDER ? IMAP_CREATE : IMAP_RENAME;
            if (e->id == MD_IMAP_FOLDER) snprintf(a->job_imap_name, sizeof(a->job_imap_name), "%s", e->text);
            else snprintf(a->job_imap_new, sizeof(a->job_imap_new), "%s", e->text);
            mail_start_job(a, JOB_IMAP_FOLDER);
        }
        break;
    case MD_FOLDER: if (e->text) { int r = store_create_folder(&a->store, e->text); if (r) info(a, _("The folder could not be created. Use a name without / or \\."), DU_DLG_ICON_WARNING); rebuild_tree(a); } break;
    case MD_SAVE_ATTACH: if (e->text) save_attachments(a, e->text); break;
    case MD_ATTACH: if (e->text && strlen(e->text) < sizeof(a->attachments[0]) && a->attachment_count < MAIL_ATTACHMENTS) { strcpy(a->attachments[a->attachment_count++], e->text); attached_label(a); } break;
    case MD_IMPORT: if (e->text) {
        unsigned skipped = 0; int r = wab_import_file(a->book_dir, e->text, &skipped);
        if (r < 0) info(a, r == -EINVAL ? _("The file is not a Windows Address Book (.wab), vCard, LDIF or comma-separated file.") : error_text(a, r, text, sizeof(text)), DU_DLG_ICON_WARNING);
        else { snprintf(text, sizeof(text), _("%d contacts and groups imported, %u skipped (already present or not contacts)."), r, skipped); info(a, text, DU_DLG_ICON_INFO); }
        if (a->mode == MAIL_BOOK && !groups_mode) mail_show_book(a);
        break; }
    case MD_EXPORT: if (e->text) {
        const char *dot = strrchr(e->text, '.'); int format = dot && !strcasecmp(dot, ".vcf") ? 1 : dot && (!strcasecmp(dot, ".ldif") || !strcasecmp(dot, ".ldi")) ? 2 : 0;
        (void)remove(e->text);                                   /* the dialog already asked before replacing */
        int r = wab_export_file(a->book_dir, e->text, format);
        if (r) info(a, error_text(a, r, text, sizeof(text)), DU_DLG_ICON_WARNING); else status(a, _("Address Book exported."));
        break; }
    default: break;
    }
}
void mail_event(struct du_ui *u, const struct du_event *e, void *user)
{
    struct mail_app *a = user;
    switch (e->type) {
    case DU_EV_TICK: if (e->id == MD_TIMER) mail_tick(a); break;
    case DU_EV_SELECT:
        if (e->id == MV_TREE && e->index >= 0) mail_select_node(a, e->index);
        else if (e->id == MV_LIST && e->index >= 0 && !(e->key & DU_SELECT_PENDING)) show_message(a, e->index);
        else if (e->id == MV_A_LIST) a->book_selected = e->index;
        break;
    case DU_EV_OPEN:
        if (e->id == MV_LIST && current_folder(a) && !strcmp(current_folder(a), "Drafts")) open_draft(a, e->index);
        else if (e->id == MV_A_LIST) { a->book_selected = e->index; book_command(a, groups_mode ? MV_A_FIND : a->showing_results ? MV_A_ADD : MV_A_PROPERTIES); }
        break;
    case DU_EV_KEY:
        if (e->key == DU_KEY_DELETE && a->mode == MAIL_BROWSE && u->focus >= 0 && u->widgets[u->focus].id == MV_LIST) delete_selected(a);
        else if (a->html_shown && u->focus >= 0 && u->widgets[u->focus].id == MV_HTML && a->html &&   /* round 2: scrolling keys */
                 (e->key == DU_KEY_UP || e->key == DU_KEY_DOWN || e->key == DU_KEY_PGUP || e->key == DU_KEY_PGDN || e->key == DU_KEY_HOME || e->key == DU_KEY_END ||
                  e->key == DU_KEY_LEFT || e->key == DU_KEY_RIGHT || e->key == DU_KEY_ENTER || e->key == DU_KEY_ESC || e->key == 0x39)) {   /* round 3: also the print dialog's keys */
            mail_html_key(a->html, (unsigned)e->key, 1); mail_html_key(a->html, (unsigned)e->key, 0);
        }
        break;
    case DU_EV_POINTER:                                          /* round 2: the HTML view's input */
        if (e->id == MV_HTML && a->html && a->html_shown) {
            struct du_rect box = du_get(u, MV_HTML)->box;
            if (e->index == DU_POINTER_WHEEL) mail_html_wheel(a->html, e->x);
            else if (e->index == DU_POINTER_DOWN || e->index == DU_POINTER_MOVE || e->index == DU_POINTER_UP)
                mail_html_pointer(a->html, e->index == DU_POINTER_DOWN ? 1 : e->index == DU_POINTER_UP ? 2 : 0, e->key ? (int)e->key : 1,
                                  e->x - box.x, e->y - box.y, mail_now_ms());
            mail_service(a);
        }
        break;
    case DU_EV_ACTIVATE: command(a, e->id); break;
    case DU_EV_DIALOG: dialog_result(a, e); break;
    default: break;
    }
    if (a->mode == MAIL_BROWSE) sync_menus(a);
    u->dirty = 1;
}
int mail_open(struct mail_app *a, const char *root, const char *book_dir)
{
    a->current = 1; a->selected = -1; a->book_selected = -1; a->compose_account = -1;
    a->list_items = calloc(MAIL_LIST_MAX, sizeof(*a->list_items)); a->received = calloc(MAIL_LIST_MAX, sizeof(*a->received));
    a->book_items = calloc(PEOPLE_CONTACTS, sizeof(*a->book_items)); a->book = calloc(1, sizeof(*a->book)); a->book_phone = calloc(PEOPLE_CONTACTS, sizeof(*a->book_phone));
    if (!a->list_items || !a->received || !a->book_items || !a->book || !a->book_phone) return -ENOMEM;
    if (du_ta_init(&a->preview, MAIL_BODY_MAX) || du_ta_init(&a->body, MAIL_BODY_MAX)) return -ENOMEM;
    a->preview.readonly = 1; du_ta_set_wrap(&a->preview, 1); du_ta_set_wrap(&a->body, 1);
    if (book_dir && strlen(book_dir) < sizeof(a->book_dir)) { strcpy(a->book_dir, book_dir); (void)people_load(a->book_dir, a->book);
        int d = ldap_directories_load(a->book_dir, a->directories, LDAP_DIRECTORIES); a->directory_count = d > 0 ? (unsigned)d : 0; }
    if (!root) return -ENOENT;
    int e = store_open(&a->store, root); if (e) return e;
    a->store_ready = 1;
    int n = store_accounts_load(&a->store, a->accounts, MAIL_ACCOUNTS); a->account_count = n > 0 ? (unsigned)n : 0;
    if (store_options_load(&a->store, &a->options)) a->options = (struct mail_options){30, 1};   /* fx-mail round 2 */
    return n < 0 ? n : 0;
}
/* ---- fx-mail round 2: the HTML view ---- */
static void html_paint(struct du_ui *u, void *user)
{
    struct mail_app *a = user;
    if (!a->html || !a->html_shown || a->mode != MAIL_BROWSE) return;
    struct du_rect box = du_get(u, MV_HTML)->box;
    /* fx-resize round 2 (review F3): until the view answers a new size (or past its limit) the part of the pane its
     * surface does not cover shows the view's background, not what was drawn there before. */
    if (a->html->ready && a->html->pixels) {
        int gw = (int)a->html->geometry.width, gh = (int)a->html->geometry.height;
        if (gw < box.w) du_fill(&u->canvas, (struct du_rect){box.x + gw, box.y, box.w - gw, box.h}, DU_WINDOW);
        if (gh < box.h) du_fill(&u->canvas, (struct du_rect){box.x, box.y + gh, gw < box.w ? gw : box.w, box.h - gh}, DU_WINDOW);
    }
    mail_html_paint(a->html, &u->canvas, box);
}
static int pct(int c) { return c >= '0' && c <= '9' ? c - '0' : (c | 32) >= 'a' && (c | 32) <= 'f' ? (c | 32) - 'a' + 10 : -1; }
static void url_decode(const char *in, size_t n, char *out, size_t cap)
{
    size_t o = 0;
    for (size_t i = 0; i < n && o + 1 < cap; i++) {
        int hi, lo;
        if (in[i] == '%' && i + 2 < n && (hi = pct(in[i + 1])) >= 0 && (lo = pct(in[i + 2])) >= 0) { out[o++] = (char)(hi << 4 | lo); i += 2; }
        else out[o++] = in[i];
    }
    out[o] = 0;
    for (char *p = out; *p; p++) if ((unsigned char)*p < 32) *p = ' ';  /* no header injection */
}
/* A link clicked in an HTML message: mailto: (RFC 6068) starts a new message as Outlook Express does,
 * http and https open in the browser, anything else is refused. */
static void open_link(struct mail_app *a, const char *url)
{
    if (!strncasecmp(url, "mailto:", 7)) {
        const char *q = strchr(url + 7, '?'); size_t n = q ? (size_t)(q - (url + 7)) : strlen(url + 7);
        char to[512], subject[256] = ""; url_decode(url + 7, n, to, sizeof(to));
        for (const char *p = q; p && *p;) {
            p++; size_t k = strcspn(p, "&");
            if (!strncasecmp(p, "subject=", 8)) url_decode(p + 8, k - 8, subject, sizeof(subject));
            p += k;
        }
        mail_compose(a, 0); du_set_text(du_get(a->ui, MV_C_TO), to); du_set_text(du_get(a->ui, MV_C_SUBJECT), subject);
        return;
    }
    if ((!strncasecmp(url, "http://", 7) || !strncasecmp(url, "https://", 8)) && a->open_url) {
        if (a->open_url(a->host, url)) status(a, _("The browser could not be started."));
        return;
    }
    status(a, _("This kind of link cannot be opened from a message."));
}
/* Round 3 (decision D9): the child stops after MAIL_HTML_IDLE_MS without an HTML message on show
 * (no message, another folder, a text message, Compose or the Address Book). */
void mail_html_lifetime(struct mail_app *a, uint64_t now)
{
    if (a->html && !mail_html_running(a->html) && a->html_shown && a->mode == MAIL_BROWSE && a->message && a->html_ops) {
        a->html_shown = 0; show_html(a);                         /* back from Compose or the Address Book to a message whose view stopped */
        if (!a->html_shown) { layout(a); html_widgets(a); }       /* the text preview instead */
    }
    if (!a->html || !mail_html_running(a->html)) { a->html_unused_since = 0; return; }
    if (a->html_shown && a->mode == MAIL_BROWSE) { a->html_unused_since = 0; return; }
    if (!a->html_unused_since) { a->html_unused_since = now ? now : 1; return; }
    if (now - a->html_unused_since >= MAIL_HTML_IDLE_MS) { mail_html_stop(a->html); a->html_unused_since = 0; }
}
void mail_service(struct mail_app *a)
{
    mail_html_lifetime(a, mail_now_ms());
    if (!a->html || !mail_html_running(a->html)) return;
    unsigned ev = mail_html_pump(a->html, mail_now_ms());
    if ((ev & MAIL_HTML_BLOCKED) && a->html_shown && !a->html_bar) { a->html_bar = 1; layout(a); html_widgets(a); }
    if ((ev & MAIL_HTML_DAMAGED) && a->html_shown) du_invalidate(a->ui, du_get(a->ui, MV_HTML)->box);
    if (ev & MAIL_HTML_OPEN) open_link(a, a->html->open_url);
    if (ev & MAIL_HTML_CLOSED) { a->html_shown = a->html_bar = 0; layout(a); html_widgets(a); }   /* the text stays readable */
    if (ev) a->ui->dirty = 1;
}
void mail_attach(struct mail_app *a, struct du_ui *u)
{
    a->ui = u; u->event = mail_event; u->user = a; u->paint = html_paint; u->layout = resize_layout;
    memcpy(a->file_items, file_template, sizeof(file_template)); memcpy(a->edit_items, edit_template, sizeof(edit_template));
    memcpy(a->view_items, view_template, sizeof(view_template)); memcpy(a->tools_items, tools_template, sizeof(tools_template));
    memcpy(a->message_items, message_template, sizeof(message_template)); memcpy(a->help_items, help_template, sizeof(help_template));
    translate(a->file_items, 12, "menu:mail-file"); translate(a->edit_items, 8, "menu:mail-edit"); translate(a->view_items, 3, "menu:mail-view");
    translate(a->tools_items, 9, "menu:mail-tools"); translate(a->message_items, 10, "menu:mail-message"); translate(a->help_items, 1, "menu:mail-help");
    a->menus[0] = (struct du_menu){C_("menu:mail-bar", "&File"), a->file_items, 12}; a->menus[1] = (struct du_menu){C_("menu:mail-bar", "&Edit"), a->edit_items, 8};
    a->menus[2] = (struct du_menu){C_("menu:mail-bar", "&View"), a->view_items, 3}; a->menus[3] = (struct du_menu){C_("menu:mail-bar", "&Tools"), a->tools_items, 9};
    a->menus[4] = (struct du_menu){C_("menu:mail-bar", "&Message"), a->message_items, 10}; a->menus[5] = (struct du_menu){C_("menu:mail-bar", "&Help"), a->help_items, 1};
    u->menus = a->menus; u->menu_count = 6;
    du_add(u, DU_TOOLBAR, MV_TOOLBAR, ZERO, "");
    static const char *const tools[7] = {N_("New Mail"), N_("Reply"), N_("Reply All"), N_("Forward"), N_("Delete"), N_("Send/Recv"), N_("Addresses")};
    for (int i = 0; i < 7; i++) du_add(u, DU_BUTTON, MV_B_NEW + i, ZERO, _(tools[i]));
    struct du_widget *w = du_add(u, DU_TREE, MV_TREE, ZERO, ""); w->inactive_selection = 1;
    w = du_add(u, DU_LISTVIEW, MV_LIST, ZERO, ""); w->view = DU_DETAILS; w->column_count = 4; w->inactive_selection = 1;
    w->columns[0] = (struct du_column){"", 30, 0}; w->columns[1] = (struct du_column){_("From"), 140, 0};
    w->columns[2] = (struct du_column){_("Subject"), 170, 0}; w->columns[3] = (struct du_column){_("Received"), 120, 0};
    du_add(u, DU_LABEL, MV_FROM, ZERO, ""); du_add(u, DU_LABEL, MV_SUBJECT, ZERO, ""); du_add(u, DU_LABEL, MV_ATTACHED, ZERO, "");
    w = du_add(u, DU_TEXTAREA, MV_PREVIEW, ZERO, ""); w->data = &a->preview;
    w = du_add(u, DU_CANVAS, MV_HTML, ZERO, ""); w->wheel_events = 1; w->hidden = 1;
    du_add(u, DU_BUTTON, MV_HTML_BAR, ZERO, _("Pictures were blocked to protect your privacy. Click to download."))->hidden = 1;   /* Outlook Express 6 SP2's bar, shortened to the pane */
    du_add(u, DU_LABEL, MV_C_FROM, ZERO, "");
    du_add(u, DU_LABEL, MV_C_TO_LABEL, ZERO, _("To:")); du_add(u, DU_EDIT, MV_C_TO, ZERO, "");
    du_add(u, DU_LABEL, MV_C_CC_LABEL, ZERO, _("Cc:")); du_add(u, DU_EDIT, MV_C_CC, ZERO, "");
    du_add(u, DU_LABEL, MV_C_SUBJECT_LABEL, ZERO, _("Subject:")); du_add(u, DU_EDIT, MV_C_SUBJECT, ZERO, "");
    du_add(u, DU_LABEL, MV_C_ATTACHED, ZERO, "");
    w = du_add(u, DU_TEXTAREA, MV_C_BODY, ZERO, ""); w->data = &a->body;
    du_add(u, DU_BUTTON, MV_C_SEND, ZERO, _("&Send")); du_add(u, DU_BUTTON, MV_C_DRAFT, ZERO, _("Save &Draft"));
    du_add(u, DU_BUTTON, MV_C_CANCEL, ZERO, _("Cancel")); du_add(u, DU_BUTTON, MV_C_ATTACH, ZERO, _("&Attach..."));
    du_add(u, DU_BUTTON, MV_C_CHECK, ZERO, _("Check &Names"));
    du_add(u, DU_LABEL, MV_C_BCC_LABEL, ZERO, _("Bcc:")); du_add(u, DU_EDIT, MV_C_BCC, ZERO, "");
    w = du_add(u, DU_LISTVIEW, MV_A_LIST, ZERO, ""); w->view = DU_DETAILS; w->inactive_selection = 1;
    for (int i = 0; i < 8; i++) du_add(u, DU_BUTTON, MV_A_NEW + i, ZERO, "");
    du_add(u, DU_BUTTON, MV_A_ADD, ZERO, ""); du_add(u, DU_LABEL, MV_A_TITLE, ZERO, "");
    du_add(u, DU_BUTTON, MV_A_GROUP, ZERO, _("New &Group..."));
    du_add(u, DU_STATUS, MV_STATUS, ZERO, "");
    layout(a); rebuild_tree(a); set_mode(a, MAIL_BROWSE); load_list(a);
    if (!a->store_ready) status(a, _("A signed-in user profile is required for mail and news."));
    sync_menus(a); u->dirty = 1;
}
void mail_detach(struct mail_app *a)
{
    if (a->job.started) { a->cancel = 1; cp_job_finish(&a->job); }
    if (a->html) { mail_html_stop(a->html); free(a->html); a->html = NULL; }
    memset(a->passwords, 0, sizeof(a->passwords));
    free(a->list); free(a->list_items); free(a->received); free(a->message); free(a->book_items); free(a->book); free(a->book_phone); free(a->results); free(a->groups); free(a->job_article);
    free(group_names); group_names = NULL; group_count = 0;
    du_ta_free(&a->preview); du_ta_free(&a->body);
}
