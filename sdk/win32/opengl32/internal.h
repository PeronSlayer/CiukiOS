/* SPDX-License-Identifier: LGPL-2.1-or-later */
#ifndef W32_GL_INTERNAL_H
#define W32_GL_INTERNAL_H
#include "../../../sdk/libgl/vendor/src/zgl.h"
#define W32_GL_TYPES_H
typedef unsigned GLbitfield;
#include "../../../sdk/libgl/software/extensions.h"
#include "../../../sdk/libgl/software/renderer.h"
#ifdef CIUKI_GL_NATIVE
/* f7-14: the native library builds the same engine over libc and the native
 * render3d provider; Win32 types and byte helpers come from this shim. */
#include "../../libgl/native/platform.h"
#else
#include <w32/opengl32.h>
#include <w32/services.h>
#endif
#include "backend.h"
union gl_arg {
  int64_t i;
  double f;
  const void *p;
  void *result;
};
#include "ids.h"
union gl_arg w32_gl_dispatch(unsigned, const union gl_arg *);
void gl_lock(void);
void gl_unlock(int *);
#define GL_GUARD int guard __attribute__((cleanup(gl_unlock))) = (gl_lock(), 0)
struct gl_array {
  const uint8_t *p;
  int size, type, stride, enabled;
};
struct gl_command {
  struct gl_command *next;
  unsigned id, bytes;
  int unpack[6];
  union gl_arg arg[12];
  uint8_t data[];
};
struct gl_list {
  struct gl_command *head, *tail;
  unsigned reserved;
};
struct gl_texture {
  struct gl_texture *next;
  struct sw_texture value;
};
#define GL_LISTS 2048
struct gl_share {
  unsigned refs;
  struct gl_texture *textures;
  struct gl_list lists[GL_LISTS];
};
struct gl_snapshot;
struct gl_census;
struct gl_texgen {
  int enabled, mode;
  double object[4], eye[4];
};
/* fx-d3dbeta round 2: a GL_KHR_debug/GL_ARB_debug_output callback the
 * application registered (APIENTRY GLDEBUGPROC: stdcall on x86), called by
 * the Mesa module's cdecl trampoline (mesa_extensions.c). */
typedef void (W32API *gl_debug_proc)(unsigned source, unsigned type, unsigned id, unsigned severity, int length,
                                     const char *message, const void *user);
struct gl_debug_callback { gl_debug_proc callback; const void *user; };
struct gl_context {
  struct gl_census *census;
  void *mesa_private;
  struct gl_debug_callback debug_callback;
  unsigned capability; /* Private, read-only driver capability context. */
  unsigned mesa_selected; /* Provider selection is permanent for this HGLRC. */
  /* fx-voodoo12 round 3: a context of WineD3D's second adapter, the 3D
   * add-in board (gl_caps_context_board, gl_board_context): served only by
   * the board's module, never by the primary adapter's or the software
   * provider. */
  unsigned board_adapter;
  struct gl_hw_context *hardware;
  unsigned hardware_failed; /* Permanent for this HGLRC, including resize/rebind. */
  const char *path_reason;
  unsigned path_hardware;
  struct gl_snapshot *attributes, *client_attributes;
  unsigned attribute_depth, client_depth;
  HGLRC handle;
  HDC dc;
  unsigned tid, format;
  unsigned depth_bits, stencil_bits, alpha_bits, doublebuffer, clear_stencil;
  /* fx-t31: polygon-offset unit of the qualified device for this context's
   * 24-bit depth (gl_hw_caps.depth_unit), 1 for one step. Once a hardware
   * target was used its depth words have the device's resolution, so the
   * unit and the scalar path's matching quantization (sw.depth24_bits)
   * stay for the context's life. */
  unsigned depth_unit;
  unsigned draw_buffer, read_buffer;
  uint32_t *back_color, *front_color;
  GLContext tiny;
  ZBuffer *zb;
  struct sw_state sw;
  struct sw_statistics sw_statistics;
  struct gl_share *share;
  unsigned active, client;
  struct sw_texture defaults[2][2], *binding[2][2];
  int texture_enabled[2][2];
  struct gl_texgen texgen[2][4];
  double clip_plane[6][4];
  int clip_enabled[6];
  struct gl_list pending_list;
  unsigned compile_begin, compile_failed;
  unsigned error, compiling, compile_mode, replaying, list_base, call_depth;
  int viewport[4], scissor[4], pack[6], unpack[6];
  unsigned drawable_width, drawable_height;
  struct gl_array array[7];
  int fog_mode;
  int compression_hint;
  float fog_density, fog_start, fog_end;
  float range[2], clear[4], clear_depth, alpha_ref, offset_factor, offset_units;
  float line_width;
  float texcoord[2][4];
  float raster[4], raster_color[4];
  int raster_valid;
  float zoom[2];
  M4 texture1_stack[MAX_TEXTURE_STACK_DEPTH];
  M4 *texture_base[2], *texture_ptr[2];
  int primitive, locked_first, locked_count;
  unsigned frames, leased_window;
  /* fx-glwindow: the window's GPU region (user32 w32_user_gl_window):
   * state 0 none, 1 granted, 2 swapping; off after a refusal or a frame the
   * GPU could not swap (the window stays on the RAM path). */
  unsigned gpu_window_state, gpu_window_off, gpu_window_handle, gpu_window_generation;
  unsigned gpu_window_w, gpu_window_h;
  /* fx-glwindow: the static-Mesa context swaps into the window's GPU
   * region (its DRM token is the drawable handle, not a lease). */
  unsigned mesa_window;
  unsigned mesa_present_source;
  unsigned mesa_independent_planes;
  unsigned logged_present_path;
  uint64_t logged_presents;
  unsigned gamma_registered, gamma_blocked, gamma_valid, gamma_serial, gamma_token, gamma_generation;
  /* fx-d3dsav round 2: the kernel refused the hardware ramp on the Mesa
   * lease gamma_token/gamma_generation (not retried for that lease). */
  unsigned gamma_hw_refused;
  HBITMAP back;
  /* f7-14 completion accounting shared by SwapBuffers and the native frame
   * boundary: draws/clears executed by the provider versus the scalar path,
   * provider refusals (temporary) and whole-context fallbacks (permanent).
   * frame_* counts reset at each frame boundary. */
  uint64_t hardware_draws, software_draws, refusals, fallbacks;
  uint64_t frame_hardware_draws, frame_software_draws;
  /* fx-gl-fallback (Mesa classic-driver Fallback / swrast model): a state
   * the provider cannot express is drawn on the CPU for that draw only;
   * the hardware context stays. refused_draws counts those draws,
   * transitions the hardware-to-CPU switches they caused (each costs a
   * synchronised copy and a later re-upload). cpu_frame: the current frame
   * runs whole on the CPU (hysteresis), cpu_frames frames remain of it,
   * cpu_backoff is the next length (doubling to a bound, never permanent).
   * frame_base/window_base: counter snapshots at the last frame boundary
   * and at the start of the per-second record window. refused_state:
   * signatures of the distinct refused states already logged. */
  uint64_t refused_draws, transitions, cpu_frame_count;
  unsigned cpu_frame, cpu_frames, cpu_backoff;
  uint64_t frame_base[4], window_base[5], window_ms, frame_log_ms;
  unsigned window_frames;
  uint32_t refused_state[32];
  unsigned refused_states, refused_states_unlogged;
  /* fx-q3-savage: back-pressure losses (a bounded wait or transfer that
   * still answered ETIMEDOUT/EAGAIN/EBUSY on a healthy device): the context
   * is closed, replayed and reopened at the next call instead of retiring
   * the hardware path. transient_losses counts them since the last proven
   * completion; past GL_HW_TRANSIENT_LOSSES the device counts as hung. */
  unsigned transient_losses;
  uint64_t losses;
};
int gl_target(HDC, unsigned *, unsigned *, unsigned *);
/* fx-gpuhist round 21 (present.c): USER's desktop mode, width/height/bpp in out[0..2]; 0 when USER has none. */
int gl_screen_mode(DWORD *out);
void gl_census_open(struct gl_context *);
void gl_wgl_record(const char *, const char *, HDC, HGLRC, unsigned);
void gl_sw_record(const struct gl_context *, int);
void gl_hw_loss_record(const struct gl_context *, unsigned line, int code, int permanent);
void gl_hw_refusal_record(struct gl_context *, unsigned, const struct sw_vertex *, const char *);
void gl_hw_refused_state_record(struct gl_context *, unsigned, const struct sw_vertex *, const char *);
void gl_hw_draw_record(struct gl_context *, uint64_t now, const uint64_t delta[5]);
void gl_hw_frame_record(struct gl_context *, uint64_t hardware, uint64_t refused, uint64_t transitions);
uint64_t gl_now_ms(void);
/* fx-glqual: a bounded pause of the calling thread (no clock: no pause). */
void gl_pause_ms(unsigned);
void gl_hw_admission_record(const struct gl_context *, const char *, unsigned, uint64_t);
void gl_census_draw(struct gl_context *, const struct sw_vertex *);
void gl_census_clear(struct gl_context *, unsigned);
void gl_census_frame(struct gl_context *);
void gl_census_other(struct gl_context *);
void gl_census_close(struct gl_context *);
void gl_census_exit(struct gl_context *);
void gl_debug_write(const char *, unsigned);
void gl_prepare_present(struct gl_context *, HDC);
int gl_refresh_target(struct gl_context *, HDC);
void gl_select_buffer(struct gl_context *);
void gl_window_state(struct gl_context *);
void gl_sync_viewport(struct gl_context *);
int gl_window_coord(struct gl_context *, double, int);
unsigned gl_read_color(struct gl_context *, int, int);
void gl_render_size(unsigned *, unsigned *);
void gl_release_present(struct gl_context *);
void gl_present_copy_release(void);
BOOL gl_present(struct gl_context *, int);
struct gl_context *gl_current(void);
void *gl_wgl_extension(const char *);
int gl_swap_wait(struct gl_context *);
void gl_swap_completed(struct gl_context *);
void gl_swap_shutdown(void);

void gl_error(struct gl_context *, unsigned);
void *gl_alloc(unsigned);
void gl_dealloc(void *);
int gl_record(struct gl_context *, unsigned, const union gl_arg *);
void gl_execute_list(struct gl_context *, unsigned);
void gl_free_list(struct gl_list *);
void gl_compat_line(GLContext *, GLVertex *, GLVertex *);
void gl_vertex_generated(GLContext *, GLVertex *);
int gl_user_visible(struct gl_context *, const V4 *);
int gl_clip_line(struct gl_context *, GLVertex *, GLVertex *);
void gl_clip_triangle(GLContext *, GLVertex *, GLVertex *, GLVertex *);
int gl_geometry(struct gl_context *, unsigned, const union gl_arg *,
                union gl_arg *);
void gl_sync_textures(struct gl_context *);
void gl_texture_ref(struct sw_texture *, int);
void gl_texture_bindings(struct gl_context *, int);
void gl_texture_cleanup(struct gl_context *);
void gl_free_textures(struct gl_share *);
unsigned gl_validate(struct gl_context *, unsigned, const union gl_arg *);
void gl_triangle(GLContext *, GLVertex *, GLVertex *, GLVertex *);
void gl_drop_state(struct gl_context *);
int gl_state(struct gl_context *, unsigned, const union gl_arg *,
             union gl_arg *);
void gl_defaults(struct gl_context *);
void gl_pixels(struct gl_context *, unsigned, const union gl_arg *,
               union gl_arg *);
void gl_textures(struct gl_context *, unsigned, const union gl_arg *,
                 union gl_arg *);
int gl_pixel_bytes(int, int);
unsigned gl_pixel_get(const uint8_t *, int, int);
void gl_pixel_put(uint8_t *, int, int, unsigned);
unsigned gl_pixel_stride(int, int, int, int);
struct gl_bitmap_layout { unsigned pitch, bytes; };
int gl_bitmap_layout(int, int, const int[6], struct gl_bitmap_layout *);
void *gl_extension(const char *);
#endif
