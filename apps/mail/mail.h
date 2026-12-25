/* SPDX-License-Identifier: MIT
 * /Programs/mail: CiukiOS Mail and News (NW-9), the Outlook Express 5 class
 * client of Windows 98: Local Folders, news accounts and newsgroups, the
 * message list and preview, compose with attachments, Send and Receive on a
 * worker thread, accounts, newsgroup subscriptions and the Address Book
 * (Windows Address Book fields, import/export, LDAP Find People). */
#ifndef CIUKI_MAIL_APP_H
#define CIUKI_MAIL_APP_H
#include "../libdeskui/deskui.h"
#include "../libdeskui/textarea.h"
#include "../control/job.h"
#include "store.h"
#include "mime.h"
#include "session.h"
#include "secure.h"
#include "wab.h"
#include "ldap.h"
#include "mail_html.h"
#define MAIL_W 640
#define MAIL_H 460
/* fx-resize: the minimum track size: the address book's five 126 px buttons and the browser's seven toolbar
 * buttons stay on one row; the message list, three header lines and a preview of four lines fit. */
#define MAIL_MIN_W 640
#define MAIL_MIN_H 400
#define MAIL_NODES 96
#define MAIL_ATTACHMENTS 16
#define MAIL_BODY_MAX (256u * 1024u)
enum mail_mode { MAIL_BROWSE, MAIL_COMPOSE, MAIL_BOOK };
enum mail_node_kind { NODE_LOCAL, NODE_FOLDER, NODE_NEWS, NODE_GROUP, NODE_IMAP };   /* NODE_IMAP: an IMAP account; its mailboxes are NODE_FOLDER */
struct mail_node { int kind, account; char folder[200], label[160]; };
enum mail_job { JOB_NONE, JOB_SEND_RECEIVE, JOB_GROUPS, JOB_HEADERS, JOB_ARTICLE, JOB_POST, JOB_LDAP, JOB_IMAP_FOLDER, JOB_IDLE };
struct mail_app {
    struct du_ui *ui;
    struct mail_store store; int store_ready;
    char book_dir[256];
    struct mail_account accounts[MAIL_ACCOUNTS]; unsigned account_count;
    struct ldap_directory directories[LDAP_DIRECTORIES]; unsigned directory_count;
    char passwords[MAIL_ACCOUNTS + LDAP_DIRECTORIES][128]; uint8_t have_password[MAIL_ACCOUNTS + LDAP_DIRECTORIES];
    enum mail_mode mode;
    int compose_html;                                            /* Message > Rich Text (HTML) for new mail */
    /* folder tree */
    struct mail_node nodes[MAIL_NODES]; struct du_item tree_items[MAIL_NODES]; unsigned node_count; int current;
    uint8_t collapsed[MAIL_NODES];
    /* message list and preview */
    struct mail_summary *list; unsigned list_count; struct du_item *list_items; char (*received)[24]; int selected;
    char *message; size_t message_length; struct mime_part parts[MIME_PARTS]; int part_count;
    struct du_textarea preview, body;
    char preview_from[256], preview_subject[256], preview_attachments[256];
    /* compose */
    int compose_news, compose_account; char compose_draft[24];
    char attachments[MAIL_ATTACHMENTS][512]; unsigned attachment_count;
    char reply_id[256], references[512];
    /* address book */
    struct people_book *book; struct wab_contact *results; unsigned result_count; int showing_results;
    struct du_item *book_items; char (*book_phone)[64]; unsigned book_count; int book_selected;
    struct people_contact editing; int editing_existing;
    struct wab_group *groups; unsigned group_total; int editing_group;     /* Address Book groups (groups.tsv); -1 a new group */
    /* worker */
    struct cp_job job; enum mail_job job_kind; volatile int cancel; int job_error, job_account;
    struct mail_result job_result; unsigned job_done, job_total; char job_group[128]; unsigned long job_number;
    char *job_article; size_t job_article_length; char job_query[128]; unsigned job_found;
    char job_message[160];
    int job_imap_op; char job_imap_name[128], job_imap_new[128];   /* round 4: JOB_IMAP_FOLDER (imap_folder) */
    int pending_job; char pending_group[128]; unsigned long pending_number;   /* waiting for a password */
    int password_for;
    void (*quit)(void *host); void *host;
    const char *documents;
    struct du_menu menus[6];
    struct du_menu_item file_items[12], edit_items[8], view_items[3], tools_items[9], message_items[10], help_items[1];   /* round 3: File > Print, Edit > Copy, Select All */
    char selected_files[4096]; struct du_file_result selection;
    unsigned serial;
    /* fx-mail: File > Open Attachment (attachment_open.h). temp is the session's TEMP; open_file asks
     * the desktop to open one path with its registered program (DESK_LAUNCH "shell-open"). */
    struct du_menu_item open_items[MIME_PARTS]; const char *temp;
    int (*open_file)(void *host, const char *path);
    char opened[160];                                            /* the last file handed to open_file (tests) */
    /* fx-mail round 2: Tools > Options, periodic Send and Receive and IMAP IDLE (RFC 2177). The IDLE job
     * runs on the worker between checks; any other job stops it (idle_stop: DONE, then LOGOUT) and is
     * queued until it ends. auto_job: started by the timer or IDLE, its errors go to the status bar. */
    struct mail_options options; uint64_t next_check; int auto_job, queued_job, queued_auto, idle_failed, idle_changed;
    volatile int idle_stop; uint8_t idle_capable[MAIL_ACCOUNTS];
    /* fx-mail round 3: IDLE on every IMAP account that offers it, one connection each (imap_idle_accounts):
     * the accounts copied when the job started, their slots and results; idle_refused: an account whose
     * IDLE failed waits for the next Send and Receive while the others go on. */
    struct mail_account idle_copies[IMAP_IDLE_ACCOUNTS]; int idle_slots[IMAP_IDLE_ACCOUNTS]; unsigned idle_count;
    struct imap_idle_account idle_list[IMAP_IDLE_ACCOUNTS]; uint8_t idle_refused[MAIL_ACCOUNTS];
    /* fx-mail round 2: HTML messages in a hosted NetSurf view (mail_html.h). html_ops: the process's
     * child operations (NULL: HTML is shown as text); open_url asks the desktop to open a clicked
     * http(s) link in the browser (DESK_LAUNCH "netsurf"). html_bar: the blocked-content bar shows. */
    const struct mail_html_ops *html_ops; struct mail_html *html; int html_shown, html_bar;
    uint64_t html_unused_since;                                  /* round 3 (D9): since when the running view shows no HTML message */
    int (*open_url)(void *host, const char *url);
    /* fx-mail round 4 (lead decision D13): File > Print of a plain-text message. The host prints
     * the text through libprint as CiukNote does (cp_ui_text: the same printer dialog and the
     * printers' page setup); NULL leaves Print to HTML messages. */
    void (*print_text)(void *host, const char *title, const char *text, size_t bytes);
};
/* fx-mail round 4: the printout of the message shown (Outlook Express' header block: From,
 * Sent, To, Cc, Newsgroups, Subject, then the text as the preview shows it) in *out (malloc'd,
 * UTF-8, LF lines) and its job title (the subject, else "(no subject)"). 0 or -errno. */
int mail_print_document(const struct mail_app *a, char **out, size_t *bytes, char *title, size_t title_capacity);
enum {
    MV_TREE = 10, MV_LIST, MV_PREVIEW, MV_FROM, MV_SUBJECT, MV_ATTACHED, MV_STATUS, MV_HTML, MV_HTML_BAR,
    MV_B_NEW = 20, MV_B_REPLY, MV_B_REPLY_ALL, MV_B_FORWARD, MV_B_DELETE, MV_B_SEND_RECEIVE, MV_B_ADDRESSES, MV_TOOLBAR,
    MV_C_FROM = 40, MV_C_TO_LABEL, MV_C_TO, MV_C_CC_LABEL, MV_C_CC, MV_C_SUBJECT_LABEL, MV_C_SUBJECT, MV_C_ATTACHED, MV_C_BODY,
    MV_C_SEND, MV_C_DRAFT, MV_C_CANCEL, MV_C_ATTACH, MV_C_CHECK, MV_C_BCC_LABEL, MV_C_BCC,
    MV_A_LIST = 70, MV_A_NEW, MV_A_PROPERTIES, MV_A_DELETE, MV_A_FIND, MV_A_IMPORT, MV_A_EXPORT, MV_A_MAIL, MV_A_CLOSE, MV_A_ADD, MV_A_TITLE, MV_A_GROUP,
    /* menu commands */
    MC_NEW_MAIL = 100, MC_NEW_POST, MC_NEW_FOLDER, MC_DELETE_FOLDER, MC_SAVE_ATTACH, MC_IMPORT, MC_EXPORT, MC_EXIT,
    MC_DELETE, MC_MARK_READ, MC_MARK_UNREAD, MC_EMPTY_DELETED, MC_SELECT_ALL,
    MC_SEND_RECEIVE, MC_ADDRESS_BOOK, MC_NEWSGROUPS, MC_ACCOUNTS, MC_FIND_PEOPLE, MC_DIRECTORIES,
    MC_REPLY, MC_REPLY_ALL, MC_FORWARD, MC_REPLY_GROUP, MC_ADD_SENDER, MC_ABOUT, MC_REFRESH, MC_CANCEL_JOB, MC_ADD_NEWS, MC_ACCOUNT_PROPERTIES,
    MC_FORMAT_HTML, MC_FORMAT_PLAIN, MC_RENAME_FOLDER, MC_OPEN_ATTACH, MC_OPTIONS, MC_COPY, MC_PRINT,
    MC_OPEN_PART = 400,                                      /* + part index: an attachment of the Open Attachment list */
    /* dialogs */
    MD_INFO = 200, MD_PASSWORD, MD_ACCOUNT, MD_IMPORT, MD_EXPORT, MD_ATTACH, MD_SAVE_ATTACH, MD_GROUPS, MD_FOLDER, MD_CONTACT,
    MD_FIND, MD_DIRECTORY, MD_DELETE_FOLDER, MD_GROUP, MD_IMAP_FOLDER, MD_IMAP_RENAME, MD_OPTIONS, MD_TIMER = 1 };
int mail_open(struct mail_app *, const char *mail_root, const char *book_dir);   /* before mail_attach */
void mail_attach(struct mail_app *, struct du_ui *);
void mail_detach(struct mail_app *);
void mail_event(struct du_ui *, const struct du_event *, void *);
void mail_tick(struct mail_app *);
/* The process supplies the network connector (resolver + TCP) used by every session. */
extern int (*mail_connector)(void *ctx, const char *host, unsigned port, int *fd);
extern void *mail_connector_ctx;
/* Test seams: account dialogs. */
int mail_account_from_dialog(struct mail_app *, struct mail_account *);
void mail_open_account_dialog(struct mail_app *, int kind);
void mail_select_node(struct mail_app *, int index);
void mail_compose(struct mail_app *, int reply_kind);   /* 0 new, 1 reply, 2 reply all, 3 forward, 4 reply group, 5 new post */
/* File > Send of Paint and WordPad (MAPISendDocuments): a new message with `file` attached and its name as the subject. */
void mail_compose_attach(struct mail_app *, const char *file);
int mail_send_compose(struct mail_app *, int draft);
void mail_show_book(struct mail_app *);
void mail_start_job(struct mail_app *, enum mail_job);
/* fx-mail round 2: the periodic check at now_ms (mail_tick passes mail_now_ms(); tests pass their own),
 * Tools > Options. */
void mail_periodic(struct mail_app *, uint64_t now_ms);
/* fx-mail round 2: serves the HTML view (each main-loop turn and every tick). */
void mail_service(struct mail_app *);
/* fx-mail round 3 (D9): the view's lifetime at now_ms (mail_service passes mail_now_ms(); tests their own). */
void mail_html_lifetime(struct mail_app *, uint64_t now_ms);
void mail_options_dialog(struct mail_app *);
/* fx-mail: opens attachment part `index` of the shown message; 0 or -errno (-EPERM: a blocked type). */
int mail_open_attachment(struct mail_app *, int index);
#endif
