/* SPDX-License-Identifier: MIT
 * fx-uaccounts: the production Control Panel (apps/control/main.c + app.c)
 * hosted as one session process of the kernel host harness
 * (control_panel_test.c), driven by control_accounts_test.inc. Every call
 * runs on the harness's UI thread; only the account worker drives the
 * kernel model until it publishes. cpt_settle runs the production loop;
 * its workers drive the
 * kernel model through the supplied system seam until they complete. */
#ifndef CIUKI_CONTROL_PANEL_TEST_H
#define CIUKI_CONTROL_PANEL_TEST_H
#include <stdint.h>
struct lgn_client_sys;
struct cpa_view;

/* User Accounts widget ids (apps/control/accounts.inc). */
enum { CPT_LIST = 1620, CPT_LINE0 = 1622, CPT_TASK0 = 1630, CPT_NAME = 1642, CPT_ADMIN = 1643, CPT_OLD = 1645,
       CPT_NEW = 1647, CPT_CONFIRM = 1649, CPT_GO = 1650, CPT_CANCEL = 1651, CPT_NOTE = 1652, CPT_NOTE2 = 1654, CPT_PROPERTIES = 1655, CPT_PASSWORD_GROUP = 1656,
       CPT_PASSWORD_STATE = 1657,   /* fx-accounts2 */
       CPT_PW_TABS = 1660, CPT_PW_WINDOWS = 1661 };   /* fx-areafix-life2: Passwords Properties, Change Windows Password... */
enum { CPT_CREATE, CPT_RENAME, CPT_PASSWORD, CPT_PICTURE, CPT_TYPE, CPT_ENABLE, CPT_DELETE, CPT_REMOVE };   /* task buttons */

/* Runs production control_init on `page` (its --panel= name). The accounts
 * and desktop LOGON transports use the kernel syscall adapters supplied
 * here; profile launch labels are installed by the kernel fixture. */
void cpt_open(const struct lgn_client_sys *sys, const struct lgn_client_sys *desktop_sys,
              const char *page, uint32_t pid, uint32_t session, const char *profile);
/* Runs the production loop (control_run) until it would sleep with no
 * worker left. 0, or -1 when a completion token woke the loop and the page
 * still held a finished worker's result after idle() (the "Reading the
 * accounts..." hang), or -2 when a worker did not complete in 120 s. */
int cpt_settle(void);
/* The Control Panel's main() shutdown: joins workers, closes the link. */
void cpt_close(void);

void cpt_request_close(void);
void cpt_accept_close(void);
void cpt_full_queue(void);
int cpt_closed(void);
void cpt_wait_ready(void);
void cpt_hold(int capture);
int cpt_guarded_turn(int capture);
void cpt_release(int capture);
int cpt_busy(void);                         /* a User Accounts request is in flight */
const struct cpa_view *cpt_view(void);      /* the page's adopted view */
const char *cpt_note(void);                 /* the page's note (both lines) */
const char *cpt_text(int id);               /* a widget's text; NULL when absent */
int cpt_disabled(int id);                   /* -1 when absent */
int cpt_dialog_disabled(int id);            /* fx-uipolish: a control of the open dialog; -1 when absent */
void cpt_dialog_close(void);                /* fx-uipolish: closes the open dialog (Properties), if any */
unsigned cpt_rows(void);                    /* account list rows */
const char *cpt_row(unsigned index);
int cpt_task(void);                         /* open task form: 0 none, 1 + CPT_* */
unsigned cpt_password_notices(void);        /* DESK_SETTINGS_PASSWORD_SET queued to the desktop */
void cpt_activate(int id);
void cpt_select_row(unsigned index);
void cpt_edit(int id, const char *text);    /* DU_EDIT text */
void cpt_type(int id, const char *text);    /* keys into a masked secret field */
/* fx-secfix: one acceptance-runner chord (scripts/test/acceptance.py chord or
 * text_chords: QMP send-key, set-1 positions as dos_keys.SET1, pressed in
 * order and released in reverse) as the desktop's DESK_KEY messages to the
 * window, then cpt_settle. A suite's Tab order and mnemonics then run
 * through the production client dispatch (du_window_turn -> du_input). */
int cpt_chord(const unsigned *codes, unsigned n);
int cpt_focused(void);                      /* focused widget id (an open form's item); -1 none */
#endif
