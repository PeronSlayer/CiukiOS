/* SPDX-License-Identifier: MIT
 * Mail and News local store (NW-9): the per-user folder tree of Outlook
 * Express (Inbox, Outbox, Sent Items, Deleted Items, Drafts and user
 * folders), one RFC 5322 message per file, read/flag state, the accounts
 * (mail: POP3 or IMAP + SMTP; news: NNTP), POP3 UIDLs already downloaded and the
 * newsgroup lists, subscriptions and article caches. Passwords are never
 * stored: they are asked once per session. */
#ifndef CIUKI_MAIL_STORE_H
#define CIUKI_MAIL_STORE_H
#include <stddef.h>
#include <time.h>
#define MAIL_ROOT "CiukiOS/Mail"                                 /* below the roaming Application Data */
#define MAIL_ACCOUNTS 8
#define MAIL_LIST_MAX 2048                                       /* messages listed per folder */
#define MAIL_FOLDER_NAME 64
enum { MAIL_INBOX, MAIL_OUTBOX, MAIL_SENT, MAIL_DELETED, MAIL_DRAFTS, MAIL_STANDARD };
extern const char *const mail_standard_folders[MAIL_STANDARD];   /* on-disk names, English */
enum { MAIL_FLAG_READ = 1, MAIL_FLAG_REPLIED = 2, MAIL_FLAG_FORWARDED = 4, MAIL_FLAG_UNCERTAIN = 8, MAIL_FLAG_NEWS = 16, MAIL_FLAG_PARTIAL = 32, MAIL_FLAG_UPLOAD = 64 };   /* round 4 UPLOAD: a sent message still to be copied to the IMAP server's Sent folder */   /* NEWS: store_add's file names the article number; PARTIAL: headers only */
enum { MAIL_ACCOUNT_MAIL = 1, MAIL_ACCOUNT_NEWS = 2 };
struct mail_account {
    char id[16], name[64];                                       /* id: file-safe, unique */
    int kind;
    char server[128]; unsigned port;                             /* POP3 or NNTP */
    char smtp[128]; unsigned smtp_port;
    char user[96], display[96], email[160], reply_to[160];
    int leave_on_server, smtp_auth, news_auth;
    /* accounts.cfg version 2: MAIL_SECURITY_* of the incoming (POP3, IMAP or
     * NNTP) and the outgoing server, and IMAP instead of POP3 for mail. */
    int security, smtp_security, imap;
    /* accounts.cfg version 3 (fx-mail round 3, decision D6): Outlook Express'
     * "Log on using Secure Password Authentication": the password itself never
     * crosses the network (Windows 98 Resource Kit ch. 22, "any authentication
     * scheme where the actual password is not sent"): CRAM-MD5 or APOP only,
     * with or without SSL, and no plaintext fallback after a refusal. */
    int spa;
};
struct mail_summary {
    char file[24], from[128], subject[192], date[40];
    time_t when; unsigned flags; size_t size; int attachments;
    unsigned long number;                                        /* news article number, else 0 */
};
struct mail_store { char root[256]; };
int store_open(struct mail_store *, const char *root);           /* creates root and the standard folders */
int store_folder_dir(const struct mail_store *, const char *folder, char *out, size_t capacity);
int store_valid_folder(const char *folder);                      /* one path component, "News/<id>/<group>" or "IMAP/<id>/<mailbox>" */
/* IMAP mailbox names as one reversible folder component (%XX for '/', '\\',
 * '%', controls and a leading dot), and the cached mailboxes of an account. */
int store_imap_encode(const char *mailbox, char *out, size_t capacity);
int store_imap_decode(const char *name, char *out, size_t capacity);
int store_imap_folders(const struct mail_store *, const char *account, char names[][128], unsigned capacity);
int store_ensure_folder(const struct mail_store *, const char *folder, char *out, size_t capacity);   /* creates it; its directory in out */
int store_create_folder(const struct mail_store *, const char *name);
int store_delete_folder(const struct mail_store *, const char *name);   /* user folders only; must be empty */
int store_folders(const struct mail_store *, char names[][MAIL_FOLDER_NAME], unsigned capacity);   /* user folders, sorted */
/* Adds a message atomically (temporary file, fsync, rename); file receives the name. */
int store_add(const struct mail_store *, const char *folder, const char *data, size_t length, unsigned flags, char file[24]);
int store_read(const struct mail_store *, const char *folder, const char *file, char **data, size_t *length);
int store_list(const struct mail_store *, const char *folder, struct mail_summary **out, unsigned *count);   /* newest first */
int store_set_flags(const struct mail_store *, const char *folder, const char *file, unsigned flags);
unsigned store_flags(const struct mail_store *, const char *folder, const char *file);
/* Moves a message; deleting from Deleted Items (or with permanent) removes it. */
int store_move(const struct mail_store *, const char *from, const char *file, const char *to);
int store_delete(const struct mail_store *, const char *folder, const char *file);
int store_empty_deleted(const struct mail_store *);
int store_unread(const struct mail_store *, const char *folder);
/* Accounts. */
int store_accounts_load(const struct mail_store *, struct mail_account *, unsigned capacity);
int store_accounts_save(const struct mail_store *, const struct mail_account *, unsigned count);
int store_account_valid(const struct mail_account *);
/* fx-mail round 2: Tools > Options (options.cfg). check_minutes: Send and
 * Receive every N minutes (0 off; Outlook Express 5's "Check for new messages
 * every 30 minutes", 1..480); idle: wait for new IMAP mail with IDLE
 * (RFC 2177) between checks. Missing file: the defaults {30, 1}. */
struct mail_options { unsigned check_minutes; int idle; };
#define MAIL_CHECK_MAX 480
int store_options_load(const struct mail_store *, struct mail_options *);
int store_options_save(const struct mail_store *, const struct mail_options *);
/* POP3 UIDLs already downloaded for an account. */
int store_uidl_seen(const struct mail_store *, const char *account, const char *uidl);
int store_uidl_add(const struct mail_store *, const char *account, const char *uidl);
/* News: the server's group list (one name per line), subscriptions, the
 * overview cache of a group and its article bodies. */
int store_news_dir(const struct mail_store *, const char *account, const char *group, char *out, size_t capacity);
int store_subscribed(const struct mail_store *, const char *account, char names[][128], unsigned capacity);
int store_subscribe(const struct mail_store *, const char *account, const char *group, int subscribe);
time_t store_parse_date(const char *rfc5322);
/* Summary of a message buffer (From, Subject, Date, attachments). */
void store_summarize(const char *data, size_t length, struct mail_summary *);
#endif
