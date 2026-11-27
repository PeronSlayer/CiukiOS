/* SPDX-License-Identifier: MIT
 * Opaque adapter: the panel's worker and spooler's disk record both use
 * the historical tag cp_job, so keep their headers in separate units. */
#ifndef CIUKI_CONTROL_PRINTING_H
#define CIUKI_CONTROL_PRINTING_H
#include <stddef.h>
struct du_ui;
struct du_event;
struct cp_panel_print;
int cp_panel_print_text(struct cp_panel_print **, struct du_ui *, const char *, const char *, size_t);
int cp_panel_print_event(struct cp_panel_print *, struct du_ui *, const struct du_event *);
void cp_panel_print_poll(struct cp_panel_print *, struct du_ui *);
void cp_panel_print_destroy(struct cp_panel_print *);
#endif
