/* Cross-process browser window names (fx-bc-nw5). SPDX-License-Identifier: GPL-2.0-only
 * Each NetSurf window is its own process. HTML's "rules for choosing a
 * navigable" find a window by name among all top-level windows of the user
 * agent, and window.open() returns a WindowProxy for it. The registry is a
 * private directory of the user's NetSurf profile:
 *   W-<pid>          this window: handle, name, script-opened flag
 *   M-<pid>-XXXXXX   a command for window <pid>: navigate <record token>,
 *                    close or focus (single use, consumed by the target)
 * Entries of processes that no longer exist are removed on lookup (kill(pid,
 * 0) == ESRCH, the profile lock's dead-owner test). */
#ifndef CIUKI_WINDOW_NAMES_H
#define CIUKI_WINDOW_NAMES_H
#include <stdbool.h>
#include <stddef.h>
#define CIUKI_WINDOW_NAME 128u     /* bytes, NUL included */
#define CIUKI_WINDOW_HANDLE 17u    /* 16 hex digits */
struct ciuki_window_entry {
    long pid;
    char handle[CIUKI_WINDOW_HANDLE];
    char name[CIUKI_WINDOW_NAME];
    bool script;   /* opened by window.open(): script-closable */
};
/* A fresh random handle. */
int ciuki_window_handle(char handle[CIUKI_WINDOW_HANDLE]);
bool ciuki_window_name_valid(const char *);
bool ciuki_window_handle_valid(const char *);
/* Publishes or replaces this process's entry. */
int ciuki_window_register(const char *profile,const struct ciuki_window_entry *);
void ciuki_window_unregister(const char *profile);
/* Finds a live window of another process by name (handle NULL) or by handle.
 * Returns 0 and fills *out, -1 when none. */
int ciuki_window_find(const char *profile,const char *name,const char *handle,struct ciuki_window_entry *out);
/* Queues a command for the window of pid: "navigate" with a navigation
 * record token, "close" or "focus". */
int ciuki_window_send(const char *profile,long pid,const char *kind,const char *argument);
/* Takes one queued command for this process: 1 taken, 0 none, -1 error. */
int ciuki_window_receive(const char *profile,char kind[16],char argument[32]);
/* fx-browser2-ui: whether window.open(url, target, features) asks for a pop-up
 * window (a window of its own) rather than a tab. HTML Living Standard, "window
 * open steps": the features string is tokenized (separators: ASCII whitespace,
 * '=' and ','; names lowercased; screenx, screeny, innerwidth, innerheight are
 * left, top, width, height), noopener and noreferrer are removed, then "check
 * if a popup window is requested": no features, no pop-up; "popup" decides when
 * given; else location and toolbar both off, or menubar, resizable, scrollbars
 * or status off, asks for one. Firefox (browser.link.open_newwindow=3,
 * open_newwindow.restriction=2) opens a tab for every window.open() without
 * such features and every link to a new window. */
bool ciuki_window_popup_requested(const char *features);
/* Whether the features make window.open() return null for the window it opened (HTML "window open steps":
 * noreferrer true, or noopener parsed as a boolean feature). The window opens all the same. */
bool ciuki_window_noopener(const char *features);
#endif
