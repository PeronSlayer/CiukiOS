/* SPDX-License-Identifier: MIT
 * fx-integfix6 (docs/design/display-driver-model.md DM12): a 3D add-in
 * board's GL adapter. The shared WGL bridge (mesa.c) reaches the board only
 * through these calls; the adapter, a family file of this directory, owns
 * the board's private request channel, its identity, the module it names,
 * its setting and its [gl] records. */
#ifndef GL_BOARD_H
#define GL_BOARD_H
#include <stddef.h>
#include <stdint.h>
struct ciuki_w32_render3d_args;
/* The board's setting (its Display Properties page): full-screen contexts
 * only, windowed contexts too, or no program. */
enum { GL_BOARD_FULLSCREEN, GL_BOARD_WINDOW, GL_BOARD_DISABLE };
struct gl_board {
    uint32_t device, revision;            /* the board's PCI device and revision */
    uint32_t frame_bytes, texture_bytes;  /* frame buffer and first texture unit memory */
    uint32_t family;                      /* cm_display.driver of the board's module */
    unsigned caps_width, caps_height;     /* the largest drawable a capability context asks for */
    const char *reason;                   /* gl_context.path_reason of a board context */
    const char *opened_record;            /* the [gl] record of an opened session */
    const char *resized_record;           /* the [gl] record of a refused resized drawable */
};
int gl_board_setting(void);
/* 1: a board answered, its setting does not disable it and a module is
 * named for it (*out filled); 0 otherwise. No session. */
int gl_board_query(struct gl_board *out);
/* The board module's DLL for a device, or NULL. */
const char *gl_board_module(uint32_t device);
/* The board's module into its own slot: 1 selected (or already), else not. */
int gl_board_select(uint32_t device);
/* A context of the board's module exists / undo a select without one. */
void gl_board_created(void);
void gl_board_release(void);
/* A pixel format the board's module can render (WineD3D's second adapter's
 * format enumeration): the board's own limits, no request. */
int gl_board_format(unsigned color_bits, unsigned alpha_bits, unsigned depth_bits, unsigned stencil_bits);
/* cm_display.ioctl of a board context: one request on the private channel. */
int gl_board_ioctl(void *opaque, unsigned request, void *data, size_t bytes);
/* mesa.c: the render3d gate the adapter's requests go through. */
int gl_mesa_render3d(struct ciuki_w32_render3d_args *, void *payload);
#endif
