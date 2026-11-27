/* SPDX-License-Identifier: MIT
 * fx-mail round 4 (lead decision D13): File > Print of a plain-text message
 * through libprint, as CiukNote prints its documents (cp_ui_text: the same
 * Print dialog, the printers' page setup and the spooler). A separate unit
 * because libprint's print.h and Mail's worker (control/job.h) both define a
 * struct cp_job; Mail's main only holds the controller as an opaque pointer. */
#ifndef CIUKI_MAIL_PRINT_H
#define CIUKI_MAIL_PRINT_H
#include <stddef.h>
#include "../libdeskui/deskui.h"
struct cp_ui;
struct cp_ui *mail_print_create(void);                       /* NULL without memory */
void mail_print_text(struct cp_ui *, struct du_ui *, const char *title, const char *text, size_t bytes);
int mail_print_event(struct cp_ui *, struct du_ui *, const struct du_event *);   /* nonzero: consumed */
void mail_print_poll(struct cp_ui *, struct du_ui *);
void mail_print_destroy(struct cp_ui *);
#endif
