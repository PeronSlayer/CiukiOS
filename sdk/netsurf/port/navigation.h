/* Private browser process handoff. SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_NAVIGATION_H
#define CIUKI_NAVIGATION_H
#include <stdbool.h>
struct nsurl;
struct browser_window;
struct fetch_multipart_data;
struct ciuki_navigation {
    struct nsurl *url, *referrer;
    char *post;
    struct fetch_multipart_data *multipart;
    /* fx-bc-nw5: the new window's name and registry handle (window_names.h),
     * and whether window.open() created it (script-closable). */
    char name[128],handle[17];
    bool script;
    /* fx-browser2-ui: a request held for "Allow pop-up" that opens as a tab of this window (not serialized) */
    bool tab;
};
bool ciuki_navigation_copy(struct ciuki_navigation *, struct nsurl *, struct nsurl *,
                           const char *, const struct fetch_multipart_data *);
void ciuki_navigation_free(struct ciuki_navigation *);
int ciuki_navigation_write(const char *, const struct ciuki_navigation *, char [32]);
int ciuki_navigation_read(const char *, const char *, struct ciuki_navigation *);
void ciuki_navigation_remove(const char *, const char *);
int ciuki_chrome_handoff(struct browser_window *, struct nsurl *);
bool ciuki_chrome_target(struct nsurl *, struct nsurl *, const char *, const struct fetch_multipart_data *);
void ciuki_chrome_activation(bool);
bool ciuki_chrome_script_open(struct nsurl *, const char *);
/* fx-bc-nw5: window.open(url, name). 0: no window (blocked or failed);
 * 1: this window was the target; 2: another window process, handle set. */
int ciuki_chrome_script_open_named(struct nsurl *, const char *, const char *, char [17]);
/* fx-browser2-ui: the same with window.open's features string; a request that does not ask for a
 * pop-up window opens as a tab of this window, whose handle the result carries (2). 3: opened, but the
 * features said noopener or noreferrer, so the script gets no WindowProxy (null). */
int ciuki_chrome_script_open_features(struct nsurl *, const char *, const char *, const char *, char [17]);
/* A link or form target name not found in this process (browser_window.c). */
void ciuki_chrome_pending_target(const char *);
/* The cross-process WindowProxy subset (window_proxy.c calls these). */
bool ciuki_chrome_window_closed(const char *handle);
bool ciuki_chrome_window_name(const char *handle, char out[128]);
bool ciuki_chrome_window_command(const char *handle, const char *kind);
bool ciuki_chrome_window_navigate(const char *handle, struct nsurl *base, const char *url);
#endif
