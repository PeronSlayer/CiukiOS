/* Private authored workload, not a public SDK header.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#ifndef CIUKI_DD8_SCENE_H
#define CIUKI_DD8_SCENE_H
#include <w32/ddraw.h>
#define DD8_CALL(o, n, signature) ((signature)((o)->vt[n]))
#define DD8_RELEASE(o) DD8_CALL(o, 2, DWORD(W32API *)(DD *))(o)
#define DD8_LOST(o) DD8_CALL(o, 24, DDRESULT(W32API *)(DD *))(o)
#define DD8_RESTORE(o) DD8_CALL(o, 27, DDRESULT(W32API *)(DD *))(o)
struct dd8_scene {
  DD *device, *primary, *back, *sprite, *palette;
  DWORD generation, width, height, phase;
};
int dd8_open(struct dd8_scene *, uintptr_t, DWORD, DWORD, DWORD);
int dd8_draw(struct dd8_scene *);
int dd8_cycle(struct dd8_scene *, DWORD);
int dd8_loss(struct dd8_scene *);
int dd8_restore(struct dd8_scene *);
int dd8_close(struct dd8_scene *);
#endif
