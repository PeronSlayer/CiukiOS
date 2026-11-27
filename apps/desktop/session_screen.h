/* SPDX-License-Identifier: MIT
 * fx-sessionend: one full-screen session-end screen for Log Off, Shut Down
 * and Restart. From the moment the user confirms, the desktop paints its
 * phase (asking the programs, closing them, a program that does not
 * respond, a veto, saving the settings) with LOGON_UI's own view
 * (apps/logon/ui.c lui_session_show: the same top bar, card, Ciuki
 * medallion, title and Mist palette), so LOGON_UI's "Logging off",
 * "Shutting down", "Restarting" and "safe to turn off" screens continue it
 * with only the status text changed.
 *
 * desk_sescreen_compose is pure (texts and controls for a state); the glue
 * in session_screen.c reads the desktop's G3 session and power sequence,
 * binds the view as the desktop's system scene and maps the card's
 * controls to the existing actions (desk_end_task_choice, desk_power_force,
 * desk_power_cancel). Authority does not move: the desktop still only ends
 * its own programs, and LOGON still collects the session. */
#ifndef CIUKI_DESK_SESSION_SCREEN_H
#define CIUKI_DESK_SESSION_SCREEN_H
#include "../logon/ui.h"

enum desk_se_phase {
    DESK_SE_QUERY,     /* G3: the programs are asked in turn */
    DESK_SE_HUNG,      /* the program in turn does not respond: End Now, Cancel */
    DESK_SE_DOS,       /* a running DOS program: Yes, No (Windows 98's warning) */
    DESK_SE_VETO,      /* a program cancelled the session without its own prompt: OK */
    DESK_SE_CLOSING,   /* power sequence: programs and virtual machines closing */
    DESK_SE_SAVING,    /* power sequence: settings and registry being saved */
    DESK_SE_BUSY,      /* power sequence: some programs still running: Force, Cancel */
    DESK_SE_FORCE,     /* power sequence: after Force */
    DESK_SE_DONE       /* power sequence ended on the desktop (no LOGON): text */
};
/* The card's controls (lui_session button ids). */
enum { DESK_SE_CANCEL = 1, DESK_SE_END_NOW, DESK_SE_YES, DESK_SE_NO, DESK_SE_FORCE_NOW, DESK_SE_OK };
struct desk_se_facts {
    int action;              /* 1 restart, 2 shut down, 3 log off, 4 CiukiDOS mode */
    int phase;               /* DESK_SE_* */
    int cancelable;          /* power: Cancel is possible (desk_power_cancelable) */
    int stopped;             /* DONE: devices stopped, safe to turn off */
    int safe;                /* Safe Mode boot */
    unsigned done, total;    /* progress; total 0 none */
    const char *name;        /* the program asked, waited for or vetoing; NULL or "" none */
    const char *text;        /* BUSY, FORCE, DONE: the power sequence's text */
};
void desk_sescreen_compose(const struct desk_se_facts *, struct lui_session *);
/* The access-key scan code (set 1) of a label's &-marked letter, 0 none;
 * out receives the label without the mark. */
unsigned desk_sescreen_label(const char *label, char *out, size_t bytes);
#endif
