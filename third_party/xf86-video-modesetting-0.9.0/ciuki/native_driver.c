/* xf86-video-modesetting 0.9.0 driver.c on the native server, unchanged.
 * Platform names only (PATCHES.md, part 3 item 2): the DRM device node the
 * release opens with open(2)/close(2) (open_hw, probe_hw, FreeRec) is the
 * native DRM personality's file (xddx/drm.c), and asprintf is the server
 * allocation domain's. SPDX-License-Identifier: MIT */
#include "config.h"
#include <fcntl.h>
#include <unistd.h>
int msddx_open_node(const char *path, int flags, ...);
int msddx_close_node(int fd);
int msddx_asprintf(char **out, const char *format, ...);
#define open msddx_open_node
#define close msddx_close_node
#define asprintf msddx_asprintf
#include "../src/driver.c"
#undef open
#undef close
#undef asprintf
