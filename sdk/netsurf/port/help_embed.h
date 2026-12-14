/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_NETSURF_HELP_EMBED_H
#define CIUKI_NETSURF_HELP_EMBED_H
#include <stdbool.h>
#include <ciuki/abi.h>
extern unsigned ciuki_help_width __attribute__((weak));
extern unsigned ciuki_help_height __attribute__((weak));
extern int ciuki_help_store __attribute__((weak));
static inline bool ciuki_browser_embedded(void)
{ return &ciuki_help_width && ciuki_help_width; }
/* fx-resize round 2 (review F3): the largest embedded view (HTML Help, the Mail message view) is the desktop's
 * surface limit, so a Mail window maximised on a 1280x1024 display gets a view as wide as its preview pane. The
 * standalone browser window keeps its 1024x768 limit. */
#define CIUKI_HELP_VIEW_MAX CIUKI_SURFACE_DIMENSION_MAX
int ciuki_help_arguments(const char *);
int ciuki_help_next(int,struct ciuki_message *,unsigned) __attribute__((weak));
void ciuki_help_turn(void) __attribute__((weak));
struct nsurl;
void ciuki_help_location(struct nsurl *);
int ciuki_help_fetch_register(void);
/* fx-mail round 2: --mail-view, the Mail and News message view. JavaScript is
 * off; only mid: (the message) and cid: (its parts, RFC 2392) are fetched,
 * from the host's store channel and never cached; http, https and file are
 * refused and reported once per message (CIUKI_HELP_BLOCKED) until the host
 * sends CIUKI_HELP_ACTION_SHOW_BLOCKED; a followed link goes to the host
 * (CIUKI_HELP_OPEN) instead of being opened here. */
extern bool ciuki_mail_view, ciuki_mail_remote;
void ciuki_mail_reset(void);                       /* a new message: blocked again, nothing reported */
void ciuki_mail_note_blocked(const struct nsurl *);
void ciuki_mail_flush(void);                       /* each main-loop turn: report what stayed blocked */
/* fx-mail round 3: in the mail view, the table registered for http and https:
 * URIs the host listed (CIUKI_HELP_PARTS) are fetched from it, others by http. */
struct fetcher_operation_table;
const struct fetcher_operation_table *ciuki_mail_fetcher(const struct fetcher_operation_table *http);
/* fx-mail round 4 (D12): the base Mail gave (CIUKI_HELP_BASE) for the HTML
 * document at `document`, as a new reference, else NULL (patch 0069-view2). */
struct nsurl *ciuki_mail_base(struct nsurl *document);
#endif
