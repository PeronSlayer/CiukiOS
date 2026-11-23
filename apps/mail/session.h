/* SPDX-License-Identifier: MIT
 * Mail and News protocol sessions (NW-9), run on the program's worker
 * thread: POP3 retrieval into Inbox with UIDL de-duplication and "leave a
 * copy on server" (RFC 1939, RFC 2449 capabilities), SMTP submission of the
 * Outbox with AUTH CRAM-MD5/PLAIN/LOGIN (RFC 5321, RFC 4954, RFC 2195,
 * RFC 4616), NNTP group
 * lists, overview headers, articles and posting (RFC 3977, RFC 2980 XOVER,
 * RFC 4643 AUTHINFO). Every read and write has a deadline and the cancel
 * flag is checked between blocking waits. */
#ifndef CIUKI_MAIL_SESSION_H
#define CIUKI_MAIL_SESSION_H
#include "store.h"
struct mail_net {
    /* Opens a TCP connection; 0 and *fd, or -errno. Runs on the worker. */
    int (*connect)(void *ctx, const char *host, unsigned port, int *fd);
    void *ctx;
    volatile int *cancel;
    unsigned timeout_ms;                                   /* per reply; 0 = 30 s */
    void (*progress)(void *ctx, unsigned done, unsigned total);
    void *progress_ctx;
    char error[160];                                       /* the server's last refusal line */
};
struct mail_result { unsigned received, sent, skipped, uncertain, articles; int idle; };   /* idle: the last IMAP server synchronized offers IDLE */
int pop3_receive(struct mail_net *, const struct mail_store *, const struct mail_account *, const char *password, struct mail_result *);
/* Sends every Outbox message (skipping MAIL_FLAG_UNCERTAIN ones) and moves it
 * to Sent Items. A message whose final reply was lost stays in the Outbox
 * flagged uncertain and is never transmitted again automatically. */
int smtp_send_outbox(struct mail_net *, const struct mail_store *, const struct mail_account *, const char *password, struct mail_result *);
/* fx-mail: the AUTH mechanism chosen from an EHLO AUTH list (1 PLAIN, 2 LOGIN,
 * 3 CRAM-MD5, 0 none): CRAM-MD5 first in clear text, PLAIN first inside TLS. */
int smtp_auth_choice(const char *methods, int encrypted);
/* RFC 2195 response text "user hexdigest" for a base64 challenge; -E2BIG.
 * Also used by POP3 AUTH CRAM-MD5 and IMAP AUTHENTICATE CRAM-MD5. */
int smtp_cram_md5(const char *user, const char *password, const char *challenge64, char *out, size_t capacity);
/* fx-mail round 2, RFC 1939 section 7: the APOP timestamp of a POP3 greeting
 * (1 and out, or 0) and the digest MD5(timestamp password) in lower-case hex.
 * pop3_receive uses AUTH CRAM-MD5 (RFC 5034) or APOP before USER/PASS on a
 * connection without TLS, and USER/PASS after a refusal. */
int pop3_apop_timestamp(const char *greeting, char *out, size_t capacity);
int pop3_apop_digest(const char *timestamp, const char *password, char out[33]);
int nntp_list_groups(struct mail_net *, const struct mail_store *, const struct mail_account *, const char *password, unsigned *count);
/* Downloads the overview of at most `limit` newest articles not yet cached. */
int nntp_headers(struct mail_net *, const struct mail_store *, const struct mail_account *, const char *password, const char *group, unsigned limit, struct mail_result *);
int nntp_article(struct mail_net *, const struct mail_store *, const struct mail_account *, const char *password, const char *group, unsigned long number);
int nntp_post(struct mail_net *, const struct mail_account *, const char *password, const char *article, size_t length);
/* IMAP4rev1 (imap.c): synchronizes every selectable mailbox of the account
 * with its local cache folder "IMAP/<id>/<mailbox>" (store_imap_encode). */
int imap_sync(struct mail_net *, const struct mail_store *, const struct mail_account *, const char *password, struct mail_result *);
/* A cached mailbox name (modified UTF-7) as UTF-8 for the folder list. */
void imap_display_name(const char *mailbox, char *out, size_t capacity);
/* Round 4. RFC 3501 6.3.3-6.3.5 and 6.3.11: Send/Receive copies the messages
 * an IMAP account sent (MAIL_FLAG_UPLOAD in Sent Items) to the server's Sent
 * folder with APPEND (\Seen): the mailbox the server marks \Sent (RFC 6154),
 * else one named "Sent Items", "Sent", "Sent Messages" or "Sent Mail", else a
 * new "Sent Items", as Outlook Express keeps its special folders on the IMAP
 * server. imap_folder creates, renames or deletes a server folder (UTF-8
 * names, sent in modified UTF-7) and moves or removes its local cache. */
enum imap_folder_op { IMAP_CREATE, IMAP_RENAME, IMAP_DELETE };
int imap_folder(struct mail_net *, const struct mail_store *, const struct mail_account *, const char *password,
                enum imap_folder_op, const char *name, const char *new_name);
int imap_encode_name(const char *utf8, char *out, size_t capacity);   /* modified UTF-7; -E2BIG or -EINVAL */
/* fx-mail round 2: RFC 2177 IDLE on INBOX (EXAMINE, read-only) for at most
 * max_ms (RFC 2177 section 3: re-issue at least every 29 minutes). Returns 1
 * when the server reports a change (EXISTS, RECENT, EXPUNGE or FETCH), 0
 * after max_ms or when *stop becomes nonzero (both end with DONE and
 * LOGOUT), -EOPNOTSUPP when the server has no IDLE capability, or -errno. */
#define IMAP_IDLE_MAX_MS (29u * 60u * 1000u)
int imap_idle(struct mail_net *, const struct mail_account *, const char *password, unsigned max_ms, volatile int *stop);
/* fx-mail round 3: IDLE on the INBOX of several accounts at once, one
 * connection each (at most IMAP_IDLE_ACCOUNTS: every account Mail can hold),
 * opened in turn and watched together; it ends as soon as one server reports
 * a change, after max_ms, or when *stop or the cancel flag is set, every
 * connection then ending with DONE and LOGOUT. Each entry's result: 1 a
 * change, 0 idled without one, -errno (with the server's line in error) when
 * that account failed; the others go on. Returns the number of accounts with
 * a change, 0, or the first -errno when no account could idle. */
#define IMAP_IDLE_ACCOUNTS MAIL_ACCOUNTS
struct imap_idle_account { const struct mail_account *account; const char *password; int result; char error[160]; };
int imap_idle_accounts(struct mail_net *, struct imap_idle_account *, unsigned count, unsigned max_ms, volatile int *stop);
/* Reads the cached group list (names matching filter, case-insensitive substring). */
int nntp_cached_groups(const struct mail_store *, const char *account, const char *filter, char (*names)[128], unsigned capacity);
#endif
