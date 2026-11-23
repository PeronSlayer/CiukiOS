/* SPDX-License-Identifier: MIT
 * fx-mail round 4 (D13): libprint's text printing for Mail and News (mail_print.h). */
#include "mail_print.h"
#include "../libprint/dialog.h"
#include <stdlib.h>
struct cp_ui *mail_print_create(void) { return calloc(1, sizeof(struct cp_ui)); }
void mail_print_text(struct cp_ui *p, struct du_ui *u, const char *title, const char *text, size_t bytes)
{ if (p) cp_ui_text(p, u, title, text, bytes); }
int mail_print_event(struct cp_ui *p, struct du_ui *u, const struct du_event *e) { return p && cp_ui_event(p, u, e); }
void mail_print_poll(struct cp_ui *p, struct du_ui *u) { if (p) cp_ui_poll(p, u); }
void mail_print_destroy(struct cp_ui *p) { if (p) { cp_ui_destroy(p); free(p); } }
