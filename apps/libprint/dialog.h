/* SPDX-License-Identifier: MIT */
#ifndef CIUKI_PRINT_DIALOG_H
#define CIUKI_PRINT_DIALOG_H
#include "print.h"
#include "../libdeskui/deskui.h"
#include "../libdeskui/job.h"
/* G28b: builds the formatted document for the printer and page the user chose; runs on the UI thread when OK is pressed.
 * driver is the printer's cp_driver. 0 or -errno; the arrays are owned by the controller afterwards (cp_doc_free). */
typedef int (*cp_prepare_fn)(void *ctx, const struct cp_page *page, unsigned driver, struct cp_doc *out);
/* fx-gap61 CD-3: what the Windows 98 Print dialog decided besides the page (PRINTDLG PD_SELECTION, PD_COLLATE).
 * selection: print only the selected part of the document (the Selection radio; offered only when the caller said
 * it has one); the page range is then 0..0. uncollated and source are applied by the spooler (print.h
 * cp_submit_options); a preparer needs them only to lay the document out differently for a paper source. */
struct cp_request { struct cp_page page; unsigned driver; int selection, uncollated; unsigned source; };
typedef int (*cp_prepare2_fn)(void *ctx, const struct cp_request *request, struct cp_doc *out);
#include <stdio.h>
/* One controller per client. The worker owns only the immutable snapshot. */
struct cp_ui {
    cp_prepare_fn prepare; void *prepare_ctx; struct cp_doc doc; int formatted, preset;
    struct cp_page page;
    struct cp_config *config;
    struct du_job job;
    const char *root;
    void *snapshot;
    size_t bytes;
    unsigned width, height, printer;
    int initialized, image, result, error, active;
    char title[CP_TITLE], target[CP_PATH];
    char source[CP_PATH+96];
    void *document;
    int (*render)(void *, FILE *, unsigned, const struct cp_page *);
    void (*release)(void *);
    struct du_item printer_rows[CP_PRINTERS];
    unsigned printer_ids[CP_PRINTERS];
    struct du_dialog *parent_dialog;
    /* fx-gap61 CD-3 (appended: a zeroed controller from an earlier caller still means "no selection, printer's source") */
    cp_prepare2_fn prepare2;
    int has_selection, selection_only, uncollated, source_explicit, nested_setup;
    unsigned paper_source;              /* enum cp_source when source_explicit: Page Setup's paper source */
    size_t sel_start, sel_end;          /* cp_ui_text_selection: the selected bytes of the text */
    struct cp_ext *ext;                 /* the printers' comments and default sources, read with the config */
    struct cp_page setup_page; unsigned setup_printer;   /* Page Setup's own page and printer while its Printer button shows Properties */
    char prop_comment[CP_COMMENT]; unsigned prop_source;   /* Printer Properties result, stored in the extension record */
    int prop_paper_explicit;
    /* fx-pointprint c30 (appended): Set&up... on the Details page of a printer bound to an installed Windows driver, as Windows
     * 98 offers the driver's own setup dialog for a Windows 3.x driver. The caller runs it (cp_setup_start/cp_setup_poll) and
     * reports the end with cp_ui_driver_setup_done; NULL: no button. */
    int (*driver_setup)(void *ctx, unsigned printer);      /* 0 started, or -errno */
    void *driver_setup_ctx;
    int setup_shown, setup_running;
};
void cp_ui_setup(struct cp_ui *, struct du_ui *);
/* Printer defaults, General/Details/Paper fields; result is 1 on OK.
 * The caller persists p->config->printers[printer] off the UI thread. */
void cp_ui_properties(struct cp_ui *, struct du_ui *, unsigned printer);
/* fx-pointprint c30: the driver's setup started by driver_setup ended: result as cp_setup_poll (1 stored, 2 cancelled, -1 failed
 * with error). An open Printer Properties dialog takes the new orientation and paper of the stored DEVMODE (cp_devmode_page). */
void cp_ui_driver_setup_done(struct cp_ui *, struct du_ui *, int result, int error);
void cp_ui_text(struct cp_ui *, struct du_ui *, const char *, const char *, size_t);
void cp_ui_image(struct cp_ui *, struct du_ui *, const char *, const uint32_t *, unsigned, unsigned);
/* Print dialog for a formatted document; `initial` (may be NULL) is the paper and margins the document was set up with. */
void cp_ui_doc(struct cp_ui *, struct du_ui *, const char *title, const struct cp_page *initial, cp_prepare_fn, void *ctx);
/* Print dialog with the Selection radio offered: `selection` bytes [sel_start, sel_end) of the text print alone when
 * the user picks it (cp_ui_text with a selection; Notepad and WordPad have one). */
void cp_ui_text_selection(struct cp_ui *, struct du_ui *, const char *title, const char *text, size_t bytes, size_t sel_start, size_t sel_end);
/* cp_ui_doc whose preparer also learns the Selection choice; has_selection offers the radio. */
void cp_ui_doc_ex(struct cp_ui *, struct du_ui *, const char *title, const struct cp_page *initial, cp_prepare2_fn, void *ctx, int has_selection);
/* Takes ownership of document, including on refusal. Render runs on the UI
 * owner after Print is accepted; the worker receives only the completed file.
 * Callback returns 0 or -1/errno; no partial output is published. */
void cp_ui_document(struct cp_ui *, struct du_ui *, const char *, void *,
                    int (*)(void *, FILE *, unsigned, const struct cp_page *), void (*)(void *));
/* Return nonzero when the controller consumed a dialog event. */
int cp_ui_event(struct cp_ui *, struct du_ui *, const struct du_event *);
void cp_ui_poll(struct cp_ui *, struct du_ui *);
void cp_ui_destroy(struct cp_ui *);
/* The text for an error of the print path; ENOTSUP (a printer bound to a Windows 98 driver that has no driver host yet: only RAW
 * reaches it, cp_bound_check) names the cause instead of the generic errno text. */
const char *cp_error_text(int err);
#endif
