/* SPDX-License-Identifier: MIT */
#ifndef DESK_CLIPBOARD_H
#define DESK_CLIPBOARD_H
#include "desktop.h"
void desk_clip_receive(struct desktop *, int, const struct ciuki_message *, const struct desk_packet *);
void desk_clip_tick(struct desktop *);
uint64_t desk_clip_wake(const struct desktop *, uint64_t now);
void desk_clip_drop(struct desktop *, int);
void desk_clip_destroy(struct desktop *);
int desk_clip_local(void *, struct desk_clip_wire *, const void *, struct desk_clip_wire *, void **);
/* Local delayed GET: 1 waiting, 2 ready, negative failure, 0 idle. */
int desk_clip_local_status(struct desktop *);
void desk_clip_local_cancel(struct desktop *);
int desk_clip_observe(struct desktop *,void *,unsigned,unsigned *);
int desk_clip_capture(struct desktop *, int active);
int desk_clip_key(struct desktop *, int code, int down, int alt);
/* fx-w98audit: 1 when the clipboard holds the format, 0 when not, -1 unknown. */
int desk_clip_has_format(struct desktop *, unsigned format);
#endif
