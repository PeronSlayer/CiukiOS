/* SPDX-License-Identifier: MIT */
#ifndef RESIZE_TRANSPORT_H
#define RESIZE_TRANSPORT_H
#include "../../../apps/desktop/desktop.h"
extern const struct desk_ops rt_ops;
extern int rt_block, rt_fail_create, rt_fail_map, rt_eof, rt_epipe;
void rt_reset(void);
unsigned rt_surfaces(void);
unsigned rt_mappings(void);
unsigned rt_handles(void);
int rt_pop(struct ciuki_message *);
void rt_push(const struct ciuki_message *);
/* fx-explorerperf round 5: called when the client's receive finds nothing (a test feeds a waiting call). */
extern void (*rt_on_empty)(void);
int rt_close(int);
int rt_fcntl(int, int, ...);
int rt_unmap(void *, size_t);
void rt_client_tests(void);
extern unsigned rt_renders, rt_compared_rows;
extern int rt_render_dirty;
/* Declared after deskui.h by users that need the recorded rectangle. */
extern struct du_rect rt_render_bounds;
#endif
