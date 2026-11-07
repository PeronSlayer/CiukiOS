/* SPDX-License-Identifier: MIT */
#include "printing.h"
#include "../libprint/dialog.h"
#include <errno.h>
#include <stdlib.h>
struct cp_panel_print { struct cp_ui ui; };
int cp_panel_print_text(struct cp_panel_print **p, struct du_ui *u, const char *title, const char *text, size_t bytes)
{
    if (!*p) *p = calloc(1, sizeof(**p));
    if (!*p) return -ENOMEM;
    if ((*p)->ui.active || (*p)->ui.job.started) return -EBUSY;
    cp_ui_text(&(*p)->ui, u, title, text, bytes);
    return 0;
}
int cp_panel_print_event(struct cp_panel_print *p, struct du_ui *u, const struct du_event *e)
{ return p ? cp_ui_event(&p->ui, u, e) : 0; }
void cp_panel_print_poll(struct cp_panel_print *p, struct du_ui *u)
{ if (p) cp_ui_poll(&p->ui, u); }
void cp_panel_print_destroy(struct cp_panel_print *p)
{ if (p) { cp_ui_destroy(&p->ui); free(p); } }
