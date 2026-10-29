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
#endif
