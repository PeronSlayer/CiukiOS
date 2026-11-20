/* SPDX-License-Identifier: MIT */
#ifndef DESKTOP_FAKE_H
#define DESKTOP_FAKE_H
#include "desktop.h"
/* Fake descriptors. Scenarios name low descriptors (below 256) directly; a
 * scenario that fills the whole client table (DESK_CLIENTS, up to 384 slots)
 * gives slot i the channel FAKE_SLOT_CHANNEL(i) and the window surface
 * FAKE_SLOT_SURFACE(i), so neither range overlaps the other or a fixed one. */
#define FAKE_FDS 1024
#define FAKE_SLOT_CHANNEL(i) (256+(i))
#define FAKE_SLOT_SURFACE(i) (640+(i))
_Static_assert(DESK_CLIENTS<=384,"fake slot descriptor ranges hold 384 slots");
extern const struct desk_ops fake_ops;
extern unsigned fake_closed, fake_unmapped, fake_sent, fake_presents;
extern int fake_block, fake_fail_map, fake_fail_present;
extern int fake_closed_peer;
extern struct ciuki_message fake_messages[2048];
extern int fake_destinations[2048];
extern uint32_t fake_send_flags[2048];
extern unsigned fake_notify_sends, fake_request_sends; /* fx-nsresponsive round 4 */
extern struct ciuki_rect fake_rects[64];
extern int fake_present_surfaces[64];   /* the surface of each fake_rects entry */
void fake_reset(void);
void fake_channel(int);
void fake_surface(int, uint32_t, uint32_t, uint32_t);
unsigned fake_live(void);
int fake_fd_free(int);
#endif
